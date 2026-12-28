// Decodificador C4FM / Yaesu System Fusion (YSF):
//   discriminador (Hz) ─▶ filtro adaptado RRC (α=0,2) ─▶ correlación de sincronismo (0xD471C9634D)
//       ─▶ muestreo 4-FSK (−3, −1, +1, +3) a 4800 Bd ─▶ FICH (desentrelazado 20×5, Viterbi K=5, 4×Golay(24,12), CRC-16)
//       ─┬─ DCH (desentrelazado, Viterbi, CRC-16, desblanqueo PN9) → indicativos, repetidor, ID, modo
//        └─ VCH (V/D-1 AMBE 3600×2450, V/D-2 AMBE 2450, Voice-FR IMBE 7200×4400) → síntesis MBE a 8 kHz ─▶ remuestreo a fs
//
// Funciona a cualquier frecuencia de muestreo del canal NFM (~47,7–50 kHz) usando espaciado fraccionario
// sps = fs / 4800 con interpolación cúbica de Catmull-Rom, tanto en CadenaNFM (con ojo, histograma, log y vocoder)
// como en los canales ligeros de MezcladorNFM (solo audio e indicativo, con mínimo consumo de CPU).
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "filtros.h"
#include "util.h"
#include "visual.h"

struct mbe_parameters;

namespace sintonia {

struct TramaYSF {
    long num = 0;
    double t = 0;
    int fi = 0;          // 0=HC, 1=CC, 2=TC, 3=Test
    int dt = 0;          // 0=V/D-1, 1=Data-FR, 2=V/D-2, 3=Voice-FR
    int fn = 0, ft = 0;
    int dgId = 0;
    bool voip = false;
    bool crcOk = false;
    float corr = 0;
    int vitMet = 0;
    int golayErr = 0;
    int vchErr = 0;
    std::string origen;
    std::string repetidor;
};

struct LlamadaYSF {
    long id = 0;
    double tInicio = 0;
    double duracion = 0;
    std::string origen;
    std::string destino;
    std::string radioId;
    std::string downlink;
    std::string uplink;
    std::string modo;    // "V/D-1", "V/D-2", "Voice-FR", "Data-FR"
    bool voip = false;
    int dgId = 0;
    int tramas = 0;
    bool enCurso = false;
};

class DecodificadorYSF {
public:
    static constexpr double tasaSimbolo = 4800.0;
    static constexpr double pasoDesvNom = 900.0;   // niveles 4-FSK nominales: ±900 y ±2700 Hz

    explicit DecodificadorYSF(double fs, bool ligero = false);
    ~DecodificadorYSF();
    DecodificadorYSF(const DecodificadorYSF&) = delete;
    DecodificadorYSF& operator=(const DecodificadorYSF&) = delete;

    void reiniciar();
    /// Procesa n muestras del discriminador en Hz y entrega n muestras de voz sintetizada a fs en audioOut.
    /// Devuelve true cuando la conmutación automática (AMS) debe emitir la voz C4FM en lugar del audio analógico.
    bool procesar(const float* discHz, int n, float* audioOut);
    void decaer();

    const std::vector<float>& coeficientesRRC() const { return hRRC_; }
    static const char* nombreFI(int fi);
    static const char* nombreDT(int dt);
    static const char* nombreCM(int cm);

    const double fs;
    const double spsNominal;
    const bool ligero;

    // Estado de conmutación automática (AMS)
    bool activo = false;
    bool bloqueado = false;

    // Último FICH y metadatos del QSO actual
    int fi = -1, cs = 0, cm = 0, fn = 0, ft = 0, dt = 2, dgId = 0;
    bool voip = false, devEstrecha = false, sqlCode = false;
    std::string origen, destino, radioId, downlink, uplink;
    std::string rem1, rem2, rem3, rem4;

    // Medidas físicas y de FEC
    double tasaMedida = tasaSimbolo;
    float corrSinc = 0;
    float desvioEstimHz = 0;
    float pasoEstimHz = 900.f;
    float merDB = 0;
    int ultimaMetVit = 0;
    int ultimosErrGolay = 0;
    long tramasTotal = 0, tramasOK = 0, tramasCRCmal = 0;
    long dchOK = 0, dchMal = 0;
    long bloquesVoz = 0;
    long erroresFECVoz = 0;

    // Diagnósticos visuales (sólo cuando !ligero)
    Densidad ojo{160, 120, 0.f, 2.f, -4.5f, 4.5f};
    std::vector<float> histSimbolos;   // 64 bins en [-4.5, +4.5]
    std::deque<TramaYSF> tramas;       // últimas 30 tramas
    std::deque<LlamadaYSF> llamadas;   // últimas 20 llamadas

    // Vocoder MBE (última subtrama de 20 ms, sólo cuando !ligero)
    float f0Hz = 0;
    int numArmonicos = 0;
    float fraccionSonora = 0;
    int mbeErrs = 0, mbeErrs2 = 0;
    std::array<uint8_t, 56> voicing{};
    std::array<float, 56> amplitudes{};   // amplitud relativa [0..1] por armónico
    Historia histF0{200};                 // 50 Hz (4 s de contorno de f0; 0 si sordo)

private:
    enum class Estado { BUSCAR, VERIFICAR_FICH, CARGA_TRAMA, SEGUIR_SINC };

    struct Correl {
        double r = 0;
        double a = 900.0;
        double b = 0.0;
    };

    float muestra(double t) const;
    Correl evaluarSinc(double t0, double sps) const;
    bool refinarPico(double tCentro, double radio, double pasoInicial, double& mejorT, Correl& mejorC) const;
    void avanzarMaquina();
    void procesarFich();
    void procesarTrama();
    void decodificarCabecera(const uint8_t dib[480]);
    void decodificarVD1(const uint8_t dib[480]);
    void decodificarVD2(const uint8_t dib[480]);
    void decodificarVFR(const uint8_t dib[480]);
    void procesarCSD1(const uint8_t bytes[20]);
    void procesarCSD2(const uint8_t bytes[20]);
    void procesarCSD3(const uint8_t bytes[20]);
    void actualizarLlamada(bool cerrar);
    void empujarVoz8k(const float* s160, int n);
    void capturarMBE(int err1, int err2);
    void extraerAudio(float* out, int n);

    static constexpr int HCAP = 1 << 14;   // 16384 muestras (~328 ms a 50 kHz)
    static constexpr int HMASC = HCAP - 1;
    static constexpr int ACAP = 1 << 15;   // 32768 muestras de anillo de voz a fs (~655 ms)
    static constexpr int AMASC = ACAP - 1;

    std::vector<float> hRRC_;
    std::unique_ptr<DecimadorReal> rrc_;
    BufF tmpRRC_{2048};
    std::vector<float> hist_;
    int64_t pos_ = 0;          // total de muestras introducidas en hist_
    double tSenal_ = 0;

    Estado estado_ = Estado::BUSCAR;
    double tScan_ = 0;
    double tSync_ = 0;
    double tPred_ = 0;
    double spsEst_ = 10.0;
    double a_ = 900.0, b_ = 0.0;
    bool fichOk_ = false;
    int ultimoDt_ = 2;
    bool vfrSubHeader_ = false;
    int perdidas_ = 0;
    int esperarFinMuestras_ = 0;
    long sigLlamadaId_ = 1;
    double tUltimaTrama_ = -1e9;
    int vchErrTrama_ = 0;

    // Estado MBE (oculto con punteros para no exponer mbelib.h)
    std::unique_ptr<mbe_parameters> curMP_, prevMP_, prevMPEnh_;

    // Remuestreo 8 kHz → fs y anillo de audio
    std::vector<float> cola8k_;
    double fase8k_ = 0;
    float ult8k_[4] = {};
    Biquad lpVoz1_, lpVoz2_;
    std::vector<float> anilloVoz_;
    size_t lecVoz_ = 0, escVoz_ = 0;
    float ultMuestra_ = 0;
};

}  // namespace sintonia
