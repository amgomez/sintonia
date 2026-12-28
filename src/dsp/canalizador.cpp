#include "canalizador.h"

#include <cmath>

namespace sintonia {

CanalizadorFino::CanalizadorFino(double fs_, double paso, double fsObjetivo, size_t maxBloque)
    : fs(fs_), mezclador_(fs_, 100), mezcla_(maxBloque), medio_(1) {
    d1 = std::max(2, static_cast<int>(std::lround(fs / (d2 * fsObjetivo))));
    fs1 = fs / d1;
    fs2 = fs1 / d2;
    dis_[1] = {paso, fs1 - paso, fs, 70};
    dis_[2] = {paso, fs2 - paso, fs1, 70};
    auto h1 = dis_[1].coeficientes();
    auto h2 = dis_[2].coeficientes();
    coeficientes1 = static_cast<int>(h1.size());
    coeficientes2 = static_cast<int>(h2.size());
    medio_.asegurar(maxBloque / d1 + 16);
    etapa1_ = std::make_unique<DecimadorComplejo>(d1, std::move(h1), maxBloque);
    etapa2_ = std::make_unique<DecimadorComplejo>(d2, std::move(h2), maxBloque / d1 + 16);
}

void CanalizadorFino::romper(int etapa, bool sinAntialias, int acortar) {
    if (etapa != 1 && etapa != 2) return;
    if (sinAA_[etapa] == sinAntialias && acortar_[etapa] == acortar) return;
    sinAA_[etapa] = sinAntialias;
    acortar_[etapa] = acortar;
    (etapa == 1 ? etapa1_ : etapa2_)->cambiar(dis_[etapa].coeficientes(sinAntialias, acortar));
}

int CanalizadorFino::procesar(const float* xr, const float* xi, int n, float* yr, float* yi) {
    mezcla_.asegurar(n);
    mezclador_.procesar(xr, xi, n, mezcla_.re.p, mezcla_.im.p);
    medio_.asegurar(n / d1 + 16);
    int m = etapa1_->procesar(mezcla_.re.p, mezcla_.im.p, n, medio_.re.p, medio_.im.p);
    return etapa2_->procesar(medio_.re.p, medio_.im.p, m, yr, yi);
}

}  // namespace sintonia
