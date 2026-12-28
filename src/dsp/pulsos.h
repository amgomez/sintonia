// Energía de una señal entre instantes con decimales, para integrar pulsos y chips que no duran un número entero de
// muestras (a 2,4 Msps, un chip de 0,5 µs son 1,2 muestras).
//
// Sumas acumuladas: S[k] = Σ_{j<k} m[j]. Cada muestra m[k] se reparte por igual en el intervalo [k, k+1), así que
//   S(t) = S[⌊t⌋] + (t − ⌊t⌋)·m[⌊t⌋]   y   E(t0, t1) = S(t1) − S(t0).
// Integrar la energía |x|² sobre la duración de un chip es lo que hace un detector de energía con el filtro adaptado a
// un pulso rectangular: la decisión de un bit PPM compara la energía de sus dos mitades.
//
// El acumulado va en doble precisión y se rebasa al descartar, para que no pierda cifras con el tiempo.
#pragma once
#include <vector>

namespace sintonia {

class EnergiaAcumulada {
public:
    /// Añade `n` muestras de energía (|x|²) al final.
    void meter(const float* m, int n);
    /// Olvida las `k` primeras: los índices de las que quedan bajan en k.
    void descartar(long k);
    /// Energía entre los instantes t0 y t1 (en muestras, con decimales; se recortan a lo que hay).
    double energia(double t0, double t1) const { return acumulada(t1) - acumulada(t0); }
    double acumulada(double t) const;
    long n() const { return static_cast<long>(m_.size()); }
    float muestra(long k) const { return m_[static_cast<size_t>(k)]; }
    const float* datos() const { return m_.data(); }

private:
    std::vector<float> m_;
    std::vector<double> s_{0.0};   // n + 1 elementos
};

}  // namespace sintonia
