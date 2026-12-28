// Escáner de la AM y la FM estrecha: vigila a la vez todos los canales de una lista que caen en la ventana del
// HackRF, con el espectro de banda ancha que ya se calcula (8192 bins), y salta al que abre cambiando sólo el NCO
// del canalizador, sin resintonizar el HackRF: no se pierde el comienzo de una transmisión. Si la lista no cabe en una
// ventana, se reparte en varias y se pasa a la siguiente tras un rato sin actividad.
//
// Un canal está activo si el máximo del espectro dentro de ±ancho/2 de su frecuencia (corregida con el error de reloj)
// supera la mediana de la ventana en el umbral. Se queda en él mientras siga activo y unos segundos después (la
// respuesta suele llegar enseguida), salvo que tras 1 s de silencio hable otro; elige siempre el activo más fuerte.
// Contra los parpadeos de lo que roza el umbral: histéresis de 3 dB, y para saltar a un canal, dos espectros seguidos.
// Se excluyen solos (y «readmitir» los devuelve): las portadoras sin modulación, que son espurias del propio HackRF
// (lo decide el receptor con el nivel del audio, a los 7 s en el canal), y las activas sin pausa más de `fijo`
// segundos (un ATIS, una baliza; 30 s en AM y 120 s en FM estrecha).
//
// Listas, una línea cada cosa (MHz; lo que sigue a «#», comentario):
//   446.00625 PMR 1            un canal, con su nombre
//   118.000-136.975/25         un rango con su paso en kHz (8.333 vale para la rejilla de 8,33 kHz)
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

namespace sintonia {

struct CanalEscaner {
    double f;
    std::string nombre;
};

struct ListaCanales {
    std::string nombre, texto, error;
    bool deSerie = false;
    std::vector<CanalEscaner> canales;
};

/// Interpreta el texto de una lista; si una línea no se entiende, `error` dice cuál.
ListaCanales interpretarLista(const std::string& nombre, const std::string& texto);
/// Los planes de serie (nombre y texto).
const std::vector<std::pair<std::string, std::string>>& planesDeSerie();

class Escaner {
public:
    struct Decision {
        enum Tipo { NADA, SINTONIZAR, VENTANA } tipo = NADA;
        double f = 0, centro = 0;
    };
    struct Activo {
        int canal;
        float nivel;   // dB sobre la mediana
    };

    /// Fija la lista y reparte sus canales en ventanas para esta fs.
    void fijar(std::vector<CanalEscaner> canales, double fs);
    void arrancar(double t) { activo = true; actual = -1; desdeVentana_ = t; }
    void parar() { activo = false; actual = -1; }
    /// Excluye un canal (una espuria, una portadora que nunca calla) hasta readmitirlos.
    void excluir(int canal) { if (canal >= 0) excluidos.insert(canal); if (canal == actual) actual = -1; }
    void readmitir() { excluidos.clear(); desde_.clear(); }
    /// Con cada espectro de banda ancha (dBFS, de fc − fs/2 a fc + fs/2), y t en segundos de señal.
    Decision paso(const float* rf, int n, double fc, double fs, double ancho, double ppm, double t);

    bool activo = false;
    bool sondas = false;   // sólo frecuencias marcadas, sin saltar de ventana ni excluir portadoras
    double umbral = 10, espera = 2.5, permanencia = 1.5, fijo = 90;   // `fijo` lo pone el receptor según el modo
    std::vector<CanalEscaner> canales;
    std::vector<double> centros;     // de cada ventana
    std::vector<int> enVentana;      // canales de la ventana actual
    std::vector<float> niveles;      // dB sobre la mediana para cada canal (NaN si fuera de ventana)
    std::vector<Activo> activos;     // los activos ahora mismo, del más fuerte al más débil
    std::set<int> excluidos;
    size_t ventana = 0;
    int actual = -1;
    float nivelActual = 0;

private:
    double ultimaActividad_ = 0, desdeVentana_ = 0, fsVentanas_ = 0;
    /// Para saltar a un canal, activo en dos espectros seguidos (~80 ms): un pico suelto de ruido no basta.
    bool confirmado(int canal) const { auto it = racha_.find(canal); return it != racha_.end() && it->second >= 2; }
    std::set<int> abiertos_;          // los que están por encima del umbral (con histéresis)
    std::map<int, int> racha_;        // espectros seguidos que lleva activo cada canal
    std::map<int, std::pair<double, double>> desde_;   // de cada canal activo: desde cuándo y cuándo se vio por última vez
};

}  // namespace sintonia
