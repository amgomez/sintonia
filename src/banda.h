// Etapa de banda ancha (int8 → float, continua, IQ ciego, espectro) y canalizador de la emisora
// sintonizada (NCO por tabla de 1 kHz y dos decimaciones: fs → ~1,2 MHz → ~240 kHz). Banda.swift.
#pragma once
#include <cstdint>
#include <memory>

#include "espectro.h"
#include "filtros.h"
#include "util.h"

namespace sintonia {

class EtapaBanda {
public:
    explicit EtapaBanda(double fs, int nFFT = 8192, size_t maxBloque = 1 << 18, double tramasPorSegundo = 400);
    /// Procesa `n` muestras complejas int8 entrelazadas; deja el resultado en i() y q() (en [−1, 1)).
    void procesar(const int8_t* raw, int n);
    const float* i() const { return i_.p; }
    const float* q() const { return q_.p; }
    Espectrometro& espectro() { return espectro_; }

    double fs;
    bool corregirIQ = true;
    /// Bits del ADC (pestaña «Cadena», romper): con menos de 8 se recuantifican las muestras al centro de su escalón de
    /// 2^(8−b) LSB, después de medir el ADC (así el pico y la ganancia automática no se enteran de la rotura).
    int bitsADC = 8;
    // Medidas
    float dcI = 0, dcQ = 0;
    float nuR = 0, nuI = 0;
    double irrAntes = 0, irrDespues = 0;
    double desequilibrioGanancia = 0, desequilibrioFase = 0;
    float picoADC = 0;            // máx |x| en LSB (0..128)
    double fraccionRecorte = 0;
    float rmsADC = 0;             // rms en LSB

private:
    void asegurar(size_t n) { i_.asegurar(n); q_.asegurar(n); tmp_.asegurar(n); }
    BufF i_, q_, tmp_;
    double sxxR_ = 0, sxxI_ = 0, pxx_ = 1e-9;
    double syyR_ = 0, syyI_ = 0, pyy_ = 1e-9;
    long recortadas_ = 0, muestrasADC_ = 0;
    float picoAcum_ = 0;
    double rmsAcum_ = 0;
    Espectrometro espectro_;
    int cadaN_;
    int hastaTrama_ = 0;
};

class Canalizador {
public:
    explicit Canalizador(double fs, size_t maxBloque = 1 << 18);
    DisenoPasoBajo disenoCanal(double bw) const;
    void cambiarAnchoBanda(double bw);
    /// Romper a propósito (pestaña «Cadena») la etapa 1 (fs → fs₁) o 2 (el filtro del canal, fs₁ → fs₂).
    void romper(int etapa, bool sinAntialias, int acortar);
    const std::vector<float>& coeficientes(int etapa) const { return (etapa == 1 ? etapa1_ : etapa2_)->coeficientes(); }
    /// La banda útil de cada etapa (Hz): lo que tiene que llegar intacto, y sobre lo que no debe plegarse nada.
    double paso(int etapa) const { return etapa == 1 ? dis1_.paso : disenoCanal(anchoBanda).paso; }
    /// Desplazamiento de la emisora respecto al centro del HackRF, en Hz (se redondea a 1 kHz).
    void sintonizar(double hz);
    double desplazamientoHz() const { return desplazamientoKHz_ * 1000.0; }
    /// Devuelve cuántas muestras a fs2 ha escrito.
    int procesar(const float* xr, const float* xi, int n, float* yr, float* yi);

    double fs;
    int d1;
    double fs1, fs2;
    double anchoBanda = 200'000;

private:
    int nt_;
    DisenoPasoBajo dis1_;
    bool sinAA_[3] = {false, false, false};
    int acortar_[3] = {1, 1, 1};
    BufC tabla_;
    int desplazamientoKHz_ = 0;
    int idx_ = 0;
    BufC mezcla_, medio_;
    std::unique_ptr<DecimadorComplejo> etapa1_, etapa2_;
};

}  // namespace sintonia
