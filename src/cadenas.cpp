#include "cadenas.h"

#include <cmath>

namespace sintonia {

CadenaEmisora::CadenaEmisora(double fs_)
    : fs(fs_), cma(24, fs_), disc(fs_), pll(fs_), estereo(fs_, maxN), rds(fs_, maxN),
      mpxSuave(1024, -120.f), mpxDB_(1024, -120.f) {
    rds.observador = this;
    rds.datos = &datos;
}

void CadenaEmisora::reiniciar() {
    cma.reiniciar(); disc.reiniciar(); pll.reiniciar(); estereo.reiniciar(); rds.reiniciar(); datos.reiniciar();
    iqAntes.vaciar(); iqDespues.vaciar(); constPre.vaciar(); constPost.vaciar(); ojo.vaciar(); gonio.vaciar();
    costeHistA.vaciar(); costeHistD.vaciar();
    desvioPortadora = Suavizado(0, 0.02);
}

void CadenaEmisora::decaer() {
    iqAntes.decaer(0.6f); iqDespues.decaer(0.6f);
    constPre.decaer(0.82f); constPost.decaer(0.82f); ojo.decaer(0.85f);
    gonio.decaer(0.7f);
}

void CadenaEmisora::gauss(float& a, float& b) {
    // xorshift64* y Box-Muller
    rng_ ^= rng_ >> 12; rng_ ^= rng_ << 25; rng_ ^= rng_ >> 27;
    double u = static_cast<double>((rng_ * 2685821657736338717ULL) >> 11) / static_cast<double>(1ULL << 53);
    rng_ ^= rng_ >> 12; rng_ ^= rng_ << 25; rng_ ^= rng_ >> 27;
    double v = static_cast<double>((rng_ * 2685821657736338717ULL) >> 11) / static_cast<double>(1ULL << 53);
    double r = std::sqrt(-2 * std::log(std::max(u, 1e-300)));
    a = static_cast<float>(r * std::cos(2 * PI * v));
    b = static_cast<float>(r * std::sin(2 * PI * v));
}

void CadenaEmisora::procesar(float* re, float* im, int n) {
    if (n <= 0) return;
    float pr = 0, pi = 0;
    for (int k = 0; k < n; k++) { pr += re[k] * re[k]; pi += im[k] * im[k]; }
    float potencia = (pr + pi) / static_cast<float>(n);
    nivelCanal += 0.2f * (10 * std::log10(std::max(potencia, 1e-14f)) - nivelCanal);

    if (hayRuido) {
        // ruido blanco gaussiano complejo con la potencia relativa pedida
        float sigma = std::sqrt(potencia / static_cast<float>(std::pow(10, snrRuido / 10)) / 2);
        for (int k = 0; k < n; k++) {
            float a, b;
            gauss(a, b);
            re[k] += sigma * a;
            im[k] += sigma * b;
        }
    }

    cma.procesar(re, im, n, xn_.re.p, xn_.im.p, y_.re.p, y_.im.p);
    for (int k = 0; k < n; k += 3) {
        iqAntes.meter(xn_.re[k], xn_.im[k]);
        iqDespues.meter(y_.re[k], y_.im[k]);
    }

    float* mpx = mpx_.p;
    disc.procesar(y_.re.p, y_.im.p, n, mpx);
    // Red de seguridad: si algo deja un NaN antes del MPX, se reinicia la cadena entera y el bloque va a cero,
    // antes de que llegue al PLL, al desénfasis o al RDS (IIR que lo guardarían para siempre).
    float suma = 0;
    for (int k = 0; k < n; k++) suma += mpx[k];
    if (!std::isfinite(suma)) {
        if (bitacora) bitacora("cadena: MPX no finito, se reinicia (CMA reiniciado " + std::to_string(cma.reinicios) + " veces)");
        reiniciar();
        std::memset(mpx, 0, n * sizeof(float));
        suma = 0;
    }
    float media = suma / static_cast<float>(n);
    desvioPortadora.meter(static_cast<double>(media) * 75'000);
    float pico = 0;
    for (int k = 0; k < n; k++) pico = std::max(pico, std::fabs(mpx[k]));
    desvPico = std::max(pico * 75, desvPico * 0.995f);

    // Espectro del MPX (tramas de 2048, 4 por fila)
    colaMPX_.asegurar(enCola_ + n);
    std::memcpy(colaMPX_.p + enCola_, mpx, n * sizeof(float));
    enCola_ += n;
    int usadas = 0;
    while (enCola_ - usadas >= espMPX_.n()) {
        espMPX_.acumular(colaMPX_.p + usadas, nullptr);
        usadas += espMPX_.n();
        if (espMPX_.tramas() >= 4) {
            espMPX_.volcar(mpxDB_.data());
            for (size_t j = 0; j < mpxDB_.size(); j++) mpxSuave[j] += 0.25f * (mpxDB_[j] - mpxSuave[j]);
            if (filasMPX.size() < 64) filasMPX.push_back(mpxDB_);
        }
    }
    if (usadas > 0) {
        std::memmove(colaMPX_.p, colaMPX_.p + usadas, (enCola_ - usadas) * sizeof(float));
        enCola_ -= usadas;
    }

    pll.procesar(mpx, n, sin2_.p, cos3_.p, sin3_.p);
    int c = estereo.procesar(mpx, sin2_.p, n, pll.enganchado, aL_.p, aR_.p);
    if (c > 0) {
        // Segunda red, por si el NaN nace después del MPX
        float s = 0;
        for (int k = 0; k < c; k++) s += aL_.p[k];
        if (!std::isfinite(s)) {
            if (bitacora) bitacora("cadena: audio no finito, se reinicia (CMA reiniciado " + std::to_string(cma.reinicios) + " veces)");
            reiniciar();
            std::memset(aL_.p, 0, c * sizeof(float));
            std::memset(aR_.p, 0, c * sizeof(float));
        }
        if (alAudio) alAudio(aL_.p, aR_.p, c);
        double sl = 0, sr = 0;
        for (int k = 0; k < c; k++) { sl += aL_.p[k] * aL_.p[k]; sr += aR_.p[k] * aR_.p[k]; }
        float rl = static_cast<float>(std::sqrt(sl / c)), rr = static_cast<float>(std::sqrt(sr / c));
        nivelL += 0.3f * (20 * std::log10(std::max(rl, 1e-7f)) - nivelL);
        nivelR += 0.3f * (20 * std::log10(std::max(rr, 1e-7f)) - nivelR);
        float ref = std::max({rl, rr, 1e-5f});
        escalaGonio_ += 0.05f * (0.35f / ref - escalaGonio_);
        float g = escalaGonio_ / std::sqrt(2.f);
        for (int j = 0; j < c; j += 2) {
            float l = aL_.p[j], r = aR_.p[j];
            gonio.meter((l - r) * g, (l + r) * g);
        }
    }
    rds.procesar(mpx, n, cos3_.p, sin3_.p, pll.enganchado);
    costeHistA.meter(cma.costeEntrada);
    costeHistD.meter(cma.costeSalida);
}

// ---------------------------------------------------------------------------------------------

MonitorEmisora::MonitorEmisora(double f, int c, double fs, size_t maxEntrada)
    : frecuencia(f), canal(c), disc(fs), pll(fs), rds(fs, maxEntrada), datos(false),
      mpx_(maxEntrada), cos3_(maxEntrada), sin3_(maxEntrada) {
    rds.datos = &datos;
}

void MonitorEmisora::procesar(float* re, float* im, int n) {
    if (n <= 0) return;
    float pr = 0, pi = 0;
    for (int k = 0; k < n; k++) { pr += re[k] * re[k]; pi += im[k] * im[k]; }
    nivelDB += 0.1f * (10 * std::log10(std::max((pr + pi) / static_cast<float>(n), 1e-14f)) - nivelDB);
    mpx_.asegurar(n); cos3_.asegurar(n); sin3_.asegurar(n);
    disc.procesar(re, im, n, mpx_.p);
    float suma = 0;
    for (int k = 0; k < n; k++) suma += mpx_.p[k];
    desvio.meter(static_cast<double>(suma / static_cast<float>(n)) * 75'000);
    pll.procesar(mpx_.p, n, nullptr, cos3_.p, sin3_.p);
    rds.procesar(mpx_.p, n, cos3_.p, sin3_.p, pll.enganchado);
}

}  // namespace sintonia
