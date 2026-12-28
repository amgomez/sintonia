// Discriminador, PLL del piloto y decodificador estéreo (FM.swift).
#pragma once
#include <memory>

#include "detectores.h"
#include "filtros.h"
#include "util.h"

namespace sintonia {

/// PLL de segundo orden para el piloto de 19 kHz.
/// Detector: z = LPF{x·e^{−jθ}} = (A/2)·e^{j(ψ−θ−π/2)} para x = A·sin ψ; el lazo lleva arg z a 0,
/// así que θ = ψ − π/2. La subportadora estéreo es sin 2ψ = −sin 2θ y el tercer armónico del piloto
/// (referencia del RDS) es sin 3ψ = −cos 3θ.
class PLLPiloto {
public:
    explicit PLLPiloto(double fs, double anchoBanda = 10);
    /// Ancho de banda de ruido del lazo (Hz), con ζ = 0,707.
    void fijarAnchoBanda(double bn);
    void reiniciar();
    /// Procesa el MPX. Si se pasan, rellena sin 2θ (estéreo) y cos 3θ, sin 3θ (RDS).
    void procesar(const float* x, int n, float* sin2, float* cos3, float* sin3);
    double frecuenciaMedia() const { return frecAcum_.llenos > 0 ? frecAcum_.media() : 19'000; }
    double jitter() const { return errAcum_.desviacion(); }

    double fs;
    double anchoBanda = 0;
    float amplitud = 0;      // del piloto, en unidades de MPX (1 = 75 kHz)
    float coherencia = 0;    // media de cos(error de fase)
    bool enganchado = false;
    long muestrasEnganchado = 0;
    Historia fasorR{400}, fasorI{400};
    Historia errorFase{2000};   // grados, a ~1 kHz

private:
    double fase_ = 0, f0_, df_ = 0, kp_ = 0, ki_ = 0;
    float l1r_ = 0, l1i_ = 0, l2r_ = 0, l2i_ = 0;
    float alfa_, alfaCoh_;
    float invAmp_ = 10;
    int diagCada_, diagCuenta_ = 0;
    Ventana errAcum_{4000};
    Ventana frecAcum_{2000};
};

/// Decodificador estéreo: M = LPF{MPX}, S = LPF{−2·MPX·sin 2θ}; L = M + S, R = M − S. Desénfasis de 50 µs.
class DecodificadorEstereo {
public:
    explicit DecodificadorEstereo(double fsEntrada, size_t maxEntrada = 1 << 15);
    void reiniciar();
    int procesar(const float* mpx, const float* sin2, int n, bool estereo, float* l, float* r);
    float separacionActiva() const { return mezcla_; }

    double fsEntrada, fsAudio;
    bool desenfasis = true;
    bool forzarMono = false;

private:
    std::unique_ptr<DecimadorReal> mono_, lateral_;
    BufF lat_, m_, s_;
    float yl_ = 0, yr_ = 0;
    float alfaDeenf_;
    float mezcla_ = 0;      // 0 mono … 1 estéreo, con fundido
    float pasoMezcla_;
};

}  // namespace sintonia
