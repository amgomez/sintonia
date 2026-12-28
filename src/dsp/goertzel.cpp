#include "goertzel.h"

namespace sintonia {

BancoGoertzel::BancoGoertzel(std::vector<double> f, double fs_, int n_)
    : frecuencias(std::move(f)), fs(fs_), n(n_), coef_(frecuencias.size()), s1_(frecuencias.size()),
      s2_(frecuencias.size()), pot_(frecuencias.size(), 0.f) {
    for (size_t k = 0; k < frecuencias.size(); k++) coef_[k] = 2 * std::cos(2 * PI * frecuencias[k] / fs);
}

void BancoGoertzel::reiniciar() {
    std::fill(s1_.begin(), s1_.end(), 0.0);
    std::fill(s2_.begin(), s2_.end(), 0.0);
    acum_ = 0;
    cuenta_ = 0;
    listo_ = false;
}

void BancoGoertzel::meter(const float* x, int m) {
    listo_ = false;
    const size_t nf = coef_.size();
    for (int i = 0; i < m; i++) {
        double v = x[i];
        acum_ += v * v;
        for (size_t k = 0; k < nf; k++) {
            double s = v + coef_[k] * s1_[k] - s2_[k];
            s2_[k] = s1_[k];
            s1_[k] = s;
        }
        if (++cuenta_ == n) {
            double nn = static_cast<double>(n) * n;
            for (size_t k = 0; k < nf; k++) {
                double p = s1_[k] * s1_[k] + s2_[k] * s2_[k] - coef_[k] * s1_[k] * s2_[k];
                pot_[k] = static_cast<float>(p / nn);
                s1_[k] = s2_[k] = 0;
            }
            total_ = static_cast<float>(acum_ / n);
            acum_ = 0;
            cuenta_ = 0;
            listo_ = true;
        }
    }
}

}  // namespace sintonia
