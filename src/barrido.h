// Analizador de barrido: todo lo que hay de 1 MHz a 6 GHz de un vistazo.
//
// El HackRF sólo ve 20 MHz a la vez. Para cubrir más, su firmware salta de frecuencia él solo (hackrf_init_sweep), sin
// pasar por el ordenador: en cada salto toma un bloque de 16384 bytes (8192 muestras complejas a 20 Msps, 0,41 ms) y le
// pone delante una cabecera con la frecuencia, 0x7F 0x7F y un u64 LE. Así recorre unos 8 GHz por segundo.
//
// Cada bloque se sintoniza con el oscilador en F + 7,5 MHz (F, la de la cabecera; 7,5 MHz = 3·fs/8, el desplazamiento
// que se le pide al firmware). De los 20 MHz se aprovechan dos cuartos: de F a F + 5 MHz (bins de −3N/8 a −N/8 de la
// FFT) y de F + 10 a F + 15 MHz (de N/8 a 3N/8). Se descartan los ±2,5 MHz del centro, donde está la continua del
// mezclador, y los 2,5 MHz de cada borde, donde cae el filtro antialias. En modo intercalado el firmware toma en cada
// paso de 20 MHz dos sintonías, F y F + 5 MHz, y entre las dos cubren los 20 MHz sin huecos.
//
// Con N puntos de FFT el bin mide 20 MHz/N. Del bloque se toman las muestras desde la 1024 (las primeras, por si el
// sintetizador aún se está asentando) y se promedian todas las tramas de N que quepan (Welch sin solape, Blackman-Harris):
// con N pequeño, muchas tramas y un espectro con mucha menos varianza que el de hackrf_sweep, que usa una sola.
// Escala en dBFS: un tono complejo de fondo de escala en el centro de un bin da 0 dB.
//
// Con un rango estrecho una pasada dura milisegundos (de 80 a 120 MHz, 4 sintonías): no se manda cada una, sino, como
// mucho cada 0,1 s, la media en potencia y el máximo de todas las completadas desde el envío anterior (tomar()). Así el
// máximo retenido del navegador no pierde ninguna ráfaga y la traza actual tiene menos varianza.
#pragma once
#include <cstdint>
#include <vector>

#include "espectro.h"

namespace sintonia {

class CadenaBarrido {
public:
    static constexpr double FS = 20e6, PASO = 20e6, DESPLAZAMIENTO = 7.5e6;
    static constexpr int BYTES_BLOQUE = 16384, MUESTRAS_BLOQUE = BYTES_BLOQUE / 2, DESCARTE = 1024;
    /// Los N admitidos (bin de 2,5 MHz a 4,9 kHz) y el máximo de bins por pasada (lo que se manda a cada navegador).
    static const std::vector<int> puntos;
    static constexpr int MAX_BINS = 1 << 16;

    /// desde y hasta en MHz enteros (hasta − desde, múltiplo de 20); n, puntos de la FFT.
    CadenaBarrido(int desdeMHz, int hastaMHz, int n);
    /// Un bloque del firmware. Devuelve true si con él ha acabado una pasada (si no se ha tirado, queda en `pasada`).
    bool procesar(const uint8_t* p);
    /// Lo acumulado desde la llamada anterior: la media en potencia de las pasadas completas, en dBFS, y su máximo bin a
    /// bin. Devuelve cuántas pasadas eran (0: nada nuevo, y no toca los vectores).
    int tomar(std::vector<float>& media, std::vector<float>& maximo);
    /// Cambió la ganancia: la pasada en curso mezcla dos ganancias y lo acumulado del envío es de la anterior, así que
    /// se tiran los dos (los dBFS de antes y de después no son comparables: se vio el 14/12/2026, el máximo retenido se
    /// quedaba hasta 25 dB alto tras una subida de ganancia).
    void gananciaCambiada();
    /// Con la ganancia automática, las pasadas que saturan el ADC no se acumulan: su contenido es intermodulación.
    bool descartarSaturadas = true;
    long descartadas = 0;   // pasadas tiradas (por ganancia o por saturar)
    /// El N más fino que deja la pasada en MAX_BINS como mucho, si el pedido da más.
    static int puntosPara(int desdeMHz, int hastaMHz, int n);

    const int desdeMHz, hastaMHz, n;
    const double binHz;
    const int bins;
    std::vector<float> pasada;            // la última completa, dBFS; el bin k está en desde + k·binHz
    long pasadas = 0, bloques = 0, malos = 0, sintonias = 0;   // sintonías: bloques de la última pasada
    // s por pasada, de media en lo que resumió el último tomar(): los bloques llegan a ráfagas (una transferencia USB son
    // 16 bloques), así que con un rango estrecho el reloj entre dos pasadas seguidas mide el procesado, no la señal
    double duracion = 0;
    float picoADC = 0;                    // máx |x| de la última pasada, en LSB (0..128)
    double fraccionRecorte = 0;           // muestras en ±127/−128 de la última pasada
    int bitsADC = 8;                      // romper (pestaña «Cadena»): recuantificar a menos bits antes de la FFT

private:
    Espectrometro esp_;
    BufF xr_, xi_;
    std::vector<float> actual_, tmp_, maxAcc_;
    std::vector<double> sumaAcc_;
    int acumuladas_ = 0;
    bool tirarEnCurso_ = false;
    double inicioAcc_ = 0, finAcc_ = 0;
    long sintoniasActual_ = 0, recortes_ = 0, muestras_ = 0;
    float pico_ = 0;
    double inicio_ = -1;
};

}  // namespace sintonia
