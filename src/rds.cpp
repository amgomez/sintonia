#include "rds.h"

#include "rdsdatos.h"

namespace sintonia {

DemoduladorRDS::DemoduladorRDS(double fsE, size_t maxEntrada)
    : fsEntrada(fsE), bbr_(maxEntrada), bbi_(maxEntrada), dr_(1), di_(1), fr_(1), fi_(1) {
    d = std::max(1, static_cast<int>(std::round(fsEntrada / 24'000)));
    fs = fsEntrada / d;
    spsNominal = fs / tasaChip;
    periodo_ = spsNominal;
    f57_ = 57'000 / fsEntrada;
    decim_ = std::make_unique<DecimadorComplejo>(d, diseno::pasoBajo(2'800, fs - 2'800, fsEntrada, 60), maxEntrada);
    size_t m = maxEntrada / d + 16;
    dr_.asegurar(m); di_.asegurar(m); fr_.asegurar(m); fi_.asegurar(m);
    filtroAdaptado_ = std::make_unique<DecimadorComplejo>(1, diseno::raizCosenoAlzado(spsNominal, 1, 8), m);
}

void DemoduladorRDS::reiniciar() {
    tSig_ = static_cast<double>(ultimo_ + 8);
    periodo_ = spsNominal;
    integ_ = 0;
    faseCostas = 0;
    frecCostas_ = 0;
    // Estados suavizados: un NaN que les llegue se quedaría para siempre
    decim_->reiniciar();
    filtroAdaptado_->reiniciar();
    for (int k = 0; k < hcap; k++) { hr_[k] = 0; hi_[k] = 0; }
    cag_ = 1; potencia_ = 1e-6f; yPrevR_ = 0; yPrevI_ = 0; chipPrev_ = 0;
    ampMedia_ = 1; errorCuad_ = 0; mer = 0; bloqueoCostas = 0; confianzaBifase = 0;
    relC_ = 0; relS_ = 0; relacionFasePiloto = NAN;
    metricas_[0] = metricas_[1] = 0;
    cuentaChips_ = 0;
    errorTiempo.vaciar(); periodoHist.vaciar(); fasesCostas.vaciar(); periodoAcum_.vaciar();
}

void DemoduladorRDS::interpolar(double t, float& r, float& im) const {
    double fl = std::floor(t);
    int i = static_cast<int>(fl);
    float mu = static_cast<float>(t - fl);
    float am, bm, a0, b0, a1, b1, a2, b2;
    muestra(i - 1, am, bm);
    muestra(i, a0, b0);
    muestra(i + 1, a1, b1);
    muestra(i + 2, a2, b2);
    float c3r = -am / 6 + a0 / 2 - a1 / 2 + a2 / 6;
    float c2r = am / 2 - a0 + a1 / 2;
    float c1r = -am / 3 - a0 / 2 + a1 - a2 / 6;
    float c3i = -bm / 6 + b0 / 2 - b1 / 2 + b2 / 6;
    float c2i = bm / 2 - b0 + b1 / 2;
    float c1i = -bm / 3 - b0 / 2 + b1 - b2 / 6;
    r = ((c3r * mu + c2r) * mu + c1r) * mu + a0;
    im = ((c3i * mu + c2i) * mu + c1i) * mu + b0;
}

void DemoduladorRDS::procesar(const float* mpx, int n, const float* cos3, const float* sin3, bool pilotoEnganchado) {
    bbr_.asegurar(n);
    bbi_.asegurar(n);
    bool conPiloto = usarPiloto && pilotoEnganchado && cos3 && sin3;
    if (conPiloto != mezclandoConPiloto) {
        mezclandoConPiloto = conPiloto;
        relacionFasePiloto = NAN;
        relC_ = 0; relS_ = 0;
    }
    float* __restrict br = bbr_.p;
    float* __restrict bi = bbi_.p;
    if (conPiloto) {
        // referencia = sin 3ψ = −cos 3θ  ⇒  banda base = MPX·e^{−j(3θ+π)} = −MPX·(cos 3θ − j sin 3θ)
        for (int k = 0; k < n; k++) { br[k] = -mpx[k] * cos3[k]; bi[k] = mpx[k] * sin3[k]; }
    } else {
        double f = faseNCO_;
        for (int k = 0; k < n; k++) {
            float s, c;
            senoCoseno(f, s, c);
            br[k] = mpx[k] * c;
            bi[k] = -mpx[k] * s;
            f += f57_;
            if (f >= 1) f -= 1;
        }
        faseNCO_ = f;
    }
    size_t mm = n / d + 16;
    dr_.asegurar(mm); di_.asegurar(mm); fr_.asegurar(mm); fi_.asegurar(mm);
    int m = decim_->procesar(br, bi, n, dr_.p, di_.p);
    if (m <= 0) return;
    int cuenta = m;
    const float* pr = dr_.p;
    const float* pi = di_.p;
    if (usarFiltroAdaptado) {
        cuenta = filtroAdaptado_->procesar(dr_.p, di_.p, m, fr_.p, fi_.p);
        pr = fr_.p;
        pi = fi_.p;
    }
    if (cuenta <= 0) return;
    // CAG por bloque
    float sr = 0, si = 0;
    for (int k = 0; k < cuenta; k++) { sr += pr[k] * pr[k]; si += pi[k] * pi[k]; }
    potencia_ += 0.1f * ((sr + si) / static_cast<float>(cuenta) - potencia_);
    cag_ = 1 / std::sqrt(std::max(potencia_, 1e-14f));
    for (int k = 0; k < cuenta; k++) {
        ultimo_++;
        int p = static_cast<int>(ultimo_ & (hcap - 1));
        hr_[p] = pr[k] * cag_;
        hi_[p] = pi[k] * cag_;
        // ¿hay muestras para el próximo chip?
        while (tSig_ + 2 <= static_cast<double>(ultimo_)) chip();
    }
}

void DemoduladorRDS::chip() {
    double t = tSig_;
    float yr, yi;
    interpolar(t, yr, yi);
    // Gardner: e = Re{y(t−T/2)·(y_k − y_{k−1})*}; e > 0 ⇒ se muestrea tarde
    float mr, mi;
    interpolar(t - periodo_ / 2, mr, mi);
    double e = static_cast<double>(mr * (yr - yPrevR_) + mi * (yi - yPrevI_));
    yPrevR_ = yr;
    yPrevI_ = yi;
    if (usarSincronismo) {
        double ec = std::max(-1.0, std::min(1.0, e));
        integ_ += kiT * ec;
        integ_ = std::max(-0.02, std::min(0.02, integ_));
        periodo_ = spsNominal * (1 - integ_);
        tSig_ += periodo_ - spsNominal * kpT * ec;
    } else {
        periodo_ = spsNominal;
        tSig_ += spsNominal;
    }
    periodoAcum_.meter(periodo_);
    errorTiempo.meter(static_cast<float>(e));
    periodoHist.meter(static_cast<float>((spsNominal / periodo_ - 1) * 1e6));

    // Costas BPSK, dirigido por decisión
    float c = static_cast<float>(std::cos(faseCostas)), s = static_cast<float>(std::sin(faseCostas));
    float zr = yr * c + yi * s;
    float zi = yi * c - yr * s;
    if (usarCostas) {
        double ec = static_cast<double>(zr >= 0 ? zi : -zi) / static_cast<double>(std::max(ampMedia_, 1e-3f));
        frecCostas_ += kiC * ec;
        frecCostas_ = std::max(-0.2, std::min(0.2, frecCostas_));
        faseCostas += frecCostas_ + kpC * ec;
        if (faseCostas > PI) faseCostas -= 2 * PI;
        else if (faseCostas < -PI) faseCostas += 2 * PI;
    }
    float modulo = zr * zr + zi * zi;
    if (modulo > 0) bloqueoCostas += 0.01f * ((zr * zr - zi * zi) / modulo - bloqueoCostas);
    fasesCostas.meter(static_cast<float>(faseCostas * 180 / PI));
    if (mezclandoConPiloto) {
        // Con mezcla coherente, la fase del Costas ES la fase del RDS respecto al tercer armónico del
        // piloto (módulo 180° por la ambigüedad BPSK): media circular sobre el ángulo doble.
        relC_ += 0.002 * (std::cos(2 * faseCostas) - relC_);
        relS_ += 0.002 * (std::sin(2 * faseCostas) - relS_);
        relacionFasePiloto = std::atan2(relS_, relC_) / 2 * 180 / PI;
    }

    // Calidad: amplitud media y MER
    float az = std::fabs(zr);
    ampMedia_ += 0.005f * (az - ampMedia_);
    float er = az - ampMedia_;
    errorCuad_ += 0.005f * (er * er + zi * zi - errorCuad_);
    mer = 10 * std::log10(std::max(ampMedia_ * ampMedia_, 1e-9f) / std::max(errorCuad_, 1e-9f));

    if (observador) {
        float g = 1 / std::max(ampMedia_, 1e-3f);
        observador->simbolo(yr * g, yi * g, zr * g, zi * g);
        // ojo: dos chips hacia atrás, derrotado con la fase del Costas
        double paso = 2 * periodo_ / 32;
        for (int j = 0; j <= 32; j++) {
            float ar, ai;
            interpolar(t - 2 * periodo_ + j * paso, ar, ai);
            trazaOjo_[j] = (ar * c + ai * s) * g;
        }
        observador->trazaOjo(trazaOjo_, 33);
    }

    // Bifase: los pares (c_{k−1}, c_k) bien alineados tienen signos opuestos
    float cv = zr;
    float dif = std::fabs(cv - chipPrev_);
    int par = static_cast<int>(cuentaChips_ & 1);
    metricas_[par] = metricas_[par] * 0.98f + dif;
    if (par == paridad) {
        float blando = chipPrev_ - cv;
        uint8_t bit = blando > 0 ? 1 : 0;
        uint8_t salida = bit ^ bitPrev_;
        bitPrev_ = bit;
        if (datos) datos->recibir(salida);
    }
    chipPrev_ = cv;
    cuentaChips_++;
    if (cuentaChips_ % 32 == 0) {
        int mejor = metricas_[1] > metricas_[0] ? 1 : 0;
        confianzaBifase = metricas_[mejor] / std::max(metricas_[1 - mejor], 1e-6f);
        if (mejor != paridad && confianzaBifase > 1.15f) paridad = mejor;
    }
}

}  // namespace sintonia
