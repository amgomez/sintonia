// Detectores de modulación: lo que saca el mensaje de una señal compleja en banda base.
//   FM: discriminador polar, arg(x[n]·x*[n−1]) (es la derivada de la fase).
//   AM: envolvente |x| o detección síncrona Re{x·e^{−jθ}} con la fase de la portadora de un PLL.
#pragma once
#include <cmath>

#include "util.h"

namespace sintonia {

/// Discriminador polar: arg(x[n]·x*[n−1]), que es 2π·f_inst/fs. Salida normalizada a la desviación nominal
/// (1,0 = 75 kHz en la FM de radiodifusión; 2,5 o 5 kHz en la estrecha).
class Discriminador {
public:
    explicit Discriminador(double fs, double desviacion = 75'000)
        : fs_(fs), escala_(static_cast<float>(fs / (2 * PI * desviacion))) {}
    void procesar(const float* xr, const float* xi, int n, float* y);
    void reiniciar() { pr_ = 1; pi_ = 0; }

private:
    double fs_;
    float pr_ = 1, pi_ = 0;
    float escala_;
};

/// Envolvente: |x|. No necesita la fase de la portadora, pero con poca señal el ruido se le suma de forma no
/// lineal (el umbral del detector de envolvente, por debajo de unos 10 dB de C/N).
inline void envolvente(const float* __restrict xr, const float* __restrict xi, int n, float* __restrict y) {
#pragma omp simd
    for (int k = 0; k < n; k++) y[k] = std::sqrt(xr[k] * xr[k] + xi[k] * xi[k]);
}

/// Control automático de ganancia de la AM: A = media lenta de lo detectado (la portadora) y m = d/A − 1, que es
/// el índice de modulación instantáneo, sin continua y sin depender del nivel de la señal.
class NormalizadorAM {
public:
    explicit NormalizadorAM(double fs, double tau = 0.3) : alfa_(static_cast<float>(1 - std::exp(-1 / (tau * fs)))) {}
    void procesar(const float* d, int n, float* m) {
        for (int k = 0; k < n; k++) {
            if (a_ <= 0) a_ = d[k];   // tras reiniciar, sin el transitorio de subir desde cero
            a_ += alfa_ * (d[k] - a_);
            float v = a_ > 1e-9f ? d[k] / a_ - 1 : 0.f;
            m[k] = std::fmax(-2.f, std::fmin(2.f, v));
        }
    }
    void reiniciar(float a = 0) { a_ = a; }
    float portadora() const { return a_; }

private:
    float alfa_, a_ = 0;
};

/// Silenciador por nivel: abre por encima del umbral (dBFS) y cierra 2 dB por debajo; la ganancia va en rampa de
/// 10 ms para que no chasquee. Sin umbral (NaN), siempre abierto.
class Silenciador {
public:
    explicit Silenciador(double fs) : paso_(static_cast<float>(1 / (0.01 * fs))) {}
    double umbralDB = NAN;
    bool abierto = true;
    /// Arranca cerrado y en silencio (sin ráfaga de ruido al encender un canal nuevo en mezcla).
    void cerrar() { abierto = false; g_ = 0; }
    void actualizar(float nivelDB) {
        if (std::isnan(umbralDB)) abierto = true;
        else {
            const double hist = umbralDB > 0 ? std::min(2.0, 0.5 * umbralDB) : 2.0;
            if (abierto && nivelDB < umbralDB - hist) abierto = false;
            else if (!abierto && nivelDB > umbralDB) abierto = true;
        }
    }
    void aplicar(float* x, int n) {
        float objetivo = abierto ? 1.f : 0.f;
        for (int k = 0; k < n; k++) {
            g_ += std::fmax(-paso_, std::fmin(paso_, objetivo - g_));
            x[k] *= g_;
        }
    }

private:
    float paso_, g_ = 1;
};

}  // namespace sintonia
