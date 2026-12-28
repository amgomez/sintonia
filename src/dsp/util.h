// Utilidades de los bucles calientes: buffers alineados, seno por tabla, arcotangente rápida,
// suavizados y ventanas. Traducción de Util.swift de la app de Mac.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace sintonia {

constexpr double PI = 3.14159265358979323846;

/// Buffer de float alineado a 64 bytes, que crece conservando el contenido.
struct BufF {
    float* p = nullptr;
    size_t capacidad = 0;
    explicit BufF(size_t n = 1) { asegurar(n < 1 ? 1 : n); }
    ~BufF() { std::free(p); }
    BufF(const BufF&) = delete;
    BufF& operator=(const BufF&) = delete;
    void asegurar(size_t n) {
        if (n <= capacidad) return;
        size_t bytes = ((n * sizeof(float) + 63) / 64) * 64;
        auto* q = static_cast<float*>(std::aligned_alloc(64, bytes));
        std::memset(q, 0, bytes);
        if (p) { std::memcpy(q, p, capacidad * sizeof(float)); std::free(p); }
        p = q;
        capacidad = bytes / sizeof(float);
    }
    void intercambiar(BufF& o) { std::swap(p, o.p); std::swap(capacidad, o.capacidad); }
    void ceros(size_t n) { std::memset(p, 0, n * sizeof(float)); }
    float& operator[](size_t i) { return p[i]; }
    float operator[](size_t i) const { return p[i]; }
};

/// Par de buffers (parte real e imaginaria) en formato partido.
struct BufC {
    BufF re, im;
    explicit BufC(size_t n = 1) : re(n), im(n) {}
    void asegurar(size_t n) { re.asegurar(n); im.asegurar(n); }
};

/// Seno por tabla con interpolación lineal; la fase va en ciclos (0..1). Error ~5e-6.
extern float SENO[4097];
inline void senoCoseno(double fase, float& s, float& c) {
    double x = fase * 4096.0;
    double fl = std::floor(x);
    int i = static_cast<int>(fl) & 4095;
    float f = static_cast<float>(x - fl);
    s = SENO[i] + f * (SENO[i + 1] - SENO[i]);
    int j = (i + 1024) & 4095;
    c = SENO[j] + f * (SENO[j + 1] - SENO[j]);
}

/// atan2 con el polinomio de Abramowitz y Stegun 4.4.49 (error < 4e-8 rad, por debajo del redondeo de float).
/// Sin ramas: el compilador lo vectoriza dentro del discriminador.
inline float atan2r(float y, float x) {
    float ax = std::fabs(x), ay = std::fabs(y);
    float mx = std::max(ax, ay), mn = std::min(ax, ay);
    float a = mn / (mx + 1e-37f);
    float s = a * a;
    float r = (((((((-0.0040540580f * s + 0.0218612288f) * s - 0.0559098861f) * s + 0.0964200441f) * s
                  - 0.1390853351f) * s + 0.1994653599f) * s - 0.3332985605f) * s + 0.9999993329f) * a;
    r = ay > ax ? 1.5707963268f - r : r;
    r = x < 0 ? 3.1415926536f - r : r;
    r = y < 0 ? -r : r;
    return r;
}

inline double envolverCiclos(double x) { return x - std::floor(x); }

/// Media móvil exponencial sencilla.
struct Suavizado {
    double valor;
    double alfa;
    Suavizado(double inicial, double a) : valor(inicial), alfa(a) {}
    double meter(double x) { valor += alfa * (x - valor); return valor; }
};

/// Estadística en ventana deslizante (media y desviación) de un escalar.
struct Ventana {
    std::vector<double> datos;
    size_t pos = 0, llenos = 0;
    explicit Ventana(size_t n) : datos(n, 0.0) {}
    void meter(double x) {
        datos[pos] = x;
        pos = (pos + 1) % datos.size();
        llenos = std::min(llenos + 1, datos.size());
    }
    double media() const {
        if (!llenos) return 0;
        double s = 0;
        for (size_t k = 0; k < llenos; k++) s += datos[k];
        return s / static_cast<double>(llenos);
    }
    double desviacion() const {
        if (llenos < 2) return 0;
        double m = media(), s = 0;
        for (size_t k = 0; k < llenos; k++) s += (datos[k] - m) * (datos[k] - m);
        return std::sqrt(s / static_cast<double>(llenos - 1));
    }
    void vaciar() { pos = 0; llenos = 0; }
};

/// Historia circular de float para trazas (se lee de la más antigua a la más nueva).
struct Historia {
    std::vector<float> datos;
    size_t pos = 0, llenos = 0;
    explicit Historia(size_t n) : datos(n, 0.f) {}
    void meter(float x) {
        datos[pos] = x;
        if (++pos == datos.size()) pos = 0;
        if (llenos < datos.size()) llenos++;
    }
    /// Copia ordenada en `dst` (capacidad ≥ tamaño); devuelve cuántos.
    size_t copiar(float* dst) const {
        if (llenos < datos.size()) { std::copy(datos.begin(), datos.begin() + llenos, dst); return llenos; }
        std::copy(datos.begin() + pos, datos.end(), dst);
        std::copy(datos.begin(), datos.begin() + pos, dst + (datos.size() - pos));
        return llenos;
    }
    std::vector<float> ordenada() const {
        std::vector<float> v(llenos);
        copiar(v.data());
        return v;
    }
    void vaciar() { pos = 0; llenos = 0; }
};

/// Cerrojo global de FFTW: crear y destruir planes no es seguro entre hilos.
std::mutex& cerrojoFFTW();

/// Número con decimales fijos (NaN e infinitos como «nan»).
std::string num(double v, int dec, bool signo = false, int ancho = 0);

}  // namespace sintonia
