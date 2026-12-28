// Modo FM estrecha: cadena de la emisora a ~48 kHz, con piezas de la biblioteca (src/dsp).
//
//   x (CanalizadorFino) ─┬─ espectro del canal
//                        └─ NCO: la portadora esperada (error de reloj + AFC) a 0 Hz ─ filtro del canal ─ yf
//   yf ─ discriminador polar (normalizado a la desviación nominal) ─ d
//   d ─┬─ paso alto (≥ 6 kHz) ─ potencia: el silenciador por ruido
//      ├─ paso bajo 300 Hz, ↓40 ─ banco de Goertzel: el subtono CTCSS
//      ├─ decodificador C4FM / YSF (RRC α=0,2 → 4-FSK → FICH/DCH → vocoder AMBE+2/IMBE) ─ conmutación AMS
//      └─ paso alto 300 Hz (Butterworth de 6.º orden) ─ paso bajo 3 kHz ─ desénfasis ─ silenciador ─ audio
//
// Silenciador por ruido: sin portadora, el discriminador da ruido en toda su banda; con portadora, por encima de la
// voz se queda casi en nada (el «quieting»). Se mide el ruido por encima de 6 kHz y se compara con el de sin señal
// (el máximo reciente, que baja despacio): abre cuando ha caído más que el margen elegido. No depende de la ganancia.
// AFC: la media del discriminador es el error de frecuencia; con el silenciador abierto corrige el NCO, y tras 1 s
// abierto el desvío entra en el error de reloj aprendido (el mismo que el de la AM: es el del HackRF).
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "detectores.h"
#include "espectro.h"
#include "filtros.h"
#include "mejora_voz.h"
#include "goertzel.h"
#include "nco.h"
#include "util.h"
#include "ysf.h"

namespace sintonia {

class CadenaNFM {
public:
    static const std::vector<double> anchos;      // del filtro del canal (Hz, total)
    static const std::vector<double> subtonos;    // CTCSS (Hz)

    explicit CadenaNFM(double fs, bool ligero = false);
    void sintonizada(double frecuencia, double residuoHz);
    void fijarAncho(double bw);
    /// Prellena los filtros de diezmado 1 para que cada bloque de m muestras produzca exactamente m muestras de audio.
    void alinear();
    void procesar(const float* re, const float* im, int n);
    void decaer() { if (ysf) ysf->decaer(); }
    double desvioHz() const { return centro_ - residuo; }
    bool c4fmActivo() const { return c4fm && ysf && ysf->activo; }

    const double fs;
    double frecuencia = 0, residuo = 0, ancho = 0, desviacion = 2'500;
    bool desenfasis = true;
    bool c4fm = true;      // conmutación automática AMS a voz C4FM/YSF al detectar sincronismo válido
    bool ligero = false;   // sin espectros, Goertzel ni trazas C4FM (para canales en paralelo del mezclador)
    double ppmReloj = 0;
    Silenciador silenciador;
    MejoraVoz mejora;      // su umbral es el margen de «quieting» (dB); NaN, sin silenciador
    std::unique_ptr<DecodificadorYSF> ysf;
    EspectroDeslizante espCanal{1024, false}, espDisc{1024, true};
    Historia desvioHist{300}, ruidoHist{300};   // a 10 Hz (30 s)
    std::vector<float> ctcss;                   // potencia de cada subtono (dB, relativa a la desviación nominal)
    float nivelDB = -140, ruidoDB = 0, ruidoRefDB = 0, desvPicoHz = 0, nivelAudioDB = -100;
    double subtono = 0;                         // Hz; 0 si no hay
    float desvSubtonoHz = 0;

    std::function<void(const float*, const float*, int)> alAudio;

private:
    void cadaDecima();
    NCO nco_;
    double centro_ = 0;
    std::unique_ptr<DecimadorComplejo> filtro_;
    std::unique_ptr<Discriminador> disc_;
    Biquad ruido1_, ruido2_, ct1_, ct2_, voz_[3];
    std::unique_ptr<DecimadorReal> lp3k_;
    BancoGoertzel banco_;
    float desenf_ = 0, alfaDesenf_, gananciaDesenf_;
    float mezclaYsf_ = 0, pasoMezclaYsf_ = 0;
    int faseCT_ = 0;
    BufC y_{1 << 16}, yf_{1 << 16};
    BufF d_{1 << 16}, dHz_{1 << 16}, ysfAu_{1 << 16}, t_{1 << 16}, v_{1 << 16}, ct_{1 << 12};
    int muestras_ = 0, deciAbierto_ = 0;
    double potencia_ = 0, potRuido_ = 0, sumaD_ = 0, potAudio_ = 0, potRapida_ = 0;
    int muestrasRapidas_ = 0;
    float pico_ = 0;
};

class BancoPolifasico;
class CanalizadorFino;
class Reparto;

/// Demodulación simultánea de varios canales NFM dentro de la ventana del HackRF y mezcla en mono.
/// Cuando fs admite el banco polifásico de 100 kHz (todos los muestreos del HackRF), extrae todas las subbandas
/// de 200 kHz a la vez en O(1) con una sola pasada del banco y baja cada canal activo ↓4 a 50 kHz; si una
/// grabación usa otra fs, cae en canalizadores finos en paralelo. Cada canal conserva su estado y su silenciador
/// propio al encender o apagar otros canales.
class MezcladorNFM {
public:
    struct Entrada {
        int indice;
        double f;
    };

    MezcladorNFM(double fs, Reparto* reparto, size_t maxBloque = 1 << 18);
    ~MezcladorNFM();
    MezcladorNFM(const MezcladorNFM&) = delete;
    MezcladorNFM& operator=(const MezcladorNFM&) = delete;

    void configurar(double fc, const std::vector<Entrada>& entradas, double ancho, double silenciadorDB,
                    bool desenfasis, bool c4fm, double ppmReloj, float ruidoRefDB, const AjustesMejora& mejora);
    void aplicarAjustes(double ancho, double silenciadorDB, bool desenfasis, bool c4fm, double ppmReloj,
                        const AjustesMejora& mejora);
    int procesar(const float* re, const float* im, int n, float* salida);

    double fsAudio() const { return fsAudio_; }
    bool vacio() const { return canales_.empty(); }
    const std::set<int>& abiertos() const { return abiertos_; }
    const std::map<int, std::string>& c4fm() const { return c4fm_; }
    bool usaPolifasico() const { return pfb_ != nullptr; }

private:
    struct Canal {
        int indice = -1;
        double f = 0;
        int bin = -1;
        int slot = -1;
        double df = 0;
        NCO nco;
        std::unique_ptr<DecimadorComplejo> dec4;
        std::unique_ptr<CanalizadorFino> canFino;
        std::unique_ptr<CadenaNFM> cadena;
        BufC mez{1 << 13}, ch{1 << 13};
        BufF audio{1 << 13};
        int nAudio = 0;
    };

    double fs_, fsAudio_ = 50'000;
    double fc_ = NAN;
    Reparto* reparto_ = nullptr;
    size_t maxBloque_;
    std::unique_ptr<BancoPolifasico> pfb_;
    std::vector<float> h4_;
    int rem4_ = 0;
    std::vector<std::unique_ptr<Canal>> canales_;
    std::set<int> abiertos_;
    std::map<int, std::string> c4fm_;
    float ganancia_ = 1.f, pasoGan_ = 0.002f;
};

}  // namespace sintonia
