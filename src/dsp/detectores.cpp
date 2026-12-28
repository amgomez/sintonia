#include "detectores.h"

namespace sintonia {

void Discriminador::procesar(const float* __restrict xr, const float* __restrict xi, int n, float* __restrict y) {
    if (n <= 0) return;
    const float e = escala_;
    // primera muestra con la última del bloque anterior
    {
        float cr = pr_ * xr[0] + pi_ * xi[0];
        float ci = pr_ * xi[0] - pi_ * xr[0];
        y[0] = atan2r(ci, cr) * e;
    }
    for (int k = 1; k < n; k++) {
        float ar = xr[k - 1], ai = xi[k - 1];
        float cr = ar * xr[k] + ai * xi[k];
        float ci = ar * xi[k] - ai * xr[k];
        y[k] = atan2r(ci, cr) * e;
    }
    pr_ = xr[n - 1];
    pi_ = xi[n - 1];
}

}  // namespace sintonia
