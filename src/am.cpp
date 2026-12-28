#include "am.h"

#include <algorithm>
#include <cmath>

namespace sintonia {

const std::vector<double> CadenaAM::anchos = {3'000, 5'000, 6'000, 8'000, 10'000, 16'000};
const std::vector<double> CadenaAM::pasos = {1'000, 5'000, 6'250, 25'000.0 / 3, 9'000, 10'000, 12'500, 25'000, 100'000};

CadenaAM::CadenaAM(double fs_) : fs(fs_), pll(fs_), agc(fs_), silenciador(fs_), mejora(fs_, false) { fijarAncho(8'000); }

void CadenaAM::fijarAncho(double bw) {
    ancho = bw;
    double paso = bw / 2, eliminada = paso + std::max(1'000.0, 0.25 * paso);
    auto h = diseno::pasoBajo(paso, eliminada, fs, 70);
    if (filtro_) filtro_->cambiar(std::move(h));
    else filtro_ = std::make_unique<DecimadorComplejo>(1, std::move(h), 1 << 16);
}

void CadenaAM::sintonizada(double f, double res) {
    frecuencia = f;
    residuo = res;
    pll.reiniciar();
    // donde debería estar la portadora con el error de reloj conocido
    pll.fijarFrecuencia(-ppmReloj * 1e-6 * f + res);
    agc.reiniciar();
    mejora.reiniciar();
    filtro_->reiniciar();
    deciEnganchado_ = 0;
    desvioHist.vaciar();
    nivelHist.vaciar();
}

void CadenaAM::procesar(const float* re, const float* im, int n) {
    while (n > 0) {
        int t = std::min(n, 1 << 15);
        espCanal.meter(re, im, t);
        pll.procesar(re, im, t, y_.re.p, y_.im.p);
        int c = filtro_->procesar(y_.re.p, y_.im.p, t, yf_.re.p, yf_.im.p);
        const float* fr = yf_.re.p;
        const float* fi = yf_.im.p;
        for (int k = 0; k < c; k++) {
            potencia_ += fr[k] * fr[k] + fi[k] * fi[k];
            potQ_ += fi[k] * fi[k];
        }
        usandoSincrono = sincrono && pll.enganchado;
        if (usandoSincrono) std::copy(fr, fr + c, d_.p);
        else envolvente(fr, fi, c, d_.p);
        agc.procesar(d_.p, c, m_.p);
        float* m = m_.p;
        for (int k = 0; k < c; k++) {
            pico_ = std::max(pico_, std::fabs(m[k]));
            potAudio_ += m[k] * m[k];
        }
        espAudio.meter(m, nullptr, c);
        // constelación con la portadora en 1: una raya sobre el eje real (1 ± m) si está enganchada
        float inv = pll.amplitud > 1e-9f ? 1 / pll.amplitud : 0;
        for (int k = 0; k < c; k += 4) constelacion.meter(fr[k] * inv, fi[k] * inv);
        silenciador.aplicar(m, c);
        const bool activoAM = std::isnan(silenciador.umbralDB) || silenciador.abierto;
        mejora.procesar(m, c, activoAM);
        if (alAudio) alAudio(m, m, c);
        muestras_ += c;
        if (muestras_ >= fs / 10) cadaDecima();
        re += t; im += t; n -= t;
    }
}

void CadenaAM::cadaDecima() {
    double cuenta = muestras_;
    nivelDB = static_cast<float>(10 * std::log10(potencia_ / cuenta + 1e-20));
    float a = pll.amplitud;
    cnrDB = pll.enganchado ? static_cast<float>(10 * std::log10(a * a / (2 * potQ_ / cuenta) + 1e-20)) : NAN;
    nivelAudioDB = static_cast<float>(10 * std::log10(potAudio_ / cuenta + 1e-20));
    indicePico = std::max(pico_, indicePico * 0.8f);
    silenciador.actualizar(nivelDB);
    potencia_ = potQ_ = potAudio_ = 0;
    pico_ = 0;
    muestras_ = 0;
    espCanal.volcar();
    espAudio.volcar();
    desvioHist.meter(static_cast<float>(desvioHz()));
    nivelHist.meter(nivelDB);

    // Adquisición gruesa: sin enganche, el lazo salta a la raya más alta a ±10 kHz si destaca 15 dB sobre la
    // mediana del canal (una portadora); si no la hay, vuelve a donde debería estar con el error de reloj conocido.
    if (++decimas_ % 3 == 0 && !pll.enganchado) {
        const auto& s = espCanal.media;
        const int N = static_cast<int>(s.size());
        std::vector<float> ord(s);
        std::nth_element(ord.begin(), ord.begin() + N / 2, ord.end());
        float mediana = ord[N / 2];
        int mejor = -1;
        for (int k = 0; k < N; k++) {
            double f = (k - N / 2) * fs / N;
            if (std::fabs(f - residuo) > 10'000) continue;
            if (mejor < 0 || s[k] > s[mejor]) mejor = k;
        }
        hayPortadora = mejor >= 0 && s[mejor] > mediana + 15;
        double objetivo = hayPortadora ? (mejor - N / 2) * fs / N : -ppmReloj * 1e-6 * frecuencia + residuo;
        if (std::fabs(objetivo - pll.frecuenciaHz()) > 20) pll.fijarFrecuencia(objetivo);
    }
    if (pll.enganchado) {
        hayPortadora = true;
        // tras 1 s enganchado, el desvío entra en el error de reloj aprendido
        if (++deciEnganchado_ > 10 && frecuencia > 0 && desvioCreible(desvioHz(), frecuencia, ppmReloj))
            ppmReloj += 0.05 * (-desvioHz() / frecuencia * 1e6 - ppmReloj);
    } else {
        deciEnganchado_ = 0;
    }
}

}  // namespace sintonia
