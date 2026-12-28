#include "cma.h"

#include <cmath>

namespace sintonia {

EcualizadorCMA::EcualizadorCMA(int coeficientes, double fs_)
    : n(coeficientes), fs(fs_), centro(coeficientes / 3), wr_(n, 0.f), wi_(n, 0.f), lr_(2 * n, 0.f), li_(2 * n, 0.f) {
    wr_[centro] = 1;
    alfaCoste_ = static_cast<float>(1 - std::exp(-1 / (0.2 * fs)));
}

void EcualizadorCMA::reiniciar() {
    std::fill(wr_.begin(), wr_.end(), 0.f);
    std::fill(wi_.begin(), wi_.end(), 0.f);
    wr_[centro] = 1;
    costeEntrada = 0;
    costeSalida = 0;
}

void EcualizadorCMA::procesar(const float* xr, const float* xi, int cuenta, float* xnr, float* xni, float* yr,
                              float* yi) {
    if (cuenta <= 0) return;
    // CAG por bloque
    float pr = 0, pi = 0;
    for (int k = 0; k < cuenta; k++) { pr += xr[k] * xr[k]; pi += xi[k] * xi[k]; }
    float pb = (pr + pi) / static_cast<float>(cuenta);
    potencia_ += 0.2f * (pb - potencia_);
    float g = 1 / std::sqrt(std::max(potencia_, 1e-12f));
    for (int k = 0; k < cuenta; k++) { xnr[k] = xr[k] * g; xni[k] = xi[k] * g; }

    const float a = alfaCoste_;
    float ce = costeEntrada, cs = costeSalida;
    const float mu = this->mu / static_cast<float>(n);
    const int N = n;
    int pos = pos_;
    float* lr = lr_.data();
    float* li = li_.data();
    float* wr = wr_.data();
    float* wi = wi_.data();
    for (int k = 0; k < cuenta; k++) {
        float xrv = xnr[k], xiv = xni[k];
        // Limitador (el de todo receptor de FM): la envolvente es constante, así que recortar |x| a 3 no quita
        // nada útil, y una ráfaga corta dentro de un bloque débil ya no dispara el error cúbico.
        float m2e = xrv * xrv + xiv * xiv;
        if (m2e > 9) {
            float gg = 3 / std::sqrt(m2e);
            xrv *= gg; xiv *= gg;
            xnr[k] = xrv; xni[k] = xiv;
        }
        // la muestra nueva entra en pos y pos+n: ventana contigua [pos, pos+n) con la más nueva al principio
        pos = pos == 0 ? N - 1 : pos - 1;
        lr[pos] = xrv; lr[pos + N] = xrv;
        li[pos] = xiv; li[pos + N] = xiv;
        float m2x = xrv * xrv + xiv * xiv - 1;
        ce += a * (m2x * m2x - ce);
        if (!activo) { yr[k] = xrv; yi[k] = xiv; continue; }
        float sr = 0, si = 0;
        const float* ur = lr + pos;
        const float* ui = li + pos;
        for (int j = 0; j < N; j++) {
            sr += wr[j] * ur[j] - wi[j] * ui[j];
            si += wr[j] * ui[j] + wi[j] * ur[j];
        }
        float m2 = sr * sr + si * si - 1;
        // Divergencia (también NaN, que no pasa la comparación): coeficientes a la identidad
        if (!(m2 < 1e3f)) {
            for (int j = 0; j < N; j++) { wr[j] = 0; wi[j] = 0; }
            wr[centro] = 1;
            reinicios++;
            yr[k] = xrv; yi[k] = xiv;
            continue;
        }
        yr[k] = sr; yi[k] = si;
        cs += a * (m2 * m2 - cs);
        // e = (|y|² − 1)·y ;  w ← w − μ·e·x*
        float er = mu * m2 * sr, ei = mu * m2 * si;
        for (int j = 0; j < N; j++) {
            wr[j] -= er * ur[j] + ei * ui[j];
            wi[j] -= ei * ur[j] - er * ui[j];
        }
    }
    pos_ = pos;
    costeEntrada = ce;
    costeSalida = activo ? cs : ce;
    // Protección: si los coeficientes se disparan, se reinicia
    float norma = 0;
    for (int j = 0; j < N; j++) norma += wr[j] * wr[j] + wi[j] * wi[j];
    if (!std::isfinite(norma) || norma > 100) { reiniciar(); reinicios++; }
    if (!std::isfinite(potencia_)) potencia_ = 1;
}

std::vector<float> EcualizadorCMA::coeficientesDB() const {
    std::vector<float> r(n);
    for (int j = 0; j < n; j++) r[j] = 10 * std::log10(std::max(wr_[j] * wr_[j] + wi_[j] * wi_[j], 1e-8f));
    return r;
}

std::vector<float> EcualizadorCMA::canalEstimadoDB(int puntos) const {
    std::vector<float> r(puntos);
    for (int k = 0; k < puntos; k++) {
        double f = static_cast<double>(k) / (puntos - 1) - 0.5;   // ciclos/muestra
        double sr = 0, si = 0;
        for (int j = 0; j < n; j++) {
            double ang = -2 * PI * f * (j - centro);
            sr += wr_[j] * std::cos(ang) - wi_[j] * std::sin(ang);
            si += wr_[j] * std::sin(ang) + wi_[j] * std::cos(ang);
        }
        r[k] = static_cast<float>(-10 * std::log10(std::max(sr * sr + si * si, 1e-12)));
    }
    return r;
}

}  // namespace sintonia
