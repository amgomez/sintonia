#include "submuestreo.h"

#include <cmath>

namespace sintonia {

Submuestreo::Submuestreo(double fs_, int k_, size_t maxEntrada) : fs(fs_), k(std::max(1, k_)), t_(maxEntrada) {
    const double nyq = fs / (2.0 * k);
    auto h = diseno::pasoBajo(0.8 * nyq, 1.2 * nyq, fs, 60);
    for (float& v : h) v *= static_cast<float>(k);   // el relleno de ceros divide la potencia de la señal entre k
    interp_ = std::make_unique<DecimadorComplejo>(1, std::move(h), maxEntrada);
}

int Submuestreo::procesar(const float* xr, const float* xi, int n, float* yr, float* yi) {
    t_.asegurar(n);
    for (int j = 0; j < n; j++) {
        const bool guardar = (fase_ + j) % k == 0;
        t_.re[j] = guardar ? xr[j] : 0.f;
        t_.im[j] = guardar ? xi[j] : 0.f;
    }
    fase_ = (fase_ + n) % k;
    return interp_->procesar(t_.re.p, t_.im.p, n, yr, yi);
}

}  // namespace sintonia
