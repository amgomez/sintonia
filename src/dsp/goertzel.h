// Banco de Goertzel: la potencia de unas pocas frecuencias concretas, sin calcular la DFT entera.
//   s[n] = x[n] + 2cos(ω)·s[n−1] − s[n−2];   |X(ω)|² = s₁² + s₂² − 2cos(ω)·s₁·s₂   al cabo de N muestras.
// Cuesta una multiplicación por muestra y por frecuencia: con 50 subtonos CTCSS a 1,2 kHz, 60 000 por segundo.
// La resolución es fs/N: los subtonos más juntos (67,0 y 69,3 Hz…) piden N ≥ fs/1 Hz, un segundo de señal.
#pragma once
#include <cmath>
#include <vector>

#include "util.h"

namespace sintonia {

class BancoGoertzel {
public:
    BancoGoertzel(std::vector<double> frecuencias, double fs, int n);
    void meter(const float* x, int m);
    /// true cuando acaba un bloque de N muestras: potencias() trae |X|²/N² de cada frecuencia (la de un tono de
    /// amplitud a es a²/4) y potenciaTotal() la media de x² del bloque.
    bool listo() const { return listo_; }
    const std::vector<float>& potencias() const { return pot_; }
    float potenciaTotal() const { return total_; }
    void reiniciar();

    const std::vector<double> frecuencias;
    const double fs;
    const int n;

private:
    std::vector<double> coef_, s1_, s2_;
    std::vector<float> pot_;
    double acum_ = 0;
    float total_ = 0;
    int cuenta_ = 0;
    bool listo_ = false;
};

}  // namespace sintonia
