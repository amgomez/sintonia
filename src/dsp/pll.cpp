#include "pll.h"

#include <algorithm>
#include <cmath>

namespace sintonia {

PLLPortadora::PLLPortadora(double fs_, double bn, double margenHz, double anchoDetector)
    : fs(fs_), limite_(2 * PI * margenHz / fs_) {
    alfa_ = static_cast<float>(1 - std::exp(-2 * PI * anchoDetector / fs));
    alfaCoh_ = static_cast<float>(1 - std::exp(-1 / (0.2 * fs)));
    cada_ = std::max(1, static_cast<int>(fs / 100));
    fijarAnchoBanda(bn);
}

void PLLPortadora::fijarAnchoBanda(double bn) {
    anchoBanda = bn;
    const double zeta = 0.707;
    double tn = bn / fs / (zeta + 1 / (4 * zeta));
    double d = 1 + 2 * zeta * tn + tn * tn;
    kp_ = 4 * zeta * tn / d;
    ki_ = 4 * tn * tn / d;
}

void PLLPortadora::fijarFrecuencia(double hz) { frec_ = std::clamp(2 * PI * hz / fs, -limite_, limite_); }

void PLLPortadora::reiniciar() {
    fase_ = 0;
    cr_ = ci_ = 0;
    coherencia = 0;
    enganchado = false;
    errorFase.vaciar();
}

void PLLPortadora::procesar(const float* xr, const float* xi, int n, float* yr, float* yi) {
    const double dosPi = 2 * PI, inv = 1 / dosPi;
    for (int k = 0; k < n; k++) {
        float s, c;
        senoCoseno(fase_ * inv, s, c);
        float a = xr[k] * c + xi[k] * s;
        float b = xi[k] * c - xr[k] * s;
        yr[k] = a;
        yi[k] = b;
        cr_ += alfa_ * (a - cr_);
        ci_ += alfa_ * (b - ci_);
        float e = atan2r(ci_, cr_);
        frec_ = std::clamp(frec_ + ki_ * e, -limite_, limite_);
        fase_ += frec_ + kp_ * e;
        if (fase_ >= dosPi) fase_ -= dosPi;
        else if (fase_ < 0) fase_ += dosPi;
        float mod = std::sqrt(cr_ * cr_ + ci_ * ci_);
        coherencia += alfaCoh_ * ((mod > 0 ? cr_ / mod : 0) - coherencia);
        if (++cuenta_ >= cada_) {
            cuenta_ = 0;
            errorFase.meter(static_cast<float>(e * 180 / PI));
        }
    }
    amplitud = std::sqrt(cr_ * cr_ + ci_ * ci_);
    // con histéresis, para que el indicador no parpadee en el umbral
    if (!enganchado && coherencia > 0.9f) enganchado = true;
    else if (enganchado && coherencia < 0.7f) enganchado = false;
}

}  // namespace sintonia
