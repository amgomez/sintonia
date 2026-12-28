// Modo AM: cadena de la emisora a ~48 kHz, hecha con piezas de la biblioteca (src/dsp).
//
//   x (CanalizadorFino, ±16 kHz) ─┬─ espectro del canal ──▶ adquisición: la raya más alta a ±10 kHz
//                                 └─ PLLPortadora: y = x·e^{−jθ} (portadora a 0 Hz y fase 0)
//   y ─ filtro del canal (±ancho/2, centrado en la portadora real) ─ yf
//   yf ─ envolvente |yf|  o  síncrono Re{yf} (sólo con el PLL enganchado) ─ AGC: m = d/A − 1 ─ silenciador ─ audio
//
// El filtro del canal va después del PLL y no en el canalizador porque la portadora no cae donde dice el dial: el
// reloj del HackRF se desvía unos ppm, y a 125 MHz eso son kHz, más que medio canal. Con la portadora enganchada
// se aprende ese error (ppmReloj) y se usa para colocar el lazo al sintonizar otra emisora.
// Medidas: nivel del canal, C/N = A² / 2·E[Im{yf}²] (en DSB la modulación va toda en fase: la cuadratura es ruido),
// índice de modulación de pico, desvío de la portadora y su historia.
#pragma once
#include <functional>
#include <memory>
#include <vector>

#include "detectores.h"
#include "espectro.h"
#include "filtros.h"
#include "mejora_voz.h"
#include "pll.h"
#include "util.h"
#include "visual.h"

namespace sintonia {

class CadenaAM {
public:
    static const std::vector<double> anchos;   // del filtro del canal (Hz, total)
    static const std::vector<double> pasos;    // de sintonía (Hz), los mismos en la FM estrecha

    explicit CadenaAM(double fs);
    /// Tras sintonizar: frecuencia nominal y lo que el canalizador no pudo desplazar (residuo de su rejilla).
    void sintonizada(double frecuencia, double residuoHz);
    void fijarAncho(double bw);
    void procesar(const float* re, const float* im, int n);
    void decaer() { constelacion.decaer(0.8f); }
    /// Desvío de la portadora respecto a la frecuencia nominal (Hz).
    double desvioHz() const { return pll.frecuenciaHz() - residuo; }

    const double fs;
    double frecuencia = 0, residuo = 0, ancho = 0;
    bool sincrono = false;
    double ppmReloj = 0;          // error del reloj aprendido: ppm = −δ/f·10⁶ (el signo de la FM)
    PLLPortadora pll;
    NormalizadorAM agc;
    Silenciador silenciador;
    MejoraVoz mejora;
    EspectroDeslizante espCanal{1024, false}, espAudio{1024, true};
    Densidad constelacion{140, 140, -2.2f, 2.2f, -2.2f, 2.2f};
    Historia desvioHist{300}, nivelHist{300};   // a 10 Hz (30 s)
    float nivelDB = -140, cnrDB = NAN, indicePico = 0, nivelAudioDB = -100;
    bool usandoSincrono = false, hayPortadora = false;

    std::function<void(const float*, const float*, int)> alAudio;

private:
    void cadaDecima();
    std::unique_ptr<DecimadorComplejo> filtro_;
    BufC y_{1 << 16}, yf_{1 << 16};
    BufF d_{1 << 16}, m_{1 << 16};
    int muestras_ = 0, decimas_ = 0;
    double potencia_ = 0, potQ_ = 0, potAudio_ = 0;
    float pico_ = 0;
    int deciEnganchado_ = 0;
};

}  // namespace sintonia
