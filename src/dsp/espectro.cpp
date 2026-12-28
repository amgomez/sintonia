#include "espectro.h"

namespace sintonia {

Espectrometro::Espectrometro(int n, bool real) : n_(n), real_(real), ventana_(n), acum_(n, 0.f) {
    const double a0 = 0.35875, a1 = 0.48829, a2 = 0.14128, a3 = 0.01168;
    double s = 0, s2 = 0;
    for (int k = 0; k < n; k++) {
        double x = 2 * PI * k / n;
        double w = a0 - a1 * std::cos(x) + a2 * std::cos(2 * x) - a3 * std::cos(3 * x);
        ventana_[k] = static_cast<float>(w);
        s += w;
        s2 += w * w;
    }
    // una señal real de amplitud A da A/2 en cada lado: se compensa con 6 dB
    referencia_ = static_cast<float>(s * s) / (real ? 4.f : 1.f);
    enbw_ = n * s2 / (s * s);
    std::lock_guard<std::mutex> g(cerrojoFFTW());
    in_ = fftwf_alloc_complex(n);
    out_ = fftwf_alloc_complex(n);
    plan_ = fftwf_plan_dft_1d(n, in_, out_, FFTW_FORWARD, FFTW_MEASURE);
}

Espectrometro::~Espectrometro() {
    std::lock_guard<std::mutex> g(cerrojoFFTW());
    fftwf_destroy_plan(plan_);
    fftwf_free(in_);
    fftwf_free(out_);
}

void Espectrometro::acumular(const float* xr, const float* xi) {
    const float* w = ventana_.data();
    if (xi) {
        for (int k = 0; k < n_; k++) { in_[k][0] = xr[k] * w[k]; in_[k][1] = xi[k] * w[k]; }
    } else {
        for (int k = 0; k < n_; k++) { in_[k][0] = xr[k] * w[k]; in_[k][1] = 0.f; }
    }
    fftwf_execute(plan_);
    float* a = acum_.data();
    for (int k = 0; k < n_; k++) a[k] += out_[k][0] * out_[k][0] + out_[k][1] * out_[k][1];
    tramas_++;
}

void Espectrometro::volcar(float* salida) {
    if (tramas_ == 0) return;
    float escala = 1.f / (static_cast<float>(tramas_) * referencia_);
    auto db = [&](float v) { return 10.f * std::log10(v * escala + 1e-20f); };
    if (real_) {
        for (int k = 0; k < n_ / 2; k++) salida[k] = db(acum_[k]);
    } else {
        // fftshift: [n/2..n) primero, luego [0..n/2)
        for (int k = 0; k < n_ / 2; k++) salida[k] = db(acum_[n_ / 2 + k]);
        for (int k = 0; k < n_ / 2; k++) salida[n_ / 2 + k] = db(acum_[k]);
    }
    std::fill(acum_.begin(), acum_.end(), 0.f);
    tramas_ = 0;
}

}  // namespace sintonia
