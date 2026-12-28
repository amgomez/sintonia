#include "fm.h"

#include <cmath>

namespace sintonia {

// ---------------------------------------------------------------------------------------------

PLLPiloto::PLLPiloto(double fs_, double bn) : fs(fs_) {
    f0_ = 19'000 / fs;
    alfa_ = static_cast<float>(1 - std::exp(-2 * PI * 300 / fs));
    alfaCoh_ = static_cast<float>(1 - std::exp(-1 / (0.05 * fs)));
    diagCada_ = std::max(1, static_cast<int>(fs / 1000));
    fijarAnchoBanda(bn);
}

void PLLPiloto::fijarAnchoBanda(double bn) {
    anchoBanda = bn;
    const double zeta = 0.707;
    double t = bn / fs / (zeta + 1 / (4 * zeta));
    double den = 1 + 2 * zeta * t + t * t;
    kp_ = 4 * zeta * t / den / (2 * PI);
    ki_ = 4 * t * t / den / (2 * PI);
}

void PLLPiloto::reiniciar() {
    fase_ = 0; df_ = 0; l1r_ = l1i_ = l2r_ = l2i_ = 0; invAmp_ = 10;
    coherencia = 0; amplitud = 0; enganchado = false; muestrasEnganchado = 0;
    fasorR.vaciar(); fasorI.vaciar(); errorFase.vaciar(); errAcum_.vaciar(); frecAcum_.vaciar();
}

void PLLPiloto::procesar(const float* x, int n, float* sin2, float* cos3, float* sin3) {
    const float a = alfa_, ac = alfaCoh_;
    double fase = fase_, df = df_;
    float l1r = l1r_, l1i = l1i_, l2r = l2r_, l2i = l2i_;
    float coh = coherencia;
    const float inv = invAmp_;
    const double kp = kp_, ki = ki_, f0 = f0_;
    const double lim = 30 / fs;   // ±30 Hz de corrección como mucho
    for (int k = 0; k < n; k++) {
        float s, c;
        senoCoseno(fase, s, c);
        float xv = x[k];
        l1r += a * (xv * c - l1r);
        l1i += a * (-xv * s - l1i);
        l2r += a * (l1r - l2r);
        l2i += a * (l1i - l2i);
        double e = static_cast<double>(l2i * inv);
        coh += ac * (l2r * inv - coh);
        df += ki * e;
        if (df > lim) df = lim; else if (df < -lim) df = -lim;
        fase += f0 + df + kp * e;
        if (fase >= 1) fase -= 1; else if (fase < 0) fase += 1;
        if (sin2) sin2[k] = 2 * s * c;
        if (cos3) cos3[k] = c * (4 * c * c - 3);
        if (sin3) sin3[k] = s * (3 - 4 * s * s);
        if (++diagCuenta_ >= diagCada_) {
            diagCuenta_ = 0;
            float mod = std::sqrt(l2r * l2r + l2i * l2i);
            float im = std::max(mod, 1e-9f);
            float g = std::min(1.f, mod * 2 / std::max(amplitud, 1e-4f));
            fasorR.meter(l2r / im * g);
            fasorI.meter(l2i / im * g);
            double err = std::atan2(static_cast<double>(l2i), static_cast<double>(l2r)) * 180 / PI;
            errorFase.meter(static_cast<float>(err));
            if (enganchado) errAcum_.meter(err);
            frecAcum_.meter((f0 + df) * fs);
        }
    }
    fase_ = fase; df_ = df;
    l1r_ = l1r; l1i_ = l1i; l2r_ = l2r; l2i_ = l2i;
    coherencia = coh;
    float mod = std::sqrt(l2r * l2r + l2i * l2i);
    amplitud = 2 * mod;
    invAmp_ = 1 / std::max(mod, 1e-4f);
    if (enganchado) {
        if (coh < 0.6f || amplitud < 0.008f) { enganchado = false; muestrasEnganchado = 0; errAcum_.vaciar(); }
        else muestrasEnganchado += n;
    } else if (coh > 0.9f && amplitud > 0.015f) {
        enganchado = true;
    }
}

// ---------------------------------------------------------------------------------------------

DecodificadorEstereo::DecodificadorEstereo(double fsE, size_t maxEntrada)
    : fsEntrada(fsE), fsAudio(fsE / 5), lat_(maxEntrada), m_(maxEntrada / 5 + 16), s_(maxEntrada / 5 + 16) {
    auto h = diseno::pasoBajo(15'000, 18'500, fsEntrada, 60);
    mono_ = std::make_unique<DecimadorReal>(5, h, maxEntrada);
    lateral_ = std::make_unique<DecimadorReal>(5, h, maxEntrada);
    alfaDeenf_ = static_cast<float>(1 - std::exp(-1 / (fsAudio * 50e-6)));
    pasoMezcla_ = static_cast<float>(1 / (0.3 * fsAudio));
}

void DecodificadorEstereo::reiniciar() {
    mono_->reiniciar();
    lateral_->reiniciar();
    yl_ = 0; yr_ = 0; mezcla_ = 0;
}

int DecodificadorEstereo::procesar(const float* mpx, const float* sin2, int n, bool estereo, float* l, float* r) {
    lat_.asegurar(n);
    m_.asegurar(n / 5 + 16);
    s_.asegurar(n / 5 + 16);
    for (int k = 0; k < n; k++) lat_.p[k] = -2.f * (mpx[k] * sin2[k]);
    int c1 = mono_->procesar(mpx, n, m_.p);
    int c2 = lateral_->procesar(lat_.p, n, s_.p);
    int c = std::min(c1, c2);
    float objetivo = (estereo && !forzarMono) ? 1.f : 0.f;
    const float a = alfaDeenf_;
    float yl = yl_, yr = yr_, mz = mezcla_;
    for (int k = 0; k < c; k++) {
        if (mz < objetivo) mz = std::min(objetivo, mz + pasoMezcla_);
        else if (mz > objetivo) mz = std::max(objetivo, mz - pasoMezcla_);
        float xl = m_.p[k] + mz * s_.p[k];
        float xr = m_.p[k] - mz * s_.p[k];
        if (desenfasis) {
            yl += a * (xl - yl);
            yr += a * (xr - yr);
            l[k] = yl; r[k] = yr;
        } else {
            l[k] = xl; r[k] = xr;
        }
    }
    yl_ = yl; yr_ = yr; mezcla_ = mz;
    return c;
}

}  // namespace sintonia
