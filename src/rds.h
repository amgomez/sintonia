// Demodulador del RDS: subportadora de 57 kHz, BPSK de chips bifase a 2375 baudios (RDS.swift).
//  MPX ─×e^{−jΦ}─▶ FIR+↓D ─▶ filtro adaptado (RRC β=1) ─▶ CAG ─▶ Gardner (Farrow cúbico)
//      ─▶ Costas BPSK ─▶ bifase (pares de chips) ─▶ diferencial ─▶ bits
// Φ = 3θ del PLL del piloto si está enganchado (referencia coherente) o un NCO libre a 57 kHz si no.
#pragma once
#include <cmath>
#include <memory>
#include <vector>

#include "filtros.h"
#include "util.h"

namespace sintonia {

class DecodificadorRDS;

/// Lo que hay que dibujar del demodulador (sólo en la emisora sintonizada).
struct ObservadorRDS {
    virtual ~ObservadorRDS() = default;
    virtual void simbolo(float preR, float preI, float postR, float postI) = 0;
    virtual void trazaOjo(const float* traza, int n) = 0;
};

class DemoduladorRDS {
public:
    static constexpr double tasaChip = 2375.0;
    explicit DemoduladorRDS(double fsEntrada, size_t maxEntrada = 1 << 15);
    void reiniciar();
    /// Procesa un bloque de MPX. cos3/sin3 vienen del PLL del piloto; pilotoEnganchado decide si se usan.
    void procesar(const float* mpx, int n, const float* cos3, const float* sin3, bool pilotoEnganchado);
    /// Tasa de chips medida (Hz) con el periodo medio del lazo de Gardner.
    double tasaMedida() const { return periodoAcum_.llenos > 100 ? fs / periodoAcum_.media() : tasaChip; }

    double fsEntrada, fs, spsNominal;
    int d;
    // Conmutadores de laboratorio
    bool usarFiltroAdaptado = true, usarSincronismo = true, usarCostas = true, usarPiloto = true;
    double kpT = 0.012, kiT = 0.00006, kpC = 0.05, kiC = 0.0012;
    // Medidas y trazas
    Historia errorTiempo{1200}, periodoHist{1200}, fasesCostas{1200};
    double faseCostas = 0;
    float bloqueoCostas = 0;
    float confianzaBifase = 0;
    int paridad = 0;
    float mer = 0;
    double relacionFasePiloto = NAN;   // fase RDS − 3×piloto (grados, módulo 180)
    bool mezclandoConPiloto = false;

    ObservadorRDS* observador = nullptr;
    DecodificadorRDS* datos = nullptr;

private:
    void chip();
    void muestra(int j, float& r, float& i) const { int p = j & (hcap - 1); r = hr_[p]; i = hi_[p]; }
    void interpolar(double t, float& r, float& i) const;

    BufF bbr_, bbi_, dr_, di_, fr_, fi_;
    std::unique_ptr<DecimadorComplejo> decim_, filtroAdaptado_;
    double faseNCO_ = 0, f57_;
    static constexpr int hcap = 64;
    float hr_[hcap] = {}, hi_[hcap] = {};
    long ultimo_ = -1;
    float cag_ = 1, potencia_ = 1e-6f;
    double tSig_ = 8, periodo_, integ_ = 0;
    float yPrevR_ = 0, yPrevI_ = 0;
    Ventana periodoAcum_{2375 * 8};
    double frecCostas_ = 0;
    float chipPrev_ = 0;
    long cuentaChips_ = 0;
    float metricas_[2] = {0, 0};
    uint8_t bitPrev_ = 0;
    float ampMedia_ = 1, errorCuad_ = 0;
    double relC_ = 0, relS_ = 0;
    float trazaOjo_[33] = {};
};

}  // namespace sintonia
