// Histogramas 2D con persistencia para constelaciones, ojos y goniómetros (Visual.swift).
// Aquí no se colorean: se entregan como intensidades de 0 a 255 y el navegador aplica la paleta.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace sintonia {

class Densidad {
public:
    Densidad(int ancho, int alto, float x0, float x1, float y0, float y1)
        : ancho(ancho), alto(alto), x0_(x0), y1_(y1), sx_(ancho / (x1 - x0)), sy_(alto / (y1 - y0)),
          a_(static_cast<size_t>(ancho) * alto, 0.f) {}

    void meter(float x, float y, float peso = 1) {
        float fx = (x - x0_) * sx_, fy = (y1_ - y) * sy_;
        if (!(fx >= 0 && fy >= 0)) return;   // también NaN
        int i = static_cast<int>(fx), j = static_cast<int>(fy);
        if (i >= ancho || j >= alto) return;
        a_[static_cast<size_t>(j) * ancho + i] += peso;
    }
    /// Traza una polilínea (para el ojo): una muestra por columna, interpolando entre puntos.
    void trazar(const float* ys, int n) {
        if (n < 2) return;
        for (int i = 0; i < ancho; i++) {
            float t = static_cast<float>(i) / (ancho - 1) * (n - 1);
            int k = std::min(static_cast<int>(t), n - 2);
            float f = t - k;
            float y = ys[k] + f * (ys[k + 1] - ys[k]);
            float fy = (y1_ - y) * sy_;
            if (!(fy >= 0)) continue;
            int j = static_cast<int>(fy);
            if (j < alto) a_[static_cast<size_t>(j) * ancho + i] += 1;
        }
    }
    void decaer(float f) { for (float& v : a_) v *= f; }
    void vaciar() { std::fill(a_.begin(), a_.end(), 0.f); }
    /// Intensidades con escala logarítmica relativa al máximo: 0 vacío, 1..255 con señal.
    void imagen(std::vector<uint8_t>& px, float compresion = 40) const;

    const int ancho, alto;

private:
    float x0_, y1_, sx_, sy_;
    std::vector<float> a_;
};

}  // namespace sintonia
