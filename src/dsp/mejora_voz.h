// Limpieza y mejora de voz analógica (sólo voz, nunca sobre voz digital C4FM):
//   - Eliminador de clics FM (mediana local de 9 muestras para picos de umbral)
//   - Reductor espectral MMSE-LSA (STFT Hann √, 512 muestras, seguimiento por mínimos)
//   - Supresor neuronal RNNoise (480 muestras a 48 kHz, mezcla según intensidad)
//   - AGC / compresor suave de voz con puerta de silencio y limitador
#pragma once
#include <array>
#include <cstdint>
#include <vector>

struct DenoiseState;
struct fftwf_plan_s;

namespace sintonia {

enum class ReductorVoz { Ninguno = 0, Espectral = 1, RNNoise = 2 };
enum class NivelMejora { Suave = 0, Medio = 1, Fuerte = 2 };

struct AjustesMejora {
    ReductorVoz reductor = ReductorVoz::Ninguno;
    NivelMejora nivel = NivelMejora::Medio;
    bool declicker = false;
    bool agc = false;
};

class MejoraVoz {
public:
    explicit MejoraVoz(double fs, bool esFM);
    ~MejoraVoz();
    MejoraVoz(const MejoraVoz&) = delete;
    MejoraVoz& operator=(const MejoraVoz&) = delete;

    void configurar(const AjustesMejora& a);
    void reiniciar();

    /// Procesa `n` muestras in-place en `audio`. Si `activo` es false (silenciador cerrado o C4FM),
    /// no altera `audio` y actualiza los indicadores a reposo.
    void procesar(float* audio, int n, bool activo);

    // Telemetría para el panel Enhancement
    float atenuacionDB = 0.f;   // reducción media de energía (dB, <= 0)
    float agcDB = 0.f;          // ganancia actual del AGC (dB)
    float vad = 0.f;            // probabilidad de voz de RNNoise (0..1)
    float clicsPorSeg = 0.f;    // clics FM suprimidos por segundo
    bool activoAhora = false;

private:
    void procesarDeclicker(float* x, int n);
    void procesarEspectral(float* x, int n);
    void procesarRNNoise(float* x, int n);
    void procesarAGC(float* x, int n);

    const double fs_;
    const bool esFM_;
    AjustesMejora aj_;

    // De-clicker (ventana deslizante de 9 muestras, latencia 4)
    std::array<float, 9> dcWin_{};
    int dcLleno_ = 0;
    int clicsCont_ = 0;
    int clicsMuestras_ = 0;

    // MMSE-LSA (STFT N=512, HOP=256)
    static constexpr int N_FFT = 512;
    static constexpr int HOP = 256;
    static constexpr int BINS = N_FFT / 2 + 1;
    std::vector<float> win_;
    std::vector<float> inFifo_, outOla_, fftIn_;
    std::vector<float> fftOut_;   // intercalado re, im (2 * BINS)
    std::vector<float> noisePsd_, smoothP_, minP_, prevGain_, prevGamma_, speechProb_;
    int stftPos_ = 0;
    int stftFrames_ = 0;
    fftwf_plan_s* planFwd_ = nullptr;
    fftwf_plan_s* planInv_ = nullptr;

    // RNNoise (480 muestras)
    static constexpr int RNN_N = 480;
    DenoiseState* rnn_ = nullptr;
    std::vector<float> rnnIn_, rnnOut_, rnnDry_;
    int rnnInPos_ = 0, rnnOutPos_ = 0, rnnOutLen_ = 0;

    // AGC de voz
    float agcEnv_ = 0.05f;
    float agcGain_ = 1.0f;
    float agcAtk_ = 0.0f, agcRel_ = 0.0f;

    // Telemetría suavizada
    float atenLin_ = 1.0f;
    bool estabaActivo_ = false;
};

}  // namespace sintonia
