#include "nco.h"

#include <algorithm>

namespace sintonia {

MezcladorTabla::MezcladorTabla(double fs_, double res) : fs(fs_), resolucion(res), tabla_(1) {
    nt_ = static_cast<int>(std::lround(fs / resolucion));
    tabla_.asegurar(nt_);
    sintonizar(0);
}

void MezcladorTabla::sintonizar(double hz) {
    pedido_ = hz;
    paso_ = std::lround(hz / resolucion);
    for (int k = 0; k < nt_; k++) {
        // el producto en entero, módulo nt, para que la fase no pierda precisión con tablas largas
        long r = (paso_ * k) % nt_;
        double ang = -2 * PI * static_cast<double>(r) / nt_;
        tabla_.re[k] = static_cast<float>(std::cos(ang));
        tabla_.im[k] = static_cast<float>(std::sin(ang));
    }
    idx_ = 0;
}

void MezcladorTabla::procesar(const float* xr, const float* xi, int n, float* yr, float* yi) {
    int hecho = 0;
    while (hecho < n) {
        int tramo = std::min(n - hecho, nt_ - idx_);
        const float* __restrict ar = xr + hecho;
        const float* __restrict ai = xi + hecho;
        const float* __restrict br = tabla_.re.p + idx_;
        const float* __restrict bi = tabla_.im.p + idx_;
        float* __restrict cr = yr + hecho;
        float* __restrict ci = yi + hecho;
#pragma omp simd
        for (int k = 0; k < tramo; k++) {
            cr[k] = ar[k] * br[k] - ai[k] * bi[k];
            ci[k] = ar[k] * bi[k] + ai[k] * br[k];
        }
        hecho += tramo;
        idx_ += tramo;
        if (idx_ == nt_) idx_ = 0;
    }
}

}  // namespace sintonia
