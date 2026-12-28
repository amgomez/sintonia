// PLL de portadora de segundo orden (el del piloto de la FM es el mismo lazo, especializado en fm.h).
//   y = x·e^{−jθ};  c = LPF₁{y} (un polo, ~200 Hz);  e = arg c;  ω ← ω + kᵢ·e;  θ ← θ + ω + kₚ·e
// Con la portadora enganchada, c es real y positivo: |c| es su amplitud y la parte imaginaria de y sólo lleva
// ruido (en DSB la modulación va toda en fase). Las ganancias salen del ancho de banda de ruido Bn con ζ = 0,707
// (Gardner, «Phaselock Techniques»): θₙ = Bn·T/(ζ + 1/4ζ), kₚ = 4ζθₙ/(1 + 2ζθₙ + θₙ²), kᵢ = 4θₙ²/(…).
// El lazo sólo engancha cerca de la portadora (unas veces Bn): la adquisición gruesa, saltar a la raya del
// espectro, la hace quien lo usa con fijarFrecuencia().
#pragma once
#include <algorithm>
#include <cmath>

#include "util.h"

namespace sintonia {

/// Si el desvío medido de una portadora (Hz) cuadra con el error de reloj ya conocido (ppm = −δ/f·10⁶), para
/// afinarlo con ella: sólo dentro de ±150 Hz. Una portadora no es una referencia fiable: las espurias del propio
/// HackRF le salen a 0 Hz, y en aviación hay portadoras desplazadas kHz a propósito («climax»). El valor de partida
/// lo da la FM (la mediana de sus portadoras con RDS); éstas sólo lo afinan.
inline bool desvioCreible(double desvioHz, double f, double ppm) {
    return std::fabs(desvioHz + ppm * 1e-6 * f) < 150;
}

class PLLPortadora {
public:
    PLLPortadora(double fs, double anchoBanda = 30, double margenHz = 12'000, double anchoDetector = 200);
    void fijarAnchoBanda(double bn);
    /// Salta a una frecuencia (Hz) y deja la fase y el detector como estaban.
    void fijarFrecuencia(double hz);
    double frecuenciaHz() const { return frec_ * fs / (2 * PI); }
    void reiniciar();
    /// y = x·e^{−jθ} (la entrada con la portadora llevada a cero y a fase 0).
    void procesar(const float* xr, const float* xi, int n, float* yr, float* yi);

    const double fs;
    double anchoBanda = 0;
    float amplitud = 0;      // |c|
    float coherencia = 0;    // media de cos e
    bool enganchado = false;
    Historia errorFase{300}; // grados, a 100 Hz (3 s)

private:
    double fase_ = 0, frec_ = 0, kp_ = 0, ki_ = 0, limite_;
    float cr_ = 0, ci_ = 0, alfa_, alfaCoh_;
    int cada_, cuenta_ = 0;
};

}  // namespace sintonia
