// Canalizador de banda estrecha: de la tasa del HackRF a ~48 kHz alrededor de una frecuencia.
//   mezcla (MezcladorTabla, 100 Hz de resolución) → FIR y ↓d₁ hasta ~240 kHz → FIR y ↓5 hasta ~48 kHz.
// Deja pasar ±`paso` Hz sin tocar: el filtro del canal, el que fija la selectividad, va después, a la tasa baja y
// centrado donde esté de verdad la portadora (la deriva del reloj del HackRF puede moverla varios kHz).
// La primera etapa es la cara: su transición va de `paso` a fs₁ − paso sobre fs, y se evalúa sólo a la salida.
#pragma once
#include <memory>

#include "filtros.h"
#include "nco.h"

namespace sintonia {

class CanalizadorFino {
public:
    CanalizadorFino(double fs, double paso = 16'000, double fsObjetivo = 48'000, size_t maxBloque = 1 << 18);
    void sintonizar(double hz) { mezclador_.sintonizar(hz); etapa1_->reiniciar(); etapa2_->reiniciar(); }
    double desplazamientoHz() const { return mezclador_.desplazamientoHz(); }
    double residuoHz() const { return mezclador_.residuoHz(); }
    /// Devuelve cuántas muestras a fs2 ha escrito.
    int procesar(const float* xr, const float* xi, int n, float* yr, float* yi);
    /// Romper a propósito (pestaña «Cadena») la etapa 1 (fs → fs₁) o la 2 (fs₁ → fs₂).
    void romper(int etapa, bool sinAntialias, int acortar);
    const std::vector<float>& coeficientes(int etapa) const { return (etapa == 1 ? etapa1_ : etapa2_)->coeficientes(); }
    double paso(int etapa) const { return dis_[etapa == 1 ? 1 : 2].paso; }

    const double fs;
    int d1, d2 = 5;
    double fs1, fs2;
    int coeficientes1, coeficientes2;

private:
    MezcladorTabla mezclador_;
    DisenoPasoBajo dis_[3];
    bool sinAA_[3] = {false, false, false};
    int acortar_[3] = {1, 1, 1};
    BufC mezcla_, medio_;
    std::unique_ptr<DecimadorComplejo> etapa1_, etapa2_;
};

}  // namespace sintonia
