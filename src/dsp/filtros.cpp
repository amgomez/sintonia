#include "filtros.h"

#include <cmath>
#include <cstdio>

namespace sintonia {

namespace diseno {

double besselI0(double x) {
    double suma = 1, termino = 1, k = 1;
    double q = x * x / 4;
    do {
        termino *= q / (k * k);
        suma += termino;
        k += 1;
    } while (termino > 1e-14 * suma);
    return suma;
}

void kaiser(double a, double df, int& n, double& beta) {
    n = static_cast<int>(std::ceil((a - 8) / (2.285 * 2 * PI * df))) + 1;
    if (a > 50) beta = 0.1102 * (a - 8.7);
    else if (a >= 21) beta = 0.5842 * std::pow(a - 21, 0.4) + 0.07886 * (a - 21);
    else beta = 0;
    n = std::max(n, 3) | 1;
}

std::vector<float> sincKaiser(int n, double fc, double beta) {
    double m = (n - 1) / 2.0;
    double i0b = besselI0(beta);
    std::vector<double> h(n);
    double s = 0;
    for (int k = 0; k < n; k++) {
        double t = k - m;
        double sinc = std::fabs(t) < 1e-12 ? 2 * fc : std::sin(2 * PI * fc * t) / (PI * t);
        double r = m > 0 ? t / m : 0;
        h[k] = sinc * besselI0(beta * std::sqrt(std::max(0.0, 1 - r * r))) / i0b;
        s += h[k];
    }
    std::vector<float> out(n);
    for (int k = 0; k < n; k++) out[k] = static_cast<float>(h[k] / s);
    return out;
}

std::vector<float> pasoBajo(double paso, double eliminada, double fs, double atenuacion) {
    int n;
    double beta;
    kaiser(atenuacion, (eliminada - paso) / fs, n, beta);
    return sincKaiser(n, (paso + eliminada) / 2 / fs, beta);
}

std::vector<float> raizCosenoAlzado(double sps, double beta, int simbolos) {
    int n = static_cast<int>(std::round(simbolos * sps)) | 1;
    double m = (n - 1) / 2.0;
    std::vector<double> h(n);
    double s = 0;
    for (int k = 0; k < n; k++) {
        double t = (k - m) / sps;
        double v;
        if (std::fabs(t) < 1e-9) {
            v = 1 - beta + 4 * beta / PI;
        } else if (beta > 0 && std::fabs(1 - std::pow(4 * beta * t, 2)) < 1e-6) {
            v = beta / std::sqrt(2.0) *
                ((1 + 2 / PI) * std::sin(PI / (4 * beta)) + (1 - 2 / PI) * std::cos(PI / (4 * beta)));
        } else {
            v = (std::sin(PI * t * (1 - beta)) + 4 * beta * t * std::cos(PI * t * (1 + beta))) /
                (PI * t * (1 - std::pow(4 * beta * t, 2)));
        }
        h[k] = v;
        s += v;
    }
    std::vector<float> out(n);
    for (int k = 0; k < n; k++) out[k] = static_cast<float>(h[k] / s);
    return out;
}

std::vector<float> respuesta(const std::vector<float>& h, double fs, double hasta, int puntos) {
    double m = (h.size() - 1) / 2.0;
    std::vector<float> r(puntos);
    for (int k = 0; k < puntos; k++) {
        double w = 2 * PI * hasta * k / (puntos - 1) / fs;
        double a = 0;
        for (size_t n = 0; n < h.size(); n++) a += h[n] * std::cos(w * (n - m));
        r[k] = static_cast<float>(20 * std::log10(std::max(std::fabs(a), 1e-10)));
    }
    return r;
}

}  // namespace diseno

// ---------------------------------------------------------------------------------------------

std::vector<float> DisenoPasoBajo::coeficientes(bool sinAntialias, int acortar) const {
    if (sinAntialias) return {1.f};
    int n;
    double beta;
    diseno::kaiser(atenuacion, (eliminada - paso) / fs, n, beta);
    if (acortar > 1) n = std::max(3, n / acortar) | 1;
    return diseno::sincKaiser(n, (paso + eliminada) / 2 / fs, beta);
}

DecimadorComplejo::DecimadorComplejo(int decimacion, std::vector<float> c, size_t maxEntrada)
    : d_(std::max(decimacion, 1)), p_(0), re_(1), im_(1) {
    if (static_cast<int>(c.size()) < d_) c.resize(d_, 0.f);
    h_ = std::move(c);
    p_ = static_cast<int>(h_.size());
    re_.asegurar(p_ + maxEntrada);
    im_.asegurar(p_ + maxEntrada);
}

void DecimadorComplejo::cambiar(std::vector<float> c) {
    if (static_cast<int>(c.size()) < d_) c.resize(d_, 0.f);
    h_ = std::move(c);
    p_ = static_cast<int>(h_.size());
    re_.asegurar(p_ + (1 << 18));
    im_.asegurar(p_ + (1 << 18));
    if (guardadas_ > static_cast<size_t>(p_ - 1)) {
        size_t quitar = guardadas_ - (p_ - 1);
        std::memmove(re_.p, re_.p + quitar, (p_ - 1) * sizeof(float));
        std::memmove(im_.p, im_.p + quitar, (p_ - 1) * sizeof(float));
        guardadas_ = p_ - 1;
    }
}

int DecimadorComplejo::procesar(const float* xr, const float* xi, int n, float* yr, float* yi) {
    re_.asegurar(guardadas_ + n);
    im_.asegurar(guardadas_ + n);
    std::memcpy(re_.p + guardadas_, xr, n * sizeof(float));
    std::memcpy(im_.p + guardadas_, xi, n * sizeof(float));
    size_t total = guardadas_ + n;
    if (total < static_cast<size_t>(p_)) { guardadas_ = total; return 0; }
    int cuenta = static_cast<int>((total - p_) / d_) + 1;
    const float* __restrict hp = h_.data();
    const int p = p_, d = d_;
    for (int k = 0; k < cuenta; k++) {
        const float* __restrict a = re_.p + static_cast<size_t>(k) * d;
        const float* __restrict b = im_.p + static_cast<size_t>(k) * d;
        float sr = 0, si = 0;
#pragma omp simd reduction(+ : sr, si)
        for (int j = 0; j < p; j++) { sr += a[j] * hp[j]; si += b[j] * hp[j]; }
        yr[k] = sr;
        yi[k] = si;
    }
    size_t consumidas = static_cast<size_t>(cuenta) * d;
    size_t quedan = total - consumidas;
    std::memmove(re_.p, re_.p + consumidas, quedan * sizeof(float));
    std::memmove(im_.p, im_.p + consumidas, quedan * sizeof(float));
    guardadas_ = quedan;
    return cuenta;
}

DecimadorReal::DecimadorReal(int decimacion, std::vector<float> c, size_t maxEntrada)
    : d_(std::max(decimacion, 1)), p_(0), x_(1) {
    if (static_cast<int>(c.size()) < d_) c.resize(d_, 0.f);
    h_ = std::move(c);
    p_ = static_cast<int>(h_.size());
    x_.asegurar(p_ + maxEntrada);
}

int DecimadorReal::procesar(const float* entrada, int n, float* y) {
    x_.asegurar(guardadas_ + n);
    std::memcpy(x_.p + guardadas_, entrada, n * sizeof(float));
    size_t total = guardadas_ + n;
    if (total < static_cast<size_t>(p_)) { guardadas_ = total; return 0; }
    int cuenta = static_cast<int>((total - p_) / d_) + 1;
    const float* __restrict hp = h_.data();
    const int p = p_, d = d_;
    for (int k = 0; k < cuenta; k++) {
        const float* __restrict a = x_.p + static_cast<size_t>(k) * d;
        float s = 0;
#pragma omp simd reduction(+ : s)
        for (int j = 0; j < p; j++) s += a[j] * hp[j];
        y[k] = s;
    }
    size_t consumidas = static_cast<size_t>(cuenta) * d;
    size_t quedan = total - consumidas;
    std::memmove(x_.p, x_.p + consumidas, quedan * sizeof(float));
    guardadas_ = quedan;
    return cuenta;
}

Biquad Biquad::disenar(double fc, double fs, double q, bool alto) {
    double w = 2 * PI * fc / fs, c = std::cos(w), alfa = std::sin(w) / (2 * q), a0 = 1 + alfa;
    Biquad b;
    if (alto) { b.b0_ = (1 + c) / 2; b.b1_ = -(1 + c); b.b2_ = (1 + c) / 2; }
    else { b.b0_ = (1 - c) / 2; b.b1_ = 1 - c; b.b2_ = (1 - c) / 2; }
    b.a1_ = -2 * c; b.a2_ = 1 - alfa;
    b.b0_ /= a0; b.b1_ /= a0; b.b2_ /= a0; b.a1_ /= a0; b.a2_ /= a0;
    return b;
}

}  // namespace sintonia
