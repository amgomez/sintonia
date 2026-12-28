// Osciladores y mezcladores: llevar una frecuencia a cero multiplicando por e^{−j2πf·n/fs}.
//   NCO: fase acumulada en ciclos y seno por tabla; frecuencia continua, una evaluación por muestra.
//   MezcladorTabla: el fasor precalculado para un periodo entero; la frecuencia va en múltiplos de una resolución,
//   pero sale a una multiplicación compleja por muestra, que es lo que se puede pagar a la tasa del HackRF.
#pragma once
#include <cmath>

#include "util.h"

namespace sintonia {

struct NCO {
    double fase = 0;          // ciclos, en [0, 1)
    double frecuencia = 0;    // ciclos por muestra
    void fijar(double hz, double fs) { frecuencia = hz / fs; }
    /// sin y cos de la fase actual, y avanza una muestra.
    void siguiente(float& s, float& c) {
        senoCoseno(fase, s, c);
        fase = envolverCiclos(fase + frecuencia);
    }
};

/// y[n] = x[n]·e^{−j2π·Δf·n/fs}, con Δf múltiplo de `resolucion` y la tabla de fs/resolucion muestras: en ese
/// periodo caben exactamente Δf/resolucion ciclos, así que la tabla se recorre en bucle sin saltos de fase.
class MezcladorTabla {
public:
    MezcladorTabla(double fs, double resolucion);
    /// Desplazamiento pedido en Hz; se redondea a la resolución (residuoHz() dice cuánto se queda fuera).
    void sintonizar(double hz);
    double desplazamientoHz() const { return paso_ * resolucion; }
    double residuoHz() const { return pedido_ - desplazamientoHz(); }
    void procesar(const float* xr, const float* xi, int n, float* yr, float* yi);

    const double fs, resolucion;

private:
    int nt_;
    BufC tabla_;
    long paso_ = 0;
    double pedido_ = 0;
    int idx_ = 0;
};

}  // namespace sintonia
