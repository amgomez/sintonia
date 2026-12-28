// Diseño de filtros FIR y decimadores con arrastre entre bloques (Filtros.swift).
#pragma once
#include <vector>

#include "util.h"

namespace sintonia {

namespace diseno {
double besselI0(double x);
/// Fórmula de Kaiser: coeficientes y beta para una atenuación (dB) y una transición Δf/fs.
void kaiser(double atenuacion, double transicion, int& n, double& beta);
/// Sinc enventanado con Kaiser, ganancia 1 en continua; `corte` (−6 dB) normalizado a fs.
std::vector<float> sincKaiser(int n, double corte, double beta);
/// Paso bajo: borde de la banda de paso y de la eliminada, en Hz, con su fs.
std::vector<float> pasoBajo(double paso, double eliminada, double fs, double atenuacion = 60);
/// Raíz de coseno alzado con `sps` muestras por símbolo, caída `beta` y `simbolos` de envergadura.
std::vector<float> raizCosenoAlzado(double sps, double beta, int simbolos);
/// Respuesta en frecuencia (dB) de un FIR real simétrico de 0 a `hasta` Hz.
std::vector<float> respuesta(const std::vector<float>& h, double fs, double hasta, int puntos);
}  // namespace diseno

/// Un paso bajo de Kaiser que recuerda su diseño, para poder romperlo a propósito (la pestaña «Cadena»):
///   - sin antialias: un solo coeficiente, así que el decimador se queda con una muestra de cada d sin filtrar, y todo lo
///     que hay entre fs_sal/2 y fs/2 se pliega sobre la banda;
///   - acortado: el mismo sinc y la misma ventana (β) con 1/acortar de los coeficientes. La transición se ensancha en
///     proporción (Δf ≈ (A − 8)/(2,285·2π·N)·fs) y deja pasar más de lo que se pliega.
struct DisenoPasoBajo {
    double paso = 0, eliminada = 0, fs = 1, atenuacion = 60;
    std::vector<float> coeficientes(bool sinAntialias = false, int acortar = 1) const;
};

/// FIR decimador de entrada compleja y coeficientes reales: y[n] = Σ_p x[nD+p]·h[p].
class DecimadorComplejo {
public:
    const std::vector<float>& coeficientes() const { return h_; }
    DecimadorComplejo(int decimacion, std::vector<float> coeficientes, size_t maxEntrada = 1 << 18);
    /// Cambia los coeficientes en caliente conservando las últimas muestras.
    void cambiar(std::vector<float> coeficientes);
    void reiniciar() { guardadas_ = 0; }
    /// Prellena el arrastre con `ceros` muestras nulas (para alinear la fase de diezmado entre canales paralelos).
    void prellenar(size_t ceros) {
        re_.asegurar(ceros + 1); im_.asegurar(ceros + 1);
        re_.ceros(ceros); im_.ceros(ceros);
        guardadas_ = ceros;
    }
    /// Filtra y diezma `n` muestras; devuelve cuántas salidas ha escrito.
    int procesar(const float* xr, const float* xi, int n, float* yr, float* yi);
    int d() const { return d_; }
    int p() const { return p_; }

private:
    int d_, p_;
    std::vector<float> h_;
    BufF re_, im_;
    size_t guardadas_ = 0;
};

/// FIR decimador real, con arrastre entre bloques.
class DecimadorReal {
public:
    DecimadorReal(int decimacion, std::vector<float> coeficientes, size_t maxEntrada = 1 << 16);
    void reiniciar() { guardadas_ = 0; }
    void prellenar(size_t ceros) {
        x_.asegurar(ceros + 1);
        x_.ceros(ceros);
        guardadas_ = ceros;
    }
    int procesar(const float* entrada, int n, float* y);
    int d() const { return d_; }
    int p() const { return p_; }

private:
    int d_, p_;
    std::vector<float> h_;
    BufF x_;
    size_t guardadas_ = 0;
};

/// Biquad (sección IIR de segundo orden), con los diseños de Robert Bristow-Johnson («Audio EQ Cookbook») por la
/// transformación bilineal: H(z) = (b₀ + b₁z⁻¹ + b₂z⁻²) / (1 + a₁z⁻¹ + a₂z⁻²), en forma directa II traspuesta.
/// Donde un FIR necesitaría miles de coeficientes (un paso alto a 300 Hz con 48 kHz), basta con éste.
class Biquad {
public:
    static Biquad pasoBajo(double fc, double fs, double q = 0.7071) { return disenar(fc, fs, q, false); }
    static Biquad pasoAlto(double fc, double fs, double q = 0.7071) { return disenar(fc, fs, q, true); }
    void procesar(const float* x, int n, float* y) {
        for (int k = 0; k < n; k++) {
            double v = x[k];
            double s = b0_ * v + z1_;
            z1_ = b1_ * v - a1_ * s + z2_;
            z2_ = b2_ * v - a2_ * s;
            y[k] = static_cast<float>(s);
        }
    }
    void reiniciar() { z1_ = z2_ = 0; }

private:
    static Biquad disenar(double fc, double fs, double q, bool alto);
    double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0, z1_ = 0, z2_ = 0;
};

}  // namespace sintonia
