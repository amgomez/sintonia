#include "ysf.h"

#include <algorithm>
#include <cmath>
#include <cstring>

extern "C" {
#include "mbelib.h"
}

namespace sintonia {
namespace {

constexpr uint64_t SYNC_WORD = 0xD471C9634DULL;   // 40 bits = 20 dibits
constexpr float DIBIT_A_NIVEL[4] = {+1.f, +3.f, -1.f, -3.f};

// Paridades sistemáticas del código Golay extendido (24,12) (MSB = bit 0 de datos)
constexpr uint16_t GOLAY24_P[12] = {
    0b110001110101, 0b011000111011, 0b111101101000, 0b011110110100,
    0b001111011010, 0b110110011001, 0b011011001101, 0b001101100111,
    0b110111000110, 0b101010010111, 0b100100111110, 0b100011101011
};

// Entrelazado de bits V/D-2 (26×4 = 104 bits)
constexpr int VD2_INTER[104] = {
    0,26,52,78,  1,27,53,79,  2,28,54,80,  3,29,55,81,  4,30,56,82,  5,31,57,83,
    6,32,58,84,  7,33,59,85,  8,34,60,86,  9,35,61,87, 10,36,62,88, 11,37,63,89,
   12,38,64,90, 13,39,65,91, 14,40,66,92, 15,41,67,93, 16,42,68,94, 17,43,69,95,
   18,44,70,96, 19,45,71,97, 20,46,72,98, 21,47,73,99, 22,48,74,100,23,49,75,101,
   24,50,76,102,25,51,77,103
};

// Entrelazado AMBE 3600×2450 (V/D-1)
constexpr int AMBE_RW[36] = {
    0,1,0,1,0,1, 0,1,0,1,0,1, 0,1,0,1,0,1, 0,1,0,1,0,2, 0,2,0,2,0,2, 0,2,0,2,0,2
};
constexpr int AMBE_RX[36] = {
   23,10,22,9,21,8, 20,7,19,6,18,5, 17,4,16,3,15,2, 14,1,13,0,12,10, 11,9,10,8,9,7, 8,6,7,5,6,4
};
constexpr int AMBE_RY[36] = {
    0,2,0,2,0,2, 0,2,0,3,0,3, 1,3,1,3,1,3, 1,3,1,3,1,3, 1,3,1,3,1,3, 1,3,1,3,1,3
};
constexpr int AMBE_RZ[36] = {
    5,3,4,2,3,1, 2,0,1,13,0,12, 22,11,21,10,20,9, 19,8,18,7,17,6, 16,5,15,4,14,3, 13,2,12,1,11,0
};

// Entrelazado IMBE 7200×4400 (Voice-FR)
constexpr int VFR_INTER[144] = {
     0, 24, 48, 72, 96,120, 25,  1, 73, 49,121, 97,
     2, 26, 50, 74, 98,122, 27,  3, 75, 51,123, 99,
     4, 28, 52, 76,100,124, 29,  5, 77, 53,125,101,
     6, 30, 54, 78,102,126, 31,  7, 79, 55,127,103,
     8, 32, 56, 80,104,128, 33,  9, 81, 57,129,105,
    10, 34, 58, 82,106,130, 35, 11, 83, 59,131,107,
    12, 36, 60, 84,108,132, 37, 13, 85, 61,133,109,
    14, 38, 62, 86,110,134, 39, 15, 87, 63,135,111,
    16, 40, 64, 88,112,136, 41, 17, 89, 65,137,113,
    18, 42, 66, 90,114,138, 43, 19, 91, 67,139,115,
    20, 44, 68, 92,116,140, 45, 21, 93, 69,141,117,
    22, 46, 70, 94,118,142, 47, 23, 95, 71,143,119
};

struct TablasYSF {
    uint8_t pnBits[512]{};
    uint8_t pnBytes[64]{};
    uint32_t golay24Err[4096]{};
    bool golay24Ok[4096]{};
    uint32_t golay23Err[2048]{};
    bool golay23Ok[2048]{};
    int hamming15Pos[16]{};
    float syncSym[20]{};
    double syncMedia = 0;
    double syncVar = 0;

    TablasYSF() {
        // PN9 (x^9 + x^5 + 1, semilla 0x1C9)
        uint32_t sr = 0x1c9;
        for (int i = 0; i < 512; i++) {
            uint32_t b0 = sr & 1;
            uint32_t b4 = (sr >> 4) & 1;
            sr >>= 1;
            sr |= (b4 ^ b0) << 8;
            pnBits[i] = static_cast<uint8_t>(b0);
            if (i % 8 == 0) pnBytes[i / 8] = 0;
            pnBytes[i / 8] |= static_cast<uint8_t>(b0 << (7 - (i % 8)));
        }
        // Tabla de síndromes Golay(24,12) para hasta 3 errores
        auto syn24 = [](uint32_t w) -> uint16_t {
            uint16_t d = static_cast<uint16_t>((w >> 12) & 0xFFF);
            uint16_t p = static_cast<uint16_t>(w & 0xFFF);
            uint16_t exp = 0;
            for (int i = 0; i < 12; i++) if ((d >> (11 - i)) & 1) exp ^= GOLAY24_P[i];
            return exp ^ p;
        };
        golay24Err[0] = 0; golay24Ok[0] = true;
        for (int i = 0; i < 24; i++) {
            uint32_t e = 1u << (23 - i);
            uint16_t s = syn24(e);
            golay24Err[s] = e; golay24Ok[s] = true;
        }
        for (int i = 0; i < 24; i++)
            for (int j = i + 1; j < 24; j++) {
                uint32_t e = (1u << (23 - i)) | (1u << (23 - j));
                uint16_t s = syn24(e);
                golay24Err[s] = e; golay24Ok[s] = true;
            }
        for (int i = 0; i < 24; i++)
            for (int j = i + 1; j < 24; j++)
                for (int k = j + 1; k < 24; k++) {
                    uint32_t e = (1u << (23 - i)) | (1u << (23 - j)) | (1u << (23 - k));
                    uint16_t s = syn24(e);
                    golay24Err[s] = e; golay24Ok[s] = true;
                }
        // Tabla de síndromes Golay(23,12) (primeras 11 columnas de paridad)
        auto syn23 = [](uint32_t w) -> uint16_t {
            uint16_t d = static_cast<uint16_t>((w >> 11) & 0xFFF);
            uint16_t p = static_cast<uint16_t>(w & 0x7FF);
            uint16_t exp = 0;
            for (int i = 0; i < 12; i++) if ((d >> (11 - i)) & 1) exp ^= (GOLAY24_P[i] >> 1);
            return exp ^ p;
        };
        golay23Err[0] = 0; golay23Ok[0] = true;
        for (int i = 0; i < 23; i++) {
            uint32_t e = 1u << (22 - i);
            uint16_t s = syn23(e);
            golay23Err[s] = e; golay23Ok[s] = true;
        }
        for (int i = 0; i < 23; i++)
            for (int j = i + 1; j < 23; j++) {
                uint32_t e = (1u << (22 - i)) | (1u << (22 - j));
                uint16_t s = syn23(e);
                golay23Err[s] = e; golay23Ok[s] = true;
            }
        for (int i = 0; i < 23; i++)
            for (int j = i + 1; j < 23; j++)
                for (int k = j + 1; k < 23; k++) {
                    uint32_t e = (1u << (22 - i)) | (1u << (22 - j)) | (1u << (22 - k));
                    uint16_t s = syn23(e);
                    golay23Err[s] = e; golay23Ok[s] = true;
                }
        // Hamming(15,11) para IMBE Voice-FR
        static constexpr uint8_t H15[4][15] = {
            {1,1,1,1,0,1,0,1,1,0,0, 1,0,0,0},
            {0,1,1,1,1,0,1,0,1,1,0, 0,1,0,0},
            {0,0,1,1,1,1,0,1,0,1,1, 0,0,1,0},
            {1,1,1,0,1,0,1,1,0,0,1, 0,0,0,1}
        };
        std::fill(std::begin(hamming15Pos), std::end(hamming15Pos), -1);
        for (int c = 0; c < 15; c++) {
            int s = (H15[0][c] << 3) | (H15[1][c] << 2) | (H15[2][c] << 1) | H15[3][c];
            hamming15Pos[s] = c;
        }
        // Plantilla de sincronismo de 20 símbolos 4-FSK
        for (int i = 0; i < 20; i++) {
            int dib = static_cast<int>((SYNC_WORD >> (38 - 2 * i)) & 3);
            syncSym[i] = DIBIT_A_NIVEL[dib];
            syncMedia += syncSym[i];
        }
        syncMedia /= 20.0;
        for (int i = 0; i < 20; i++) {
            double d = syncSym[i] - syncMedia;
            syncVar += d * d;
        }
    }
};

const TablasYSF& tablas() {
    static const TablasYSF t;
    return t;
}

uint16_t crc16YSF(const uint8_t* data, int len) {
    uint16_t crc = 0x0000;
    for (int i = 0; i < len; i++) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021) : static_cast<uint16_t>(crc << 1);
    }
    return crc ^ 0xFFFF;
}

int viterbiYSF(const uint8_t* dibits, int n, uint8_t* outBits) {
    int cost[16], ncost[16];
    for (int s = 0; s < 16; s++) cost[s] = (s == 0) ? 0 : 1'000'000;
    uint8_t prevState[200][16];
    uint8_t prevBit[200][16];
    for (int t = 0; t < n; t++) {
        for (int s = 0; s < 16; s++) ncost[s] = 1'000'000;
        const uint8_t obs = dibits[t] & 3;
        for (int s = 0; s < 16; s++) {
            if (cost[s] >= 1'000'000) continue;
            for (int b = 0; b < 2; b++) {
                const int reg = (s << 1) | b;
                const int exp = (__builtin_parity(reg & 0x19) << 1) | __builtin_parity(reg & 0x17);
                const int nc = cost[s] + __builtin_popcount(obs ^ exp);
                const int ns = reg & 15;
                if (nc < ncost[ns]) {
                    ncost[ns] = nc;
                    prevState[t][ns] = static_cast<uint8_t>(s);
                    prevBit[t][ns] = static_cast<uint8_t>(b);
                }
            }
        }
        std::memcpy(cost, ncost, sizeof(cost));
    }
    int st = 0;
    const int metrica = cost[0];
    for (int t = n - 1; t >= 0; t--) {
        outBits[t] = prevBit[t][st];
        st = prevState[t][st];
    }
    return metrica;
}

bool decodGolay24(const uint8_t bits24[24], uint8_t out12[12], int& errs) {
    const auto& tb = tablas();
    uint32_t w = 0;
    for (int i = 0; i < 24; i++) w = (w << 1) | (bits24[i] & 1);
    uint16_t d = static_cast<uint16_t>((w >> 12) & 0xFFF);
    uint16_t p = static_cast<uint16_t>(w & 0xFFF);
    uint16_t exp = 0;
    for (int i = 0; i < 12; i++) if ((d >> (11 - i)) & 1) exp ^= GOLAY24_P[i];
    uint16_t s = exp ^ p;
    if (!tb.golay24Ok[s]) return false;
    uint32_t e = tb.golay24Err[s];
    errs = __builtin_popcount(e);
    w ^= e;
    for (int i = 0; i < 12; i++) out12[i] = static_cast<uint8_t>((w >> (23 - i)) & 1);
    return true;
}

int decodGolay23(const uint8_t bits23[23], uint8_t out12[12]) {
    const auto& tb = tablas();
    uint32_t w = 0;
    for (int i = 0; i < 23; i++) w = (w << 1) | (bits23[i] & 1);
    uint16_t d = static_cast<uint16_t>((w >> 11) & 0xFFF);
    uint16_t p = static_cast<uint16_t>(w & 0x7FF);
    uint16_t exp = 0;
    for (int i = 0; i < 12; i++) if ((d >> (11 - i)) & 1) exp ^= (GOLAY24_P[i] >> 1);
    uint16_t s = exp ^ p;
    int errs = 0;
    if (tb.golay23Ok[s]) {
        uint32_t e = tb.golay23Err[s];
        errs = __builtin_popcount(e);
        w ^= e;
    }
    for (int i = 0; i < 12; i++) out12[i] = static_cast<uint8_t>((w >> (22 - i)) & 1);
    return errs;
}

int decodHamming15(const uint8_t bits15[15], uint8_t out11[11]) {
    const auto& tb = tablas();
    uint8_t b[15];
    std::memcpy(b, bits15, 15);
    static constexpr uint8_t H15[4][15] = {
        {1,1,1,1,0,1,0,1,1,0,0, 1,0,0,0},
        {0,1,1,1,1,0,1,0,1,1,0, 0,1,0,0},
        {0,0,1,1,1,1,0,1,0,1,1, 0,0,1,0},
        {1,1,1,0,1,0,1,1,0,0,1, 0,0,0,1}
    };
    int syn = 0;
    for (int r = 0; r < 4; r++) {
        int acc = 0;
        for (int c = 0; c < 15; c++) acc ^= (b[c] & H15[r][c]);
        syn = (syn << 1) | (acc & 1);
    }
    int errs = 0;
    if (syn != 0) {
        int pos = tb.hamming15Pos[syn];
        if (pos >= 0) { b[pos] ^= 1; errs = 1; }
    }
    std::memcpy(out11, b, 11);
    return errs;
}

std::vector<float> disenarRRC(double sps, double alfa = 0.2, int simbolosSpan = 8) {
    int n = static_cast<int>(std::lround(simbolosSpan * sps)) | 1;
    n = std::clamp(n, 21, 161);
    std::vector<float> h(static_cast<size_t>(n));
    double suma = 0;
    const double mitad = (n - 1) * 0.5;
    for (int i = 0; i < n; i++) {
        const double t = (i - mitad) / sps;
        double v;
        if (std::fabs(t) < 1e-9) {
            v = 1.0 - alfa + 4.0 * alfa / PI;
        } else if (std::fabs(std::fabs(t) - 1.0 / (4.0 * alfa)) < 1e-6) {
            v = (alfa / std::sqrt(2.0)) *
                ((1.0 + 2.0 / PI) * std::sin(PI / (4.0 * alfa)) + (1.0 - 2.0 / PI) * std::cos(PI / (4.0 * alfa)));
        } else {
            v = (std::sin(PI * t * (1.0 - alfa)) + 4.0 * alfa * t * std::cos(PI * t * (1.0 + alfa))) /
                (PI * t * (1.0 - std::pow(4.0 * alfa * t, 2)));
        }
        h[static_cast<size_t>(i)] = static_cast<float>(v);
        suma += v;
    }
    if (std::fabs(suma) > 1e-9)
        for (float& x : h) x = static_cast<float>(x / suma);
    return h;
}

std::string limpiarCampo(const uint8_t* p, int n) {
    std::string s;
    s.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) {
        uint8_t c = p[i];
        if (c >= 32 && c < 127) s.push_back(static_cast<char>(c));
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    size_t ini = 0;
    while (ini < s.size() && s[ini] == ' ') ini++;
    s.erase(0, ini);
    return s;
}

bool esIndicativoUtil(const std::string& s) {
    if (s.empty()) return false;
    bool tieneAlnum = false;
    for (char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) tieneAlnum = true;
    }
    return tieneAlnum;
}

uint8_t cuantizarDibit(float u) {
    if (u >= 2.0f) return 1;      // +3 -> 01
    if (u >= 0.0f) return 0;      // +1 -> 00
    if (u >= -2.0f) return 2;     // -1 -> 10
    return 3;                     // -3 -> 11
}

}  // namespace

const char* DecodificadorYSF::nombreFI(int fi) {
    static const char* n[4] = {"HC", "CC", "TC", "Test"};
    return (fi >= 0 && fi < 4) ? n[fi] : "—";
}

const char* DecodificadorYSF::nombreDT(int dt) {
    static const char* n[4] = {"V/D-1", "Data-FR", "V/D-2", "Voice-FR"};
    return (dt >= 0 && dt < 4) ? n[dt] : "—";
}

const char* DecodificadorYSF::nombreCM(int cm) {
    static const char* n[4] = {"Grupo / CQ", "Radio ID", "Reservado", "Individual"};
    return (cm >= 0 && cm < 4) ? n[cm] : "—";
}

DecodificadorYSF::DecodificadorYSF(double fs_, bool ligero_)
    : fs(fs_), spsNominal(fs_ / tasaSimbolo), ligero(ligero_),
      histSimbolos(64, 0.f),
      hRRC_(disenarRRC(fs_ / tasaSimbolo, 0.2, 8)),
      rrc_(std::make_unique<DecimadorReal>(1, hRRC_, 2048)),
      hist_(HCAP, 0.f),
      spsEst_(fs_ / tasaSimbolo),
      curMP_(std::make_unique<mbe_parameters>()),
      prevMP_(std::make_unique<mbe_parameters>()),
      prevMPEnh_(std::make_unique<mbe_parameters>()),
      lpVoz1_(Biquad::pasoBajo(3'400, fs_, 0.5412)),
      lpVoz2_(Biquad::pasoBajo(3'400, fs_, 1.3066)),
      anilloVoz_(ACAP, 0.f) {
    (void)tablas();
    rrc_->prellenar(hRRC_.size() - 1);
    mbe_initMbeParms(curMP_.get(), prevMP_.get(), prevMPEnh_.get());
}

DecodificadorYSF::~DecodificadorYSF() = default;

void DecodificadorYSF::reiniciar() {
    rrc_->reiniciar();
    rrc_->prellenar(hRRC_.size() - 1);
    std::fill(hist_.begin(), hist_.end(), 0.f);
    pos_ = 0;
    tSenal_ = 0;
    estado_ = Estado::BUSCAR;
    tScan_ = 0;
    tSync_ = 0;
    tPred_ = 0;
    spsEst_ = spsNominal;
    tasaMedida = tasaSimbolo;
    a_ = pasoDesvNom;
    b_ = 0;
    activo = false;
    bloqueado = false;
    fichOk_ = false;
    ultimoDt_ = 2;
    vfrSubHeader_ = false;
    perdidas_ = 0;
    esperarFinMuestras_ = 0;
    fi = -1;
    corrSinc = 0;
    desvioEstimHz = 0;
    pasoEstimHz = static_cast<float>(pasoDesvNom);
    merDB = 0;
    ultimaMetVit = 0;
    ultimosErrGolay = 0;
    origen.clear(); destino.clear(); radioId.clear(); downlink.clear(); uplink.clear();
    rem1.clear(); rem2.clear(); rem3.clear(); rem4.clear();
    f0Hz = 0; numArmonicos = 0; fraccionSonora = 0;
    mbeErrs = 0; mbeErrs2 = 0;
    voicing.fill(0); amplitudes.fill(0.f);
    histF0.vaciar();
    ojo.vaciar();
    std::fill(histSimbolos.begin(), histSimbolos.end(), 0.f);
    tramas.clear();
    llamadas.clear();
    tramasTotal = tramasOK = tramasCRCmal = dchOK = dchMal = bloquesVoz = erroresFECVoz = 0;
    mbe_initMbeParms(curMP_.get(), prevMP_.get(), prevMPEnh_.get());
    fase8k_ = 0;
    std::memset(ult8k_, 0, sizeof(ult8k_));
    lpVoz1_.reiniciar();
    lpVoz2_.reiniciar();
    lecVoz_ = escVoz_ = 0;
    ultMuestra_ = 0;
}

float DecodificadorYSF::muestra(double t) const {
    const int64_t k = static_cast<int64_t>(std::floor(t));
    const float mu = static_cast<float>(t - static_cast<double>(k));
    const float y0 = hist_[static_cast<size_t>((k - 1) & HMASC)];
    const float y1 = hist_[static_cast<size_t>(k & HMASC)];
    const float y2 = hist_[static_cast<size_t>((k + 1) & HMASC)];
    const float y3 = hist_[static_cast<size_t>((k + 2) & HMASC)];
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * mu + c2) * mu + c1) * mu + c0;
}

DecodificadorYSF::Correl DecodificadorYSF::evaluarSinc(double t0, double sps) const {
    const auto& tb = tablas();
    double xs[20];
    double mediaX = 0;
    for (int k = 0; k < 20; k++) {
        xs[k] = muestra(t0 + k * sps);
        mediaX += xs[k];
    }
    mediaX /= 20.0;
    double cov = 0, varX = 0;
    for (int k = 0; k < 20; k++) {
        const double dx = xs[k] - mediaX;
        const double ds = tb.syncSym[k] - tb.syncMedia;
        cov += dx * ds;
        varX += dx * dx;
    }
    Correl c;
    if (varX < 1e-3) return c;
    c.r = cov / std::sqrt(varX * tb.syncVar);
    c.a = cov / tb.syncVar;
    c.b = mediaX - c.a * tb.syncMedia;
    return c;
}

bool DecodificadorYSF::refinarPico(double tCentro, double radio, double pasoInicial, double& mejorT, Correl& mejorC) const {
    bool hallado = false;
    mejorC = Correl{};
    mejorT = tCentro;
    for (double t = tCentro - radio; t <= tCentro + radio + 1e-6; t += pasoInicial) {
        if (t < 4.0 || t + 20.0 * spsEst_ + 3.0 >= static_cast<double>(pos_)) continue;
        Correl c = evaluarSinc(t, spsEst_);
        if (c.a > 350.0 && c.a < 1800.0 && c.r > mejorC.r) {
            mejorC = c;
            mejorT = t;
            hallado = true;
        }
    }
    if (!hallado) return false;
    // Refinamiento fino a ±1 muestra en pasos de 0,2 muestras
    const double base = mejorT;
    for (double dt = -pasoInicial; dt <= pasoInicial + 1e-6; dt += 0.2) {
        const double t = base + dt;
        if (t < 4.0 || t + 20.0 * spsEst_ + 3.0 >= static_cast<double>(pos_)) continue;
        Correl c = evaluarSinc(t, spsEst_);
        if (c.a > 350.0 && c.a < 1800.0 && c.r > mejorC.r) {
            mejorC = c;
            mejorT = t;
        }
    }
    return true;
}

bool DecodificadorYSF::procesar(const float* discHz, int n, float* audioOut) {
    int hecho = 0;
    while (hecho < n) {
        const int bloque = std::min(n - hecho, 512);
        const int m = rrc_->procesar(discHz + hecho, bloque, tmpRRC_.p);
        for (int k = 0; k < m; k++) {
            hist_[static_cast<size_t>(pos_ & HMASC)] = tmpRRC_[k];
            pos_++;
        }
        tSenal_ += bloque / fs;
        avanzarMaquina();
        extraerAudio(audioOut + hecho, bloque);
        if (esperarFinMuestras_ > 0) {
            esperarFinMuestras_ -= bloque;
            if (esperarFinMuestras_ <= 0 && !bloqueado) {
                esperarFinMuestras_ = 0;
                activo = false;
            }
        }
        hecho += bloque;
    }
    // Si lleva >1,8 s sin tramas válidas y la cola ya se vació, cerrar QSO abierto
    if (!bloqueado && activo && esperarFinMuestras_ <= 0 && escVoz_ == lecVoz_) activo = false;
    if (!ligero && !llamadas.empty() && llamadas.back().enCurso && (tSenal_ - tUltimaTrama_) > 1.8) {
        llamadas.back().enCurso = false;
    }
    return activo;
}

void DecodificadorYSF::avanzarMaquina() {
    const double pasoBusca = ligero ? 2.0 : 1.0;
    const double margenSinc = 22.0 * spsNominal + 4.0;
    int guard = 0;
    while (++guard < 16) {
        if (estado_ == Estado::BUSCAR) {
            const double limite = static_cast<double>(pos_) - margenSinc - spsNominal;
            if (tScan_ < 4.0) tScan_ = 4.0;
            // No dejar tScan_ fuera de la ventana de hist_
            const double minValido = static_cast<double>(pos_) - (HCAP - 256);
            if (tScan_ < minValido) tScan_ = std::max(4.0, minValido);
            if (tScan_ >= limite) break;

            bool encontrado = false;
            while (tScan_ < limite) {
                Correl c = evaluarSinc(tScan_, spsNominal);
                if (c.r > 0.78 && c.a > 350.0 && c.a < 1800.0) {
                    spsEst_ = spsNominal;
                    double mejorT = tScan_;
                    Correl mejorC = c;
                    refinarPico(tScan_, spsNominal, 1.0, mejorT, mejorC);
                    tSync_ = mejorT;
                    corrSinc = static_cast<float>(mejorC.r);
                    a_ = mejorC.a;
                    b_ = mejorC.b;
                    desvioEstimHz = static_cast<float>(b_);
                    pasoEstimHz = static_cast<float>(a_);
                    estado_ = Estado::VERIFICAR_FICH;
                    encontrado = true;
                    break;
                }
                tScan_ += pasoBusca;
            }
            if (!encontrado) break;
        } else if (estado_ == Estado::VERIFICAR_FICH) {
            if (static_cast<double>(pos_) < tSync_ + 122.0 * spsEst_ + 4.0) break;
            procesarFich();
        } else if (estado_ == Estado::CARGA_TRAMA) {
            if (static_cast<double>(pos_) < tSync_ + 480.0 * spsEst_ + 4.0) break;
            procesarTrama();
        } else if (estado_ == Estado::SEGUIR_SINC) {
            if (static_cast<double>(pos_) < tPred_ + 24.0 * spsEst_ + 4.0) break;
            double mejorT = tPred_;
            Correl mejorC;
            if (refinarPico(tPred_, 1.8 * spsNominal, 0.5, mejorT, mejorC) && mejorC.r > 0.62) {
                const double spsMed = (mejorT - tSync_) / 480.0;
                if (std::fabs(spsMed - spsNominal) < 0.015 * spsNominal)
                    spsEst_ += 0.15 * (spsMed - spsEst_);
                tasaMedida = fs / spsEst_;
                tSync_ = mejorT;
                corrSinc = static_cast<float>(mejorC.r);
                a_ = mejorC.a;
                b_ = mejorC.b;
                desvioEstimHz = static_cast<float>(b_);
                pasoEstimHz = static_cast<float>(a_);
                estado_ = Estado::VERIFICAR_FICH;
            } else {
                perdidas_++;
                if (perdidas_ >= 3) {
                    bloqueado = false;
                    esperarFinMuestras_ = static_cast<int>(escVoz_ - lecVoz_) + static_cast<int>(0.02 * fs);
                    if (!ligero && !llamadas.empty()) llamadas.back().enCurso = false;
                    tScan_ = static_cast<double>(pos_) - margenSinc - spsNominal;
                    estado_ = Estado::BUSCAR;
                } else {
                    // Avanzar una trama en ciego manteniendo sincronismo de reloj
                    tSync_ = tPred_;
                    tPred_ += 480.0 * spsEst_;
                    // Silencio breve si no llega la trama
                    float sil[160]{};
                    for (int k = 0; k < 5; k++) empujarVoz8k(sil, 160);
                }
            }
        }
    }
}

void DecodificadorYSF::procesarFich() {
    uint8_t fichRaw[100], fichVit[100], fichBits[48];
    const float invA = static_cast<float>(1.0 / std::max(100.0, a_));
    const float bF = static_cast<float>(b_);
    for (int k = 0; k < 100; k++) {
        const float u = (muestra(tSync_ + (20 + k) * spsEst_) - bF) * invA;
        fichRaw[(k % 20) * 5 + (k / 20)] = cuantizarDibit(u);
    }
    ultimaMetVit = viterbiYSF(fichRaw, 100, fichVit);
    bool gok = true;
    int gerrs = 0;
    for (int g = 0; g < 4; g++) {
        int e1 = 0;
        if (!decodGolay24(&fichVit[24 * g], &fichBits[12 * g], e1)) gok = false;
        gerrs += e1;
    }
    ultimosErrGolay = gerrs;
    uint8_t fb[6]{};
    for (int i = 0; i < 48; i++) fb[i / 8] |= static_cast<uint8_t>(fichBits[i] << (7 - (i % 8)));
    const uint16_t rxCrc = static_cast<uint16_t>((fb[4] << 8) | fb[5]);
    fichOk_ = gok && (crc16YSF(fb, 4) == rxCrc);

    if (fichOk_) {
        const uint32_t w = (static_cast<uint32_t>(fb[0]) << 24) | (static_cast<uint32_t>(fb[1]) << 16) |
                           (static_cast<uint32_t>(fb[2]) << 8) | fb[3];
        const bool eraActivo = activo;
        fi = static_cast<int>((w >> 30) & 3);
        cs = static_cast<int>((w >> 28) & 3);
        cm = static_cast<int>((w >> 26) & 3);
        fn = static_cast<int>((w >> 19) & 7);
        ft = static_cast<int>((w >> 16) & 7);
        devEstrecha = ((w >> 14) & 1) != 0;
        voip = ((w >> 10) & 1) != 0;
        dt = static_cast<int>((w >> 8) & 3);
        sqlCode = ((w >> 7) & 1) != 0;
        dgId = static_cast<int>(w & 0x7F);
        ultimoDt_ = dt;
        perdidas_ = 0;
        esperarFinMuestras_ = 0;
        bloqueado = true;
        activo = true;
        if (!eraActivo) {
            mbe_initMbeParms(curMP_.get(), prevMP_.get(), prevMPEnh_.get());
            lecVoz_ = escVoz_ = 0;
            // 15 ms de colchón inicial para que el anillo de voz nunca quede seco entre tramas
            const size_t colchon = static_cast<size_t>(0.015 * fs);
            for (size_t i = 0; i < colchon; i++) {
                anilloVoz_[escVoz_ & AMASC] = 0.f;
                escVoz_++;
            }
        }
        estado_ = Estado::CARGA_TRAMA;
    } else {
        if (bloqueado) {
            perdidas_++;
            if (perdidas_ <= 3 && corrSinc > 0.60f) {
                tramasCRCmal++;
                estado_ = Estado::CARGA_TRAMA;
            } else {
                bloqueado = false;
                esperarFinMuestras_ = static_cast<int>(escVoz_ - lecVoz_) + static_cast<int>(0.02 * fs);
                if (!ligero && !llamadas.empty()) llamadas.back().enCurso = false;
                tScan_ = tSync_ + 20.0 * spsEst_;
                estado_ = Estado::BUSCAR;
            }
        } else {
            // Falso pico en búsqueda: no se activa AMS ni se silencia la FM analógica
            tScan_ = tSync_ + std::max(4.0, spsNominal);
            estado_ = Estado::BUSCAR;
        }
    }
}

void DecodificadorYSF::procesarTrama() {
    uint8_t dib[480];
    const float invA = static_cast<float>(1.0 / std::max(100.0, a_));
    const float bF = static_cast<float>(b_);
    double potSig = 0, potErr = 0;

    if (!ligero) {
        for (float& h : histSimbolos) h *= 0.90f;
    }
    for (int k = 0; k < 480; k++) {
        const float u = (muestra(tSync_ + k * spsEst_) - bF) * invA;
        dib[k] = cuantizarDibit(u);
        const float ideal = DIBIT_A_NIVEL[dib[k]];
        potSig += ideal * ideal;
        const float e = u - ideal;
        potErr += e * e;
        if (!ligero) {
            const float fbin = (u + 4.5f) / 9.0f * static_cast<float>(histSimbolos.size());
            const int bin = std::clamp(static_cast<int>(std::floor(fbin)), 0, static_cast<int>(histSimbolos.size()) - 1);
            histSimbolos[static_cast<size_t>(bin)] += 1.0f;
        }
    }
    const float merInst = static_cast<float>(10.0 * std::log10(potSig / (potErr + 1e-6)));
    merDB = (tramasTotal == 0) ? merInst : (0.75f * merDB + 0.25f * merInst);

    // Diagrama de ojo 4-FSK: ventanas de 2 símbolos con los instantes de muestreo en 0,5 y 1,5
    if (!ligero) {
        float traza[32];
        for (int k = 1; k + 2 < 480; k += 4) {
            const double tIni = tSync_ + (k - 0.5) * spsEst_;
            for (int j = 0; j < 32; j++) {
                const double t = tIni + (2.0 * j / 31.0) * spsEst_;
                traza[j] = (muestra(t) - bF) * invA;
            }
            ojo.trazar(traza, 32);
        }
    }

    tramasTotal++;
    if (fichOk_) tramasOK++;
    tUltimaTrama_ = tSenal_;
    vchErrTrama_ = 0;

    const int fiUse = fichOk_ ? fi : 1;
    const int dtUse = fichOk_ ? dt : ultimoDt_;
    if (fiUse == 0 || fiUse == 2) {
        decodificarCabecera(dib);
        if (fiUse == 0) vfrSubHeader_ = true;
    } else if (fiUse == 1) {
        if (dtUse == 2) decodificarVD2(dib);
        else if (dtUse == 0) decodificarVD1(dib);
        else if (dtUse == 3) decodificarVFR(dib);
        else {
            // Data-FR: silencio limpio
            float sil[160]{};
            for (int k = 0; k < 5; k++) empujarVoz8k(sil, 160);
        }
    }

    if (!ligero) {
        actualizarLlamada(fichOk_ && fi == 2);
        TramaYSF tr;
        tr.num = tramasTotal;
        tr.t = tSenal_;
        tr.fi = fiUse;
        tr.dt = dtUse;
        tr.fn = fn;
        tr.ft = ft;
        tr.dgId = dgId;
        tr.voip = voip;
        tr.crcOk = fichOk_;
        tr.corr = corrSinc;
        tr.vitMet = ultimaMetVit;
        tr.golayErr = ultimosErrGolay;
        tr.vchErr = vchErrTrama_;
        tr.origen = origen;
        tr.repetidor = !downlink.empty() ? downlink : uplink;
        tramas.push_back(std::move(tr));
        while (tramas.size() > 30) tramas.pop_front();
    }

    if (fichOk_ && fi == 2) {
        // Trama terminadora (TC): drenar el resto de voz y liberar AMS limpiamente
        bloqueado = false;
        esperarFinMuestras_ = static_cast<int>(escVoz_ - lecVoz_) + static_cast<int>(0.02 * fs);
        tScan_ = tSync_ + 470.0 * spsEst_;
        estado_ = Estado::BUSCAR;
    } else {
        tPred_ = tSync_ + 480.0 * spsEst_;
        estado_ = Estado::SEGUIR_SINC;
    }
}

void DecodificadorYSF::procesarCSD1(const uint8_t bytes[20]) {
    if (cm == 1) {
        // Modo Radio ID: [0..4] destID, [5..9] srcID, [10..19] indicativo origen (si lo manda el repetidor)
        const std::string rid = limpiarCampo(bytes + 5, 5);
        if (esIndicativoUtil(rid)) radioId = rid;
        const std::string src = limpiarCampo(bytes + 10, 10);
        if (esIndicativoUtil(src)) origen = src;
        const std::string dst = limpiarCampo(bytes, 5);
        if (esIndicativoUtil(dst)) destino = dst;
        else if (destino.empty()) destino = "ALL";
    } else {
        const std::string dst = limpiarCampo(bytes, 10);
        const std::string src = limpiarCampo(bytes + 10, 10);
        if (esIndicativoUtil(dst)) destino = dst;
        else if (destino.empty()) destino = "ALL";
        if (esIndicativoUtil(src)) origen = src;
    }
}

void DecodificadorYSF::procesarCSD2(const uint8_t bytes[20]) {
    const std::string dl = limpiarCampo(bytes, 10);
    const std::string ul = limpiarCampo(bytes + 10, 10);
    if (esIndicativoUtil(dl)) downlink = dl;
    if (esIndicativoUtil(ul)) uplink = ul;
}

void DecodificadorYSF::procesarCSD3(const uint8_t bytes[20]) {
    const std::string r1 = limpiarCampo(bytes, 5);
    const std::string r2 = limpiarCampo(bytes + 5, 5);
    const std::string r3 = limpiarCampo(bytes + 10, 5);
    const std::string r4 = limpiarCampo(bytes + 15, 5);
    if (esIndicativoUtil(r1)) rem1 = r1;
    if (esIndicativoUtil(r2)) rem2 = r2;
    if (esIndicativoUtil(r3)) rem3 = r3;
    if (esIndicativoUtil(r4)) rem4 = r4;
}

void DecodificadorYSF::decodificarCabecera(const uint8_t dib[480]) {
    const auto& tb = tablas();
    uint8_t dch1Raw[180], dch2Raw[180], bits1[180], bits2[180];
    int i1 = 0, i2 = 0;
    for (int ch = 0; ch < 5; ch++) {
        const int base = 120 + ch * 72;
        for (int k = 0; k < 36; k++) {
            const int p = i1++;
            dch1Raw[(p % 20) * 9 + (p / 20)] = dib[base + k];
        }
        for (int k = 0; k < 36; k++) {
            const int p = i2++;
            dch2Raw[(p % 20) * 9 + (p / 20)] = dib[base + 36 + k];
        }
    }
    viterbiYSF(dch1Raw, 180, bits1);
    viterbiYSF(dch2Raw, 180, bits2);
    auto extraer20 = [&](const uint8_t bits[180], uint8_t out[20]) -> bool {
        uint8_t raw[22]{};
        for (int b = 0; b < 176; b++) raw[b / 8] |= static_cast<uint8_t>(bits[b] << (7 - (b % 8)));
        const uint16_t rx = static_cast<uint16_t>((raw[20] << 8) | raw[21]);
        if (crc16YSF(raw, 20) != rx) { dchMal++; return false; }
        for (int i = 0; i < 20; i++) out[i] = raw[i] ^ tb.pnBytes[i];
        dchOK++;
        return true;
    };
    uint8_t b20[20];
    if (extraer20(bits1, b20)) procesarCSD1(b20);
    if (extraer20(bits2, b20)) procesarCSD2(b20);
}

void DecodificadorYSF::decodificarVD1(const uint8_t dib[480]) {
    const auto& tb = tablas();
    uint8_t dchRaw[180], dchBits[180];
    int idx = 0;
    for (int ch = 0; ch < 5; ch++) {
        const int base = 120 + ch * 72;
        for (int k = 0; k < 36; k++) {
            const int p = idx++;
            dchRaw[(p % 20) * 9 + (p / 20)] = dib[base + k];
        }
        // VCH(ch): 36 dibits AMBE 3600x2450
        char ambeFr[4][24]{};
        for (int k = 0; k < 36; k++) {
            const uint8_t d = dib[base + 36 + k];
            ambeFr[AMBE_RW[k]][AMBE_RX[k]] = static_cast<char>((d >> 1) & 1);
            ambeFr[AMBE_RY[k]][AMBE_RZ[k]] = static_cast<char>(d & 1);
        }
        char ambeD[49]{};
        float aout[160]{};
        int errs = 0, errs2 = 0;
        char errStr[64]{};
        mbe_processAmbe3600x2450Framef(aout, &errs, &errs2, errStr, ambeFr, ambeD,
                                       curMP_.get(), prevMP_.get(), prevMPEnh_.get(), 3);
        bloquesVoz++;
        erroresFECVoz += errs2;
        vchErrTrama_ += errs2;
        empujarVoz8k(aout, 160);
        if (!ligero) capturarMBE(errs, errs2);
    }
    if (fichOk_) {
        viterbiYSF(dchRaw, 180, dchBits);
        uint8_t raw[22]{};
        for (int b = 0; b < 176; b++) raw[b / 8] |= static_cast<uint8_t>(dchBits[b] << (7 - (b % 8)));
        if (crc16YSF(raw, 20) == static_cast<uint16_t>((raw[20] << 8) | raw[21])) {
            uint8_t dec[20];
            for (int i = 0; i < 20; i++) dec[i] = raw[i] ^ tb.pnBytes[i];
            dchOK++;
            if (fn == 0) procesarCSD1(dec);
            else if (fn == 1) procesarCSD2(dec);
            else if (fn == 2) procesarCSD3(dec);
        } else {
            dchMal++;
        }
    }
}

void DecodificadorYSF::decodificarVD2(const uint8_t dib[480]) {
    const auto& tb = tablas();
    uint8_t dchRaw[100], dchBits[100];
    int idx = 0;
    for (int ch = 0; ch < 5; ch++) {
        const int base = 120 + ch * 72;
        for (int k = 0; k < 20; k++) {
            const int p = idx++;
            dchRaw[(p % 20) * 5 + (p / 20)] = dib[base + k];
        }
        // VCH(ch): 52 dibits = 104 bits -> desentrelazado 26×4 + PN9 + mayoría 3×27 + 22 bits
        uint8_t raw[104]{};
        for (int k = 0; k < 52; k++) {
            const uint8_t d = dib[base + 20 + k];
            const int i0 = VD2_INTER[2 * k];
            const int i1 = VD2_INTER[2 * k + 1];
            raw[i0] = static_cast<uint8_t>(((d >> 1) & 1) ^ tb.pnBits[i0]);
            raw[i1] = static_cast<uint8_t>((d & 1) ^ tb.pnBits[i1]);
        }
        char ambeD[49]{};
        int triErr = 0;
        for (int b = 0; b < 27; b++) {
            const int s3 = raw[3 * b] + raw[3 * b + 1] + raw[3 * b + 2];
            ambeD[b] = (s3 > 1) ? 1 : 0;
            if (s3 == 1 || s3 == 2) triErr++;
        }
        for (int b = 0; b < 22; b++) ambeD[27 + b] = static_cast<char>(raw[81 + b]);

        float aout[160]{};
        int errs = triErr;
        int errs2 = (triErr >= 9) ? 4 : 0;   // mayoría 3× corrige 1 bit por triplete; sólo repetir si BER extremo
        char errStr[64]{};
        mbe_processAmbe2450Dataf(aout, &errs, &errs2, errStr, ambeD,
                                 curMP_.get(), prevMP_.get(), prevMPEnh_.get(), 3);
        bloquesVoz++;
        erroresFECVoz += triErr;
        vchErrTrama_ += triErr;
        empujarVoz8k(aout, 160);
        if (!ligero) capturarMBE(triErr, errs2);
    }
    if (fichOk_) {
        viterbiYSF(dchRaw, 100, dchBits);
        uint8_t raw[12]{};
        for (int b = 0; b < 96; b++) raw[b / 8] |= static_cast<uint8_t>(dchBits[b] << (7 - (b % 8)));
        if (crc16YSF(raw, 10) == static_cast<uint16_t>((raw[10] << 8) | raw[11])) {
            uint8_t dec[10];
            for (int i = 0; i < 10; i++) dec[i] = raw[i] ^ tb.pnBytes[i];
            dchOK++;
            if (fn == 0) {
                if (cm == 1) {
                    const std::string rid = limpiarCampo(dec + 5, 5);
                    if (esIndicativoUtil(rid)) radioId = rid;
                    const std::string dst = limpiarCampo(dec, 5);
                    if (esIndicativoUtil(dst)) destino = dst;
                    else if (destino.empty()) destino = "ALL";
                } else {
                    const std::string dst = limpiarCampo(dec, 10);
                    if (esIndicativoUtil(dst)) destino = dst;
                    else if (destino.empty()) destino = "ALL";
                }
            } else if (fn == 1) {
                const std::string src = limpiarCampo(dec, 10);
                if (esIndicativoUtil(src)) origen = src;
            } else if (fn == 2) {
                const std::string dl = limpiarCampo(dec, 10);
                if (esIndicativoUtil(dl)) downlink = dl;
            } else if (fn == 3) {
                const std::string ul = limpiarCampo(dec, 10);
                if (esIndicativoUtil(ul)) uplink = ul;
            } else if (fn == 4) {
                const std::string r1 = limpiarCampo(dec, 5), r2 = limpiarCampo(dec + 5, 5);
                if (esIndicativoUtil(r1)) rem1 = r1;
                if (esIndicativoUtil(r2)) rem2 = r2;
            } else if (fn == 5) {
                const std::string r3 = limpiarCampo(dec, 5), r4 = limpiarCampo(dec + 5, 5);
                if (esIndicativoUtil(r3)) rem3 = r3;
                if (esIndicativoUtil(r4)) rem4 = r4;
            }
        } else {
            dchMal++;
        }
    }
}

void DecodificadorYSF::decodificarVFR(const uint8_t dib[480]) {
    const auto& tb = tablas();
    auto procesarIMBE = [&](const uint8_t* dib72) {
        uint8_t raw[144]{};
        for (int k = 0; k < 72; k++) {
            const uint8_t d = dib72[k];
            raw[VFR_INTER[2 * k]] = static_cast<uint8_t>((d >> 1) & 1);
            raw[VFR_INTER[2 * k + 1]] = static_cast<uint8_t>(d & 1);
        }
        uint8_t imbeBits[88]{};
        int errs = decodGolay23(raw, imbeBits);
        uint32_t seed = 0;
        for (int i = 0; i < 12; i++) seed = (seed << 1) | imbeBits[i];
        uint32_t v = seed << 4;
        for (int i = 0; i < 144 - 23 - 7; i++) {
            v = ((v * 173u) + 13849u) & 0xFFFFu;
            raw[23 + i] ^= static_cast<uint8_t>(v >> 15);
        }
        errs += decodGolay23(raw + 23, imbeBits + 12);
        errs += decodGolay23(raw + 46, imbeBits + 24);
        errs += decodGolay23(raw + 69, imbeBits + 36);
        errs += decodHamming15(raw + 92, imbeBits + 48);
        errs += decodHamming15(raw + 107, imbeBits + 59);
        errs += decodHamming15(raw + 122, imbeBits + 70);
        std::memcpy(imbeBits + 81, raw + 137, 7);

        float aout[160]{};
        int e1 = errs, e2 = errs;
        char errStr[64]{};
        mbe_processImbe4400Dataf(aout, &e1, &e2, errStr, reinterpret_cast<char*>(imbeBits),
                                 curMP_.get(), prevMP_.get(), prevMPEnh_.get(), 3);
        bloquesVoz++;
        erroresFECVoz += errs;
        vchErrTrama_ += errs;
        empujarVoz8k(aout, 160);
        if (!ligero) capturarMBE(e1, e2);
    };

    if (vfrSubHeader_) {
        vfrSubHeader_ = false;
        uint8_t dchRaw[180], dchBits[180];
        for (int k = 0; k < 180; k++) dchRaw[(k % 20) * 9 + (k / 20)] = dib[120 + k];
        viterbiYSF(dchRaw, 180, dchBits);
        uint8_t raw[22]{};
        for (int b = 0; b < 176; b++) raw[b / 8] |= static_cast<uint8_t>(dchBits[b] << (7 - (b % 8)));
        if (crc16YSF(raw, 20) == static_cast<uint16_t>((raw[20] << 8) | raw[21])) {
            uint8_t dec[20];
            for (int i = 0; i < 20; i++) dec[i] = raw[i] ^ tb.pnBytes[i];
            dchOK++;
            procesarCSD3(dec);
        } else {
            dchMal++;
        }
        float sil[160]{};
        for (int k = 0; k < 3; k++) empujarVoz8k(sil, 160);
        procesarIMBE(dib + 120 + 216);
        procesarIMBE(dib + 120 + 288);
    } else {
        for (int ch = 0; ch < 5; ch++) procesarIMBE(dib + 120 + ch * 72);
    }
}

void DecodificadorYSF::actualizarLlamada(bool cerrar) {
    bool nueva = llamadas.empty() || !llamadas.back().enCurso || (tSenal_ - tUltimaTrama_) > 2.5;
    if (!nueva && !origen.empty() && !llamadas.back().origen.empty() && llamadas.back().origen != origen) {
        llamadas.back().enCurso = false;
        nueva = true;
    }
    if (nueva) {
        LlamadaYSF ll;
        ll.id = sigLlamadaId_++;
        ll.tInicio = tSenal_;
        ll.enCurso = !cerrar;
        llamadas.push_back(std::move(ll));
        while (llamadas.size() > 20) llamadas.pop_front();
    }
    LlamadaYSF& act = llamadas.back();
    act.duracion = std::max(0.1, tSenal_ - act.tInicio + 0.1);
    act.tramas++;
    if (!origen.empty()) act.origen = origen;
    if (!destino.empty()) act.destino = destino;
    if (!radioId.empty()) act.radioId = radioId;
    if (!downlink.empty()) act.downlink = downlink;
    if (!uplink.empty()) act.uplink = uplink;
    act.modo = nombreDT(dt);
    act.voip = voip;
    act.dgId = dgId;
    if (cerrar) act.enCurso = false;
}

void DecodificadorYSF::capturarMBE(int err1, int err2) {
    const mbe_parameters& mp = *curMP_;
    const int L = std::clamp(mp.L, 0, 56);
    numArmonicos = L;
    mbeErrs = err1;
    mbeErrs2 = err2;
    int sonoros = 0;
    float maxAmp = 1e-6f;
    for (int l = 1; l <= L; l++) {
        voicing[static_cast<size_t>(l - 1)] = mp.Vl[l] ? 1 : 0;
        if (mp.Vl[l]) sonoros++;
        const float a = std::fabs(mp.Ml[l]);
        if (a > maxAmp) maxAmp = a;
    }
    for (int l = 1; l <= L; l++) {
        // Compresión logarítmica en 50 dB (útil para ver formantes y envolvente espectral MBE)
        const float a = std::fabs(mp.Ml[l]);
        const float db = 20.0f * std::log10(a / maxAmp + 1e-4f);
        amplitudes[static_cast<size_t>(l - 1)] = std::clamp((db + 50.0f) / 50.0f, 0.f, 1.f);
    }
    for (int l = L; l < 56; l++) { voicing[static_cast<size_t>(l)] = 0; amplitudes[static_cast<size_t>(l)] = 0.f; }
    fraccionSonora = L > 0 ? static_cast<float>(sonoros) / static_cast<float>(L) : 0.f;
    const float f0 = (mp.w0 > 0.f) ? static_cast<float>(mp.w0 * 8000.0 / (2.0 * PI)) : 0.f;
    f0Hz = (sonoros > 0 && f0 >= 50.f && f0 <= 500.f) ? f0 : 0.f;
    histF0.meter(f0Hz);
}

void DecodificadorYSF::empujarVoz8k(const float* s160, int n) {
    // Ajuste fino de velocidad según llenado del anillo (~110 ms objetivo) para absorber deriva de reloj
    const double lleno = static_cast<double>(escVoz_ - lecVoz_);
    const double objetivo = 0.11 * fs;
    const double corr = std::clamp((lleno - objetivo) / (4.0 * fs), -0.0025, 0.0025);
    const double paso = (8000.0 / fs) * (1.0 + corr);

    for (int i = 0; i < n; i++) {
        const float y3 = s160[i];
        while (fase8k_ < 1.0) {
            const float mu = static_cast<float>(fase8k_);
            const float y0 = ult8k_[0], y1 = ult8k_[1], y2 = ult8k_[2];
            const float c0 = y1;
            const float c1 = 0.5f * (y2 - y0);
            const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            float v = ((c3 * mu + c2) * mu + c1) * mu + c0;
            lpVoz1_.procesar(&v, 1, &v);
            lpVoz2_.procesar(&v, 1, &v);
            // Escala a [-0,92, +0,92] (mbe_synthesizeSpeechf entrega pico ~1500) con limitación suave
            v = 0.92f * std::tanh((v * (1.0f / 280.0f)) / 0.92f);
            if (escVoz_ - lecVoz_ < static_cast<size_t>(ACAP - 16)) {
                anilloVoz_[escVoz_ & AMASC] = v;
                escVoz_++;
            }
            fase8k_ += paso;
        }
        fase8k_ -= 1.0;
        ult8k_[0] = ult8k_[1];
        ult8k_[1] = ult8k_[2];
        ult8k_[2] = y3;
    }
}

void DecodificadorYSF::extraerAudio(float* out, int n) {
    for (int i = 0; i < n; i++) {
        if (lecVoz_ < escVoz_) {
            ultMuestra_ = anilloVoz_[lecVoz_ & AMASC];
            lecVoz_++;
            out[i] = ultMuestra_;
        } else {
            ultMuestra_ *= 0.985f;
            out[i] = ultMuestra_;
        }
    }
}

void DecodificadorYSF::decaer() {
    if (!ligero) ojo.decaer(0.86f);
}

}  // namespace sintonia
