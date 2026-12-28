#include "pulsos.h"

#include <cmath>

namespace sintonia {

void EnergiaAcumulada::meter(const float* m, int n) {
    m_.insert(m_.end(), m, m + n);
    s_.reserve(s_.size() + static_cast<size_t>(n));
    double s = s_.back();
    for (int k = 0; k < n; k++) {
        s += m[k];
        s_.push_back(s);
    }
}

void EnergiaAcumulada::descartar(long k) {
    if (k <= 0) return;
    if (k >= n()) {
        m_.clear();
        s_.assign(1, 0.0);
        return;
    }
    const double base = s_[static_cast<size_t>(k)];
    m_.erase(m_.begin(), m_.begin() + k);
    s_.erase(s_.begin(), s_.begin() + k);
    for (double& v : s_) v -= base;
}

double EnergiaAcumulada::acumulada(double t) const {
    const long n = this->n();
    if (t <= 0) return 0;
    if (t >= static_cast<double>(n)) return s_.back();
    long k = static_cast<long>(std::floor(t));
    return s_[static_cast<size_t>(k)] + (t - static_cast<double>(k)) * m_[static_cast<size_t>(k)];
}

}  // namespace sintonia
