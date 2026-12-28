// Periodograma promediado (Welch sin solape) con ventana de Blackman-Harris de 4 términos (Espectro.swift).
// Escala en dBFS: un tono complejo de amplitud 1 en el centro de un bin da 0 dB.
#pragma once
#include <fftw3.h>

#include <vector>

#include "util.h"

namespace sintonia {

class Espectrometro {
public:
    explicit Espectrometro(int n, bool real = false);
    ~Espectrometro();
    Espectrometro(const Espectrometro&) = delete;
    Espectrometro& operator=(const Espectrometro&) = delete;

    /// Acumula una trama de `n` muestras complejas (o reales si `xi` es nulo).
    void acumular(const float* xr, const float* xi);
    /// n (complejo, de −fs/2 a fs/2) o n/2 (real, de 0 a fs/2).
    int bins() const { return real_ ? n_ / 2 : n_; }
    /// Vuelca la media en dBFS (por frecuencia creciente) y reinicia el acumulador.
    void volcar(float* salida);
    int n() const { return n_; }
    int tramas() const { return tramas_; }
    double enbw() const { return enbw_; }

private:
    int n_;
    bool real_;
    std::vector<float> ventana_, acum_;
    fftwf_complex* in_;
    fftwf_complex* out_;
    fftwf_plan plan_;
    int tramas_ = 0;
    float referencia_;
    double enbw_;
};

/// Espectro de un flujo continuo: junta las muestras en tramas de n y las va acumulando en el Espectrometro;
/// volcar() deja la media en dBFS, suavizada entre volcados (alfa).
class EspectroDeslizante {
public:
    EspectroDeslizante(int n, bool real, float alfa = 0.3f)
        : esp_(n, real), cr_(n), ci_(n), alfa_(alfa), media(esp_.bins(), -140.f), ultimo_(esp_.bins()) {}
    void meter(const float* xr, const float* xi, int n) {
        const int N = esp_.n();
        for (int k = 0; k < n; k++) {
            cr_[en_] = xr[k];
            ci_[en_] = xi ? xi[k] : 0.f;
            if (++en_ == N) { esp_.acumular(cr_.p, xi ? ci_.p : nullptr); en_ = 0; }
        }
    }
    /// Devuelve false si no ha llegado ninguna trama desde el último volcado.
    bool volcar() {
        if (esp_.tramas() == 0) return false;
        esp_.volcar(ultimo_.data());
        for (size_t k = 0; k < media.size(); k++) media[k] += alfa_ * (ultimo_[k] - media[k]);
        return true;
    }
    int bins() const { return esp_.bins(); }

private:
    Espectrometro esp_;
    BufF cr_, ci_;
    int en_ = 0;
    float alfa_;

public:
    std::vector<float> media;   // dBFS por frecuencia creciente

private:
    std::vector<float> ultimo_;
};

}  // namespace sintonia
