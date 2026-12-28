// Diezmar de más, para romper a propósito (la pestaña «Cadena»): la tasa del canal por debajo de lo que pide la señal.
//
// Se queda con una muestra de cada k sin filtrar antes, como si el canal se muestreara a fs/k: lo que hay más allá de
// ±fs/2k se pliega sobre la banda (la señal se solapa consigo misma). Para que lo de después siga funcionando a fs, se
// vuelve a fs interpolando: ceros entre las muestras guardadas (con ganancia k) y un paso bajo a ±fs/2k, que quita las
// imágenes del relleno pero no deshace el plegado, que ya está hecho. El resultado es la señal muestreada a fs/k.
#pragma once
#include <memory>

#include "filtros.h"
#include "util.h"

namespace sintonia {

class Submuestreo {
public:
    Submuestreo(double fs, int k, size_t maxEntrada = 1 << 16);
    /// Devuelve cuántas muestras deja en y (y puede ser x).
    int procesar(const float* xr, const float* xi, int n, float* yr, float* yi);
    const double fs;
    const int k;
    int coeficientes() const { return interp_->p(); }

private:
    std::unique_ptr<DecimadorComplejo> interp_;
    BufC t_;
    long fase_ = 0;
};

}  // namespace sintonia
