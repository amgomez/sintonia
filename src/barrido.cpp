#include "barrido.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace sintonia {

const std::vector<int> CadenaBarrido::puntos = {8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096};

namespace {
double reloj() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

int CadenaBarrido::puntosPara(int desdeMHz, int hastaMHz, int n) {
    for (auto it = puntos.rbegin(); it != puntos.rend(); ++it)
        if (*it <= n && (hastaMHz - desdeMHz) * 1e6 / (FS / *it) <= MAX_BINS) return *it;
    return puntos.front();
}

CadenaBarrido::CadenaBarrido(int desde, int hasta, int n_)
    : desdeMHz(desde), hastaMHz(hasta), n(n_), binHz(FS / n_),
      bins(static_cast<int>(std::lround((hasta - desde) * 1e6 / (FS / n_)))),
      pasada(bins, -140.f), esp_(n_), xr_(n_), xi_(n_), actual_(bins, -140.f), tmp_(n_), maxAcc_(bins, -400.f),
      sumaAcc_(bins, 0.0) {}

void CadenaBarrido::gananciaCambiada() {
    tirarEnCurso_ = true;
    std::fill(sumaAcc_.begin(), sumaAcc_.end(), 0.0);
    std::fill(maxAcc_.begin(), maxAcc_.end(), -400.f);
    acumuladas_ = 0;
}

int CadenaBarrido::tomar(std::vector<float>& media, std::vector<float>& maximo) {
    const int a = acumuladas_;
    if (!a) return 0;
    media.resize(bins);
    maximo.resize(bins);
    for (int k = 0; k < bins; k++) {
        media[k] = static_cast<float>(10 * std::log10(sumaAcc_[k] / a + 1e-30));
        maximo[k] = maxAcc_[k];
    }
    duracion = (finAcc_ - inicioAcc_) / a;
    std::fill(sumaAcc_.begin(), sumaAcc_.end(), 0.0);
    std::fill(maxAcc_.begin(), maxAcc_.end(), -400.f);
    acumuladas_ = 0;
    return a;
}

bool CadenaBarrido::procesar(const uint8_t* p) {
    if (p[0] != 0x7F || p[1] != 0x7F) { malos++; return false; }
    uint64_t f = 0;
    for (int k = 9; k >= 2; k--) f = (f << 8) | p[k];
    bloques++;
    bool nueva = false;
    if (f == static_cast<uint64_t>(desdeMHz) * 1'000'000ULL) {
        // empieza otra pasada: la que se llevaba queda como la última completa
        double t = reloj();
        const double recorte = muestras_ ? static_cast<double>(recortes_) / muestras_ : 0;
        const bool tirar = tirarEnCurso_ || (descartarSaturadas && recorte > 1e-4);
        tirarEnCurso_ = false;
        if (inicio_ >= 0 && sintoniasActual_ > 0 && tirar) {
            descartadas++;
            picoADC = pico_;               // la ganancia automática sí tiene que ver que satura
            fraccionRecorte = recorte;
            nueva = true;                  // una pasada completa, aunque no entre en el envío
        } else if (inicio_ >= 0 && sintoniasActual_ > 0) {
            pasada = actual_;
            for (int k = 0; k < bins; k++) {
                sumaAcc_[k] += std::exp(actual_[k] * 0.23025851f);   // 10^(dB/10)
                maxAcc_[k] = std::max(maxAcc_[k], actual_[k]);
            }
            if (acumuladas_++ == 0) inicioAcc_ = inicio_;
            finAcc_ = t;
            duracion = t - inicio_;   // la de esta pasada; tomar() la cambia por la media del envío
            sintonias = sintoniasActual_;
            picoADC = pico_;
            fraccionRecorte = muestras_ ? static_cast<double>(recortes_) / muestras_ : 0;
            pasadas++;
            nueva = true;
        }
        inicio_ = t;
        sintoniasActual_ = recortes_ = muestras_ = 0;
        pico_ = 0;
    }
    if (inicio_ < 0) return false;   // hasta el primer bloque de una pasada, nada
    sintoniasActual_++;
    const int8_t* s = reinterpret_cast<const int8_t*>(p);
    // el pico del ADC y las muestras recortadas, en todo el bloque menos la cabecera
    for (int k = 10; k < BYTES_BLOQUE; k++) {
        int v = s[k];
        int a = v < 0 ? -v : v;
        if (a > pico_) pico_ = static_cast<float>(a);
        if (v >= 127 || v <= -128) recortes_++;
    }
    muestras_ += BYTES_BLOQUE - 10;
    // Welch con todas las tramas de N que caben desde la muestra DESCARTE (antes acaba la cabecera)
    const int tramas = std::max(1, (MUESTRAS_BLOQUE - DESCARTE) / n);
    for (int t = 0; t < tramas; t++) {
        const int8_t* q = s + 2 * (MUESTRAS_BLOQUE - (t + 1) * n);
        if (bitsADC < 8) {
            const float s = static_cast<float>(1 << (8 - std::max(1, bitsADC)));
            for (int k = 0; k < n; k++) {
                xr_[k] = (std::floor(q[2 * k] / s) + 0.5f) * s * (1.f / 128);
                xi_[k] = (std::floor(q[2 * k + 1] / s) + 0.5f) * s * (1.f / 128);
            }
        } else {
            for (int k = 0; k < n; k++) {
                xr_[k] = q[2 * k] * (1.f / 128);
                xi_[k] = q[2 * k + 1] * (1.f / 128);
            }
        }
        esp_.acumular(xr_.p, xi_.p);
    }
    esp_.volcar(tmp_.data());   // fftshift: tmp_[j] es el bin j − N/2, a LO + (j − N/2)·bin
    // LO = F + 7,5 MHz; el bin de salida i está en desde + i·bin: i = (F − desde)/bin + 3N/8 + (j − N/2)
    const long base = std::lround((static_cast<double>(f) - desdeMHz * 1e6) / binHz) + 3 * n / 8 - n / 2;
    auto copiar = [&](int j0, int j1) {
        for (int j = j0; j < j1; j++) {
            long i = base + j;
            if (i >= 0 && i < bins) actual_[i] = tmp_[j];
        }
    };
    copiar(n / 2 - 3 * n / 8, n / 2 - n / 8);   // de F a F + 5 MHz
    copiar(n / 2 + n / 8, n / 2 + 3 * n / 8);   // de F + 10 a F + 15 MHz
    return nueva;
}

}  // namespace sintonia
