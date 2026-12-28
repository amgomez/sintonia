// Banco de filtros de análisis polifásico, sobremuestreado ×2 (D = M/2), con prototipo de Kaiser.
// Polifasico.swift, con la DFT de FFTW en vez de la de vDSP (así vale cualquier M par).
//
// Canal c (frecuencia c·fs/M):  y_c[m] = (−1)^{c·m} · DFT{s_m}[c],
// con  s_m[i] = Σ_r h[rM + i] · x[mD + rM + i]  (ventana m de L = K·M muestras que empieza en mD).
// El bloque se ve como una matriz de filas de M muestras y se traspone (la columna j es C_j[u] = x[uM + j]):
//   ventanas pares  m = 2u:    s[i] = Σ_r h_i[r]·C_i[u + r]
//   ventanas impares m = 2u+1: s[i] = Σ_r h_i[r]·C_{i+D}[u + r]   (o C_{i−D}[u + r + 1] si i+D ≥ M)
// con h_i[r] = h[rM + i]: dos correlaciones de K coeficientes por rama y bloque, no por ventana.
#pragma once
#include <fftw3.h>

#include <memory>
#include <vector>

#include "pool.h"
#include "util.h"

namespace sintonia {

class BancoPolifasico {
public:
    static bool admite(double fs, double espaciado = 100'000);
    BancoPolifasico(double fs, Reparto* reparto, double espaciado = 100'000, int ramasPorCanal = 10,
                    size_t maxBloque = 1 << 18);
    ~BancoPolifasico();
    BancoPolifasico(const BancoPolifasico&) = delete;
    BancoPolifasico& operator=(const BancoPolifasico&) = delete;

    /// Índice de canal para un desplazamiento (Hz) respecto al centro.
    int canal(double hz) const;
    void fijarCanales(const std::vector<int>& cs);
    /// Procesa un bloque; deja en salida(j) las `cuenta` muestras nuevas del canal canales[j].
    void procesar(const float* ir, const float* iq, int n);
    void vaciarPotencias();

    const std::vector<int>& canales() const { return canales_; }
    BufC& salida(size_t j) { return *salidas_[j]; }

    double fs, espaciado;
    int m, d, k, l;
    double fsCanal;
    int maxSalidas;
    int cuenta = 0;
    std::vector<double> potencias;     // potencia acumulada de todos los canales (una ventana de cada 16)
    long ventanasPotencia = 0;
    double atenuacion, bordePaso, bordeEliminada;
    std::vector<float> prototipo;
    double tiempos[4] = {0, 0, 0, 0};  // trasposición, ramas, trasposición 2, DFT (s)

private:
    Reparto* reparto_;
    std::vector<std::vector<float>> ramas_;   // h_i[r]
    BufF xr_, xi_;
    size_t guardadas_ = 0;
    BufF tr_, ti_, sr_, si_, eR_, eI_, oR_, oI_;
    int tramos_;
    struct Tramo {
        float *inR, *inI, *outR, *outI;
        std::vector<double> pot;
        long ventanas = 0;
    };
    std::vector<Tramo> tramosDFT_;
    fftwf_plan plan_;
    long indice_ = 0;                      // índice absoluto de la ventana (para (−1)^{cm})
    std::vector<int> canales_;
    std::vector<std::unique_ptr<BufC>> salidas_;
};

}  // namespace sintonia
