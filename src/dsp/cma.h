// Ecualizador ciego de módulo constante (CMA 2-2, Godard / Treichler-Agee 1983), espaciado T (CMA.swift).
//   y = Σ w_j·x_{n−j},   w ← w − μ·(|y|² − 1)·y·x*
#pragma once
#include <vector>

#include "util.h"

namespace sintonia {

class EcualizadorCMA {
public:
    EcualizadorCMA(int coeficientes, double fs);
    void reiniciar();
    /// Normaliza la entrada (CAG) y ecualiza. Escribe la entrada normalizada en xn y la salida en y.
    void procesar(const float* xr, const float* xi, int cuenta, float* xnr, float* xni, float* yr, float* yi);
    /// |w| en dB por coeficiente (retardo j/fs).
    std::vector<float> coeficientesDB() const;
    /// Respuesta del canal estimada: |1/W(f)| en dB, de −fs/2 a fs/2.
    std::vector<float> canalEstimadoDB(int puntos) const;

    const int n;
    const double fs;
    const int centro;
    float mu = 2e-3f;
    bool activo = true;
    float costeEntrada = 0;   // E[(|x|²−1)²] suavizado
    float costeSalida = 0;    // E[(|y|²−1)²] suavizado
    long reinicios = 0;

private:
    std::vector<float> wr_, wi_, lr_, li_;
    int pos_ = 0;
    float potencia_ = 1;
    float alfaCoste_;
};

}  // namespace sintonia
