#include "banda.h"

#include <cmath>

namespace sintonia {

EtapaBanda::EtapaBanda(double fs_, int nFFT, size_t maxBloque, double tramasPorSegundo)
    : fs(fs_), i_(maxBloque), q_(maxBloque), tmp_(maxBloque), espectro_(nFFT) {
    cadaN_ = std::max(nFFT, static_cast<int>(fs / tramasPorSegundo));
}

void EtapaBanda::procesar(const int8_t* raw, int n) {
    asegurar(n);
    float* __restrict I = i_.p;
    float* __restrict Q = q_.p;
    for (int k = 0; k < n; k++) { I[k] = raw[2 * k]; Q[k] = raw[2 * k + 1]; }

    // Estadística del ADC (en LSB)
    float mi = 0, mq = 0;
    long rec = 0;
    double si = 0, sq = 0, sumI = 0, sumQ = 0;
    for (int k = 0; k < n; k++) {
        float a = std::fabs(I[k]), b = std::fabs(Q[k]);
        mi = std::max(mi, a);
        mq = std::max(mq, b);
        rec += (a > 126.5f) + (b > 126.5f);
        si += static_cast<double>(I[k]) * I[k];
        sq += static_cast<double>(Q[k]) * Q[k];
        sumI += I[k];
        sumQ += Q[k];
    }
    picoAcum_ = std::max(picoAcum_, std::max(mi, mq));
    recortadas_ += rec;
    rmsAcum_ += si + sq;   // = (ri² + rq²)·n
    if (bitsADC < 8) {
        // recuantificar a b bits: el escalón es s = 2^(8−b) LSB y cada muestra va al centro del suyo
        const float s = static_cast<float>(1 << (8 - std::max(1, bitsADC)));
        for (int k = 0; k < n; k++) {
            I[k] = (std::floor(I[k] / s) + 0.5f) * s;
            Q[k] = (std::floor(Q[k] / s) + 0.5f) * s;
        }
    }
    muestrasADC_ += 2L * n;
    if (muestrasADC_ >= static_cast<long>(fs / 2)) {
        picoADC = picoAcum_;
        fraccionRecorte = static_cast<double>(recortadas_) / static_cast<double>(muestrasADC_);
        rmsADC = static_cast<float>(std::sqrt(rmsAcum_ / static_cast<double>(muestrasADC_ / 2) / 2));
        picoAcum_ = 0; recortadas_ = 0; muestrasADC_ = 0; rmsAcum_ = 0;
    }

    // Escala a [−1, 1) y quita la continua (media suavizada entre bloques)
    float mediaI = static_cast<float>(sumI / n), mediaQ = static_cast<float>(sumQ / n);
    dcI += 0.2f * (mediaI / 128 - dcI);
    dcQ += 0.2f * (mediaQ / 128 - dcQ);
    const float esc = 1.f / 128, oi = -dcI, oq = -dcQ;
    for (int k = 0; k < n; k++) { I[k] = I[k] * esc + oi; Q[k] = Q[k] * esc + oq; }

    // Estimación de ν sobre x (submuestreada: 1 de cada 8)
    const int paso = 8;
    int m = n / paso;
    auto productos = [&](const float* a, const float* b, float& rr, float& ii, float& ri) {
        rr = ii = ri = 0;
        for (int k = 0; k < m; k++) {
            float x = a[k * paso], y = b[k * paso];
            rr += x * x; ii += y * y; ri += x * y;
        }
    };
    float rr, ii, ri2;
    productos(I, Q, rr, ii, ri2);
    const double a = 0.05;
    sxxR_ += a * (static_cast<double>(rr - ii) - sxxR_);
    sxxI_ += a * (static_cast<double>(2 * ri2) - sxxI_);
    pxx_ += a * (static_cast<double>(rr + ii) - pxx_);
    nuR = static_cast<float>(sxxR_ / (2 * pxx_));
    nuI = static_cast<float>(sxxI_ / (2 * pxx_));
    double modNu = std::sqrt(static_cast<double>(nuR * nuR + nuI * nuI));
    irrAntes = -20 * std::log10(std::max(modNu, 1e-6));
    desequilibrioGanancia = 20 * std::log10(std::max(1e-6, (1 + 2.0 * nuR) / std::max(1e-6, 1 - 2.0 * nuR)));
    desequilibrioFase = -2.0 * nuI * 180 / PI;

    if (corregirIQ) {
        // y = x − ν̂·x*:  yr = xr(1 − νr) − xi·νi ;  yi = xi(1 + νr) − xr·νi
        const float a1 = 1 - nuR, b1 = -nuI, a2 = -nuI, b2 = 1 + nuR;
        float* __restrict T = tmp_.p;
        for (int k = 0; k < n; k++) {
            float x = I[k], y = Q[k];
            T[k] = x * a1 + y * b1;
            Q[k] = x * a2 + y * b2;
        }
        i_.intercambiar(tmp_);
        I = i_.p;
        productos(I, Q, rr, ii, ri2);
        syyR_ += a * (static_cast<double>(rr - ii) - syyR_);
        syyI_ += a * (static_cast<double>(2 * ri2) - syyI_);
        pyy_ += a * (static_cast<double>(rr + ii) - pyy_);
        double r = std::sqrt(syyR_ * syyR_ + syyI_ * syyI_) / (2 * pyy_);
        irrDespues = -20 * std::log10(std::max(r, 1e-6));
    } else {
        irrDespues = irrAntes;
    }

    // Tramas de espectro
    int N = espectro_.n();
    int pos = hastaTrama_;
    while (pos + N <= n) {
        espectro_.acumular(I + pos, Q + pos);
        pos += cadaN_;
    }
    hastaTrama_ = pos >= n ? pos - n : 0;
    if (pos < n && pos + N > n) hastaTrama_ = pos + cadaN_ - n;
}

// ---------------------------------------------------------------------------------------------

Canalizador::Canalizador(double fs_, size_t maxBloque) : fs(fs_), tabla_(1), mezcla_(maxBloque), medio_(1) {
    d1 = std::max(2, static_cast<int>(std::round(fs / 1'200'000)));
    fs1 = fs / d1;
    fs2 = fs1 / 5;
    nt_ = static_cast<int>(std::round(fs / 1000));
    tabla_.asegurar(nt_);
    medio_.asegurar(maxBloque / d1 + 16);
    dis1_ = {125'000, fs1 - 125'000, fs, 70};
    etapa1_ = std::make_unique<DecimadorComplejo>(d1, dis1_.coeficientes(), maxBloque);
    etapa2_ = std::make_unique<DecimadorComplejo>(5, std::vector<float>{1.f}, maxBloque / d1 + 16);
    cambiarAnchoBanda(200'000);
    sintonizar(0);
}

DisenoPasoBajo Canalizador::disenoCanal(double bw) const {
    double paso = bw / 2;
    double eliminada = std::min(fs2 - paso, paso + 40'000);
    return {paso, eliminada, fs1, 70};
}

void Canalizador::cambiarAnchoBanda(double bw) {
    anchoBanda = bw;
    etapa2_->cambiar(disenoCanal(bw).coeficientes(sinAA_[2], acortar_[2]));
}

void Canalizador::romper(int etapa, bool sinAntialias, int acortar) {
    if (etapa != 1 && etapa != 2) return;
    if (sinAA_[etapa] == sinAntialias && acortar_[etapa] == acortar) return;
    sinAA_[etapa] = sinAntialias;
    acortar_[etapa] = acortar;
    if (etapa == 1) etapa1_->cambiar(dis1_.coeficientes(sinAntialias, acortar));
    else cambiarAnchoBanda(anchoBanda);
}

void Canalizador::sintonizar(double hz) {
    desplazamientoKHz_ = static_cast<int>(std::round(hz / 1000));
    double q = desplazamientoKHz_;
    for (int k = 0; k < nt_; k++) {
        double ang = -2 * PI * q * k / nt_;
        tabla_.re[k] = static_cast<float>(std::cos(ang));
        tabla_.im[k] = static_cast<float>(std::sin(ang));
    }
    idx_ = 0;
    etapa1_->reiniciar();
    etapa2_->reiniciar();
}

int Canalizador::procesar(const float* xr, const float* xi, int n, float* yr, float* yi) {
    mezcla_.asegurar(n);
    int hecho = 0;
    while (hecho < n) {
        int tramo = std::min(n - hecho, nt_ - idx_);
        const float* __restrict ar = xr + hecho;
        const float* __restrict ai = xi + hecho;
        const float* __restrict br = tabla_.re.p + idx_;
        const float* __restrict bi = tabla_.im.p + idx_;
        float* __restrict cr = mezcla_.re.p + hecho;
        float* __restrict ci = mezcla_.im.p + hecho;
        for (int k = 0; k < tramo; k++) {
            cr[k] = ar[k] * br[k] - ai[k] * bi[k];
            ci[k] = ar[k] * bi[k] + ai[k] * br[k];
        }
        hecho += tramo;
        idx_ += tramo;
        if (idx_ == nt_) idx_ = 0;
    }
    medio_.asegurar(n / d1 + 16);
    int m = etapa1_->procesar(mezcla_.re.p, mezcla_.im.p, n, medio_.re.p, medio_.im.p);
    return etapa2_->procesar(medio_.re.p, medio_.im.p, m, yr, yi);
}

}  // namespace sintonia
