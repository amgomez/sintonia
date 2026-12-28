// Cadena completa de la emisora sintonizada y monitor ligero de cada emisora de la banda (Cadenas.swift).
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "cma.h"
#include "espectro.h"
#include "fm.h"
#include "rds.h"
#include "rdsdatos.h"
#include "util.h"
#include "visual.h"

namespace sintonia {

/// Cadena de la emisora (a ~240 kHz): ruido opcional → CMA → discriminador → PLL del piloto → estéreo y RDS.
class CadenaEmisora : public ObservadorRDS {
public:
    explicit CadenaEmisora(double fs);
    void reiniciar();
    void procesar(float* re, float* im, int n);
    /// Aplica la persistencia de las densidades (se llama una vez por instantánea, a 30 Hz).
    void decaer();

    // ObservadorRDS
    void simbolo(float preR, float preI, float postR, float postI) override {
        constPre.meter(preR, preI);
        constPost.meter(postR, postI);
    }
    void trazaOjo(const float* traza, int n) override { ojo.trazar(traza, n); }

    const double fs;
    EcualizadorCMA cma;
    Discriminador disc;
    PLLPiloto pll;
    DecodificadorEstereo estereo;
    DemoduladorRDS rds;
    DecodificadorRDS datos{true};
    double frecuencia = 0;
    bool hayRuido = false;
    double snrRuido = 0;

    // Para dibujar
    Densidad iqAntes{150, 150, -1.9f, 1.9f, -1.9f, 1.9f};
    Densidad iqDespues{150, 150, -1.9f, 1.9f, -1.9f, 1.9f};
    Densidad constPre{140, 140, -2.2f, 2.2f, -2.2f, 2.2f};
    Densidad constPost{140, 140, -2.2f, 2.2f, -2.2f, 2.2f};
    Densidad ojo{200, 140, 0.f, 1.f, -2.4f, 2.4f};
    Densidad gonio{130, 130, -1.f, 1.f, -1.f, 1.f};
    Historia costeHistA{300}, costeHistD{300};
    float nivelCanal = -100;
    float nivelL = -100, nivelR = -100;
    float desvPico = 0;
    Suavizado desvioPortadora{0, 0.02};
    std::vector<float> mpxSuave;                 // 1024 bins, dB
    std::vector<std::vector<float>> filasMPX;    // filas nuevas de la cascada del MPX (las recoge la instantánea)

    std::function<void(const float*, const float*, int)> alAudio;
    std::function<void(const std::string&)> bitacora;

private:
    void gauss(float& a, float& b);
    static constexpr int maxN = 1 << 15;
    BufC xn_{maxN}, y_{maxN};
    BufF mpx_{maxN}, sin2_{maxN}, cos3_{maxN}, sin3_{maxN};
    BufF aL_{maxN / 5 + 16}, aR_{maxN / 5 + 16};
    uint64_t rng_ = 0x9E3779B97F4A7C15ULL;
    Espectrometro espMPX_{2048, true};
    BufF colaMPX_{maxN + 4096};
    int enCola_ = 0;
    std::vector<float> mpxDB_;
    float escalaGonio_ = 4;
};

/// Monitor ligero de una emisora de la banda (salida del banco polifásico): discriminador, PLL y RDS.
class MonitorEmisora {
public:
    MonitorEmisora(double frecuencia, int canal, double fs, size_t maxEntrada);
    void procesar(float* re, float* im, int n);

    const double frecuencia;
    const int canal;
    Discriminador disc;
    PLLPiloto pll;
    DemoduladorRDS rds;
    DecodificadorRDS datos;
    float nivelDB = -100;
    Suavizado desvio{0, 0.05};   // desvío de la portadora (Hz), media lenta del MPX
    double ultimaVez = 0;

private:
    BufF mpx_, cos3_, sin3_;
};

}  // namespace sintonia
