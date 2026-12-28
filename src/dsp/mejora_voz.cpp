#include "mejora_voz.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fftw3.h>
#include <mutex>

extern "C" {
#include "rnnoise.h"
}

namespace sintonia {
namespace {

std::mutex& fftwMutex() {
    static std::mutex m;
    return m;
}

constexpr float PI_F = 3.14159265358979323846f;

inline float expintE1(float v) {
    if (v <= 1e-6f) return 13.238f;
    if (v < 1.0f) {
        return -std::log(v) - 0.57721566f + v - 0.25f * v * v + 0.0555556f * v * v * v;
    }
    return (std::exp(-v) / v) * ((v * v + 2.334733f * v + 0.250621f) / (v * v + 3.330657f * v + 1.681534f));
}

}  // namespace

MejoraVoz::MejoraVoz(double fs, bool esFM) : fs_(fs), esFM_(esFM) {
    win_.resize(N_FFT);
    for (int i = 0; i < N_FFT; i++) {
        win_[i] = std::sin(PI_F * (i + 0.5f) / N_FFT);
    }
    inFifo_.assign(N_FFT, 0.f);
    outOla_.assign(N_FFT, 0.f);
    fftIn_.assign(N_FFT, 0.f);
    fftOut_.assign(2 * BINS, 0.f);
    noisePsd_.assign(BINS, 1e-6f);
    smoothP_.assign(BINS, 1e-6f);
    minP_.assign(BINS, 1e-6f);
    prevGain_.assign(BINS, 1.0f);
    prevGamma_.assign(BINS, 1.0f);
    speechProb_.assign(BINS, 0.0f);

    {
        std::lock_guard<std::mutex> g(fftwMutex());
        planFwd_ = fftwf_plan_dft_r2c_1d(N_FFT, fftIn_.data(), reinterpret_cast<fftwf_complex*>(fftOut_.data()), FFTW_ESTIMATE);
        planInv_ = fftwf_plan_dft_c2r_1d(N_FFT, reinterpret_cast<fftwf_complex*>(fftOut_.data()), fftIn_.data(), FFTW_ESTIMATE);
    }

    rnn_ = rnnoise_create(nullptr);
    rnnIn_.assign(RNN_N, 0.f);
    rnnDry_.assign(RNN_N, 0.f);
    rnnOut_.assign(2 * RNN_N, 0.f);

    agcAtk_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.008 * fs_)));
    agcRel_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.220 * fs_)));

    reiniciar();
}

MejoraVoz::~MejoraVoz() {
    {
        std::lock_guard<std::mutex> g(fftwMutex());
        if (planFwd_) fftwf_destroy_plan(planFwd_);
        if (planInv_) fftwf_destroy_plan(planInv_);
    }
    if (rnn_) rnnoise_destroy(rnn_);
}

void MejoraVoz::configurar(const AjustesMejora& a) {
    bool cambioRed = (a.reductor != aj_.reductor);
    aj_ = a;
    if (cambioRed) {
        std::fill(inFifo_.begin(), inFifo_.end(), 0.f);
        std::fill(outOla_.begin(), outOla_.end(), 0.f);
        std::fill(prevGain_.begin(), prevGain_.end(), 1.0f);
        std::fill(prevGamma_.begin(), prevGamma_.end(), 1.0f);
        std::fill(speechProb_.begin(), speechProb_.end(), 0.0f);
        stftPos_ = 0;
        stftFrames_ = 0;
        rnnInPos_ = 0;
        rnnOutPos_ = 0;
        rnnOutLen_ = RNN_N;
        std::fill(rnnOut_.begin(), rnnOut_.end(), 0.f);
        atenLin_ = 1.0f;
        atenuacionDB = 0.f;
        vad = 0.f;
    }
}

void MejoraVoz::reiniciar() {
    dcWin_.fill(0.f);
    dcLleno_ = 0;
    clicsCont_ = 0;
    clicsMuestras_ = 0;
    clicsPorSeg = 0.f;

    std::fill(inFifo_.begin(), inFifo_.end(), 0.f);
    std::fill(outOla_.begin(), outOla_.end(), 0.f);
    std::fill(noisePsd_.begin(), noisePsd_.end(), 1e-6f);
    std::fill(smoothP_.begin(), smoothP_.end(), 1e-6f);
    std::fill(minP_.begin(), minP_.end(), 1e-6f);
    std::fill(prevGain_.begin(), prevGain_.end(), 1.0f);
    std::fill(prevGamma_.begin(), prevGamma_.end(), 1.0f);
    std::fill(speechProb_.begin(), speechProb_.end(), 0.0f);
    stftPos_ = 0;
    stftFrames_ = 0;

    std::fill(rnnIn_.begin(), rnnIn_.end(), 0.f);
    std::fill(rnnDry_.begin(), rnnDry_.end(), 0.f);
    std::fill(rnnOut_.begin(), rnnOut_.end(), 0.f);
    rnnInPos_ = 0;
    rnnOutPos_ = 0;
    rnnOutLen_ = RNN_N;

    agcEnv_ = 0.05f;
    agcGain_ = 1.0f;
    agcDB = 0.f;
    atenLin_ = 1.0f;
    atenuacionDB = 0.f;
    vad = 0.f;
    estabaActivo_ = false;
    activoAhora = false;
}

void MejoraVoz::procesar(float* audio, int n, bool activo) {
    activoAhora = activo;
    if (!activo || n <= 0) {
        if (estabaActivo_) {
            // Al cerrar el silenciador o pasar a C4FM, decaemos indicadores a reposo
            atenuacionDB = 0.f;
            agcDB = 0.f;
            vad = 0.f;
            clicsPorSeg = 0.f;
            estabaActivo_ = false;
        }
        return;
    }
    if (!estabaActivo_) {
        // Nueva ráfaga analógica: reinicia el estimador inicial de ruido para adaptarse rápido
        stftFrames_ = 0;
        estabaActivo_ = true;
    }

    if (esFM_ && aj_.declicker) {
        procesarDeclicker(audio, n);
    } else {
        clicsPorSeg = 0.f;
    }

    if (aj_.reductor == ReductorVoz::Espectral) {
        procesarEspectral(audio, n);
    } else if (aj_.reductor == ReductorVoz::RNNoise) {
        procesarRNNoise(audio, n);
    } else {
        atenuacionDB = 0.f;
        vad = 0.f;
    }

    if (aj_.agc) {
        procesarAGC(audio, n);
    } else {
        agcDB = 0.f;
    }
}

void MejoraVoz::procesarDeclicker(float* x, int n) {
    const float kUmbral = aj_.nivel == NivelMejora::Suave ? 7.5f : (aj_.nivel == NivelMejora::Medio ? 5.5f : 4.0f);
    std::array<float, 9> tmp;
    std::array<float, 9> dev;

    for (int i = 0; i < n; i++) {
        if (dcLleno_ < 9) {
            dcWin_[dcLleno_++] = x[i];
            if (dcLleno_ < 9) {
                x[i] = 0.f;
                continue;
            }
        } else {
            for (int k = 0; k < 8; k++) dcWin_[k] = dcWin_[k + 1];
            dcWin_[8] = x[i];
        }

        tmp = dcWin_;
        std::nth_element(tmp.begin(), tmp.begin() + 4, tmp.end());
        float med = tmp[4];
        for (int k = 0; k < 9; k++) dev[k] = std::fabs(dcWin_[k] - med);
        std::nth_element(dev.begin(), dev.begin() + 4, dev.end());
        float mad = std::max(dev[4], 0.012f);

        float centro = dcWin_[4];
        if (std::fabs(centro - med) > kUmbral * mad) {
            // Reemplazar pico aislado con interpolación de sus vecinos inmediatos
            centro = 0.5f * (dcWin_[3] + dcWin_[5]);
            dcWin_[4] = centro;
            clicsCont_++;
        }
        x[i] = centro;
    }
    clicsMuestras_ += n;
    if (clicsMuestras_ >= static_cast<int>(0.25 * fs_)) {
        float tasa = static_cast<float>(clicsCont_ * fs_ / clicsMuestras_);
        clicsPorSeg += 0.4f * (tasa - clicsPorSeg);
        clicsCont_ = 0;
        clicsMuestras_ = 0;
    }
}

void MejoraVoz::procesarEspectral(float* x, int n) {
    const float gMin = aj_.nivel == NivelMejora::Suave ? 0.316f : (aj_.nivel == NivelMejora::Medio ? 0.178f : 0.079f);
    constexpr float ALPHA_DD = 0.96f;
    const float normFFT = 1.0f / N_FFT;

    double ein = 0.0, eout = 0.0;
    for (int i = 0; i < n; i++) ein += x[i] * x[i];

    for (int i = 0; i < n; i++) {
        inFifo_[HOP + stftPos_] = x[i];
        float outSample = outOla_[stftPos_];
        outOla_[stftPos_] = 0.f;
        x[i] = outSample;
        stftPos_++;

        if (stftPos_ == HOP) {
            stftPos_ = 0;
            // Análisis
            for (int k = 0; k < N_FFT; k++) fftIn_[k] = inFifo_[k] * win_[k];
            fftwf_execute(planFwd_);

            stftFrames_++;
            for (int b = 0; b < BINS; b++) {
                float re = fftOut_[2 * b];
                float im = fftOut_[2 * b + 1];
                float p = (re * re + im * im) * normFFT;

                if (stftFrames_ <= 5) {
                    smoothP_[b] = p;
                    minP_[b] = p;
                    noisePsd_[b] = std::max(p, 1e-10f);
                } else {
                    smoothP_[b] = 0.8f * smoothP_[b] + 0.2f * p;
                    minP_[b] = std::min(smoothP_[b], minP_[b] * 1.012f);
                    float ratio = smoothP_[b] / std::max(minP_[b], 1e-12f);
                    float prob = ratio > 2.2f ? 1.0f : 0.0f;
                    speechProb_[b] = 0.7f * speechProb_[b] + 0.3f * prob;
                    float alphaD = 0.85f + 0.14f * speechProb_[b];
                    noisePsd_[b] = alphaD * noisePsd_[b] + (1.0f - alphaD) * p;
                }

                float gamma = std::min(p / std::max(noisePsd_[b], 1e-12f), 1000.0f);
                float xi = ALPHA_DD * (prevGain_[b] * prevGain_[b] * prevGamma_[b]) +
                           (1.0f - ALPHA_DD) * std::max(gamma - 1.0f, 0.0f);
                xi = std::max(xi, 1e-3f);

                float v = (xi / (1.0f + xi)) * gamma;
                float g = (xi / (1.0f + xi)) * std::exp(0.5f * expintE1(v));
                g = std::clamp(g, gMin, 1.0f);

                prevGain_[b] = g;
                prevGamma_[b] = gamma;

                fftOut_[2 * b] = re * g * normFFT;
                fftOut_[2 * b + 1] = im * g * normFFT;
            }

            // Síntesis OLA
            fftwf_execute(planInv_);
            for (int k = 0; k < HOP; k++) {
                outOla_[k] = outOla_[HOP + k] + fftIn_[k] * win_[k];
            }
            for (int k = HOP; k < N_FFT; k++) {
                outOla_[k] = fftIn_[k] * win_[k];
            }
            std::memcpy(inFifo_.data(), inFifo_.data() + HOP, HOP * sizeof(float));
        }
    }

    for (int i = 0; i < n; i++) eout += x[i] * x[i];
    if (ein > 1e-9) {
        float rel = static_cast<float>(std::clamp(eout / ein, 0.01, 1.0));
        atenLin_ += 0.15f * (rel - atenLin_);
        atenuacionDB = 10.0f * std::log10(std::max(atenLin_, 1e-4f));
    }
    vad = 0.f;
}

void MejoraVoz::procesarRNNoise(float* x, int n) {
    const float wet = aj_.nivel == NivelMejora::Suave ? 0.55f : (aj_.nivel == NivelMejora::Medio ? 0.80f : 1.0f);
    const float dry = 1.0f - wet;

    double ein = 0.0, eout = 0.0;
    for (int i = 0; i < n; i++) ein += x[i] * x[i];

    for (int i = 0; i < n; i++) {
        rnnDry_[rnnInPos_] = x[i];
        rnnIn_[rnnInPos_] = x[i] * 32768.0f;
        rnnInPos_++;

        float y = rnnOut_[rnnOutPos_++];
        x[i] = y;

        if (rnnInPos_ == RNN_N) {
            rnnInPos_ = 0;
            float tmpOut[RNN_N];
            float pVad = rnnoise_process_frame(rnn_, tmpOut, rnnIn_.data());
            vad += 0.25f * (pVad - vad);

            // Compactar lo que quede sin leer en rnnOut_ y añadir el nuevo bloque mezclado
            int rem = rnnOutLen_ - rnnOutPos_;
            if (rem > 0 && rnnOutPos_ > 0) {
                std::memmove(rnnOut_.data(), rnnOut_.data() + rnnOutPos_, rem * sizeof(float));
            }
            rnnOutPos_ = 0;
            for (int k = 0; k < RNN_N; k++) {
                float w = tmpOut[k] * (1.0f / 32768.0f);
                rnnOut_[rem + k] = wet * w + dry * rnnDry_[k];
            }
            rnnOutLen_ = rem + RNN_N;
        }
    }

    for (int i = 0; i < n; i++) eout += x[i] * x[i];
    if (ein > 1e-9) {
        float rel = static_cast<float>(std::clamp(eout / ein, 0.01, 1.0));
        atenLin_ += 0.15f * (rel - atenLin_);
        atenuacionDB = 10.0f * std::log10(std::max(atenLin_, 1e-4f));
    }
}

void MejoraVoz::procesarAGC(float* x, int n) {
    constexpr float TARGET_RMS = 0.18f;
    constexpr float GATE_RMS = 0.005f;
    constexpr float MAX_GAIN = 8.0f;
    constexpr float MIN_GAIN = 0.25f;

    for (int i = 0; i < n; i++) {
        float s = std::fabs(x[i]);
        float alpha = (s > agcEnv_) ? agcAtk_ : agcRel_;
        agcEnv_ += alpha * (s - agcEnv_);

        float targetGain = 1.0f;
        if (agcEnv_ > GATE_RMS) {
            targetGain = std::clamp(TARGET_RMS / agcEnv_, MIN_GAIN, MAX_GAIN);
        }
        agcGain_ += 0.002f * (targetGain - agcGain_);

        float y = x[i] * agcGain_;
        // Limitador suave para evitar recorte
        if (std::fabs(y) > 0.7f) {
            y = 0.7f * std::tanh(y / 0.7f);
        }
        x[i] = y;
    }
    agcDB = 20.0f * std::log10(std::max(agcGain_, 1e-3f));
}

}  // namespace sintonia
