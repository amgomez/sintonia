// Grabación sintética de Mode S en 1090 MHz para probar el modo ADS-B sin antena, con lo que se sabe que tiene que salir.
//   g++ -O2 -std=c++20 -o /tmp/genera_adsb pruebas/genera_adsb.cpp && /tmp/genera_adsb datos/grabaciones/adsb-sintetica 8000000 20
// Deja <base>.cs8 (int8 IQ como hackrf_transfer) y <base>.json (fs, fc = 1090 MHz). Escenario, cerca de Madrid:
//   3443C1 «IBE1234»  ADS-B completo, en vuelo (40,30, −3,40) a 450 kt rumbo 45°, FL360, squawk 7421, señal fuerte,
//                     con un bit cambiado en uno de cada siete DF17; DF11, DF4, DF5 y Comm-B 2,0, 4,0, 5,0 y 6,0.
//   4CA2B5 «RYR55AB»  ADS-B en vuelo (39,90, −3,90) a 420 kt rumbo 200°, subiendo 1500 ft/min, señal débil.
//   3C6DD7            sin ADS-B: DF11, DF4 (FL240), DF5 (squawk 1000) y Comm-B 2,0 «DLH4AB» y 6,0.
//   34520C «AEA051»   en tierra en Barajas (40,4936, −3,5668) a 10 kt rumbo 180°: necesita --receptor 40.4,-3.7.
//   Además, 300 trenes de pulsos al azar por segundo, que no deben dar ningún mensaje.
// Sin escribir ninguna ubicación real del receptor: el escenario es inventado.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

namespace {
constexpr double PI = 3.14159265358979323846;
std::mt19937 rng(12345);

struct Bits {
    std::vector<uint8_t> b;
    void poner(uint64_t v, int n) { for (int i = n - 1; i >= 0; i--) b.push_back((v >> i) & 1); }
    uint64_t leer(int desde, int n) const { uint64_t v = 0; for (int i = 0; i < n; i++) v = (v << 1) | b[desde + i]; return v; }
};

uint32_t crc(const Bits& m, int n) {
    uint32_t r = 0;
    for (int i = 0; i < n; i++) {
        uint32_t sale = (r >> 23) & 1;
        r = (r << 1) & 0xFFFFFF;
        if (sale ^ m.b[i]) r ^= 0xFFF409;
    }
    return r;
}
void cerrar(Bits& m, uint32_t mezcla) { m.poner(crc(m, static_cast<int>(m.b.size())) ^ mezcla, 24); }

int NL(double lat) {
    lat = std::fabs(lat);
    if (lat == 0) return 59;
    if (lat == 87) return 2;
    if (lat > 87) return 1;
    double a = 1 - std::cos(PI / 30), c = std::cos(PI / 180 * lat);
    return static_cast<int>(std::floor(2 * PI / std::acos(1 - a / (c * c))));
}
double mod(double a, double b) { return a - b * std::floor(a / b); }
void cpr(double lat, double lon, bool impar, bool tierra, int& yz, int& xz) {
    double ancho = tierra ? 90 : 360, dLat = ancho / (impar ? 59 : 60);
    yz = static_cast<int>(std::floor(131072 * mod(lat, dLat) / dLat + 0.5));
    double rlat = dLat * (yz / 131072.0 + std::floor(lat / dLat));
    double dLon = ancho / std::max(NL(rlat) - (impar ? 1 : 0), 1);
    xz = static_cast<int>(std::floor(131072 * mod(lon, dLon) / dLon + 0.5));
    yz &= 0x1FFFF;
    xz &= 0x1FFFF;
}
uint32_t alt12(int ft) { int n = (ft + 1000) / 25; return static_cast<uint32_t>(((n >> 4) << 5) | 0x10 | (n & 0xF)); }
uint32_t alt13(int ft) { int n = (ft + 1000) / 25; return static_cast<uint32_t>(((n >> 5) << 7) | (((n >> 4) & 1) << 5) | 0x10 | (n & 0xF)); }
uint32_t id13(int sq) {
    int A = sq / 1000 % 10, B = sq / 100 % 10, C = sq / 10 % 10, D = sq % 10;
    int idx[13] = {C & 1, A & 1, (C >> 1) & 1, (A >> 1) & 1, (C >> 2) & 1, (A >> 2) & 1, 0, B & 1, D & 1, (B >> 1) & 1, (D >> 1) & 1, (B >> 2) & 1, (D >> 2) & 1};
    uint32_t v = 0;
    for (int i = 0; i < 13; i++) v = (v << 1) | static_cast<uint32_t>(idx[i]);
    return v;
}
int car(char c) { return c == ' ' ? 32 : (c >= '0' && c <= '9') ? c : c - 'A' + 1; }
void indicativo(Bits& m, const char* s) {
    std::string t = s;
    t.resize(8, ' ');
    for (char c : t) m.poner(static_cast<uint64_t>(car(c)), 6);
}
double machDesdeCAS(double cas, double altFt) {
    double h = altFt * 0.3048;
    double p = h < 11000 ? 101325 * std::pow((288.15 - 0.0065 * h) / 288.15, 5.25588) : 22632 * std::exp(-(h - 11000) / 6341.62);
    double v = cas * 0.514444, a0 = 340.294, qc = 101325 * (std::pow(1 + 0.2 * (v / a0) * (v / a0), 3.5) - 1);
    return std::sqrt(5 * (std::pow(qc / p + 1, 2.0 / 7) - 1));
}
void signo(Bits& m, double v, int bits, double lsb) {   // signo y magnitud en complemento a dos
    long q = std::lround(v / lsb);
    m.poner(q < 0 ? 1 : 0, 1);
    m.poner(static_cast<uint64_t>(q < 0 ? q + (1L << bits) : q), bits);
}

struct Avion {
    uint32_t icao;
    const char* vuelo;
    double lat, lon, kt, rumbo, vr;
    int alt, squawk;
    double amp, df;   // amplitud (LSB) y desvío de portadora (Hz)
    bool adsb, tierra;
    double ias;
};

Bits df17(const Avion& a) { Bits m; m.poner(17, 5); m.poner(5, 3); m.poner(a.icao, 24); return m; }

struct Emision { double t; Bits m; double amp, df; };
}  // namespace

int main(int argc, char** argv) {
    std::string base = argc > 1 ? argv[1] : "adsb-sintetica";
    double fs = argc > 2 ? std::atof(argv[2]) : 8e6;
    double dur = argc > 3 ? std::atof(argv[3]) : 20;
    // quinto argumento: un factor para todas las amplitudes; sexto, «solo»: sólo el avión débil y sin basura
    double escala = argc > 4 ? std::atof(argv[4]) : 1;
    bool solo = argc > 5 && std::string(argv[5]) == "solo";
    std::vector<Avion> av = {
        {0x3443C1, "IBE1234", 40.30, -3.40, 450, 45, 0, 36000, 7421, 60, 30e3, true, false, 255},
        {0x4CA2B5, "RYR55AB", 39.90, -3.90, 420, 200, 1500, 24000, 2000, 9, -80e3, true, false, 300},
        {0x3C6DD7, "DLH4AB", 40.60, -3.20, 400, 300, 0, 24000, 1000, 20, 50e3, false, false, 280},
        {0x34520C, "AEA051", 40.4936, -3.5668, 10, 180, 0, 0, 7000, 30, -20e3, true, true, 0},
    };
    std::vector<Emision> em;
    std::uniform_real_distribution<double> U(0, 1);
    int cuentaDF17 = 0, errores = 0;
    for (auto& a : av) a.amp *= escala;
    for (size_t k = 0; k < av.size(); k++) {
        Avion a = av[k];
        if (solo && k != 1) continue;
        for (double t = 0.05 + 0.07 * k; t < dur - 0.01; t += 0.25 + 0.1 * U(rng)) {
            // posición a este instante (vuelo recto)
            double d = a.kt * 1.852 / 3600 * t / 6371 * 180 / PI;
            double lat = a.lat + d * std::cos(a.rumbo * PI / 180);
            double lon = a.lon + d * std::sin(a.rumbo * PI / 180) / std::cos(a.lat * PI / 180);
            int alt = a.alt + static_cast<int>(a.vr * t / 60 / 25) * 25;
            int fase = static_cast<int>(t / 0.25);
            Bits m;
            if (a.adsb) {
                switch (fase % 6) {
                    case 0: case 2: case 4: {   // posición, alternando par e impar
                        bool impar = (fase / 2) % 2;
                        int yz, xz;
                        cpr(lat, lon, impar, a.tierra, yz, xz);
                        m = df17(a);
                        if (a.tierra) {
                            m.poner(6, 5); m.poner(29, 7); m.poner(1, 1); m.poner(static_cast<uint64_t>(a.rumbo * 128 / 360) & 0x7F, 7);
                        } else {
                            m.poner(11, 5); m.poner(0, 2); m.poner(0, 1); m.poner(alt12(alt), 12);
                        }
                        m.poner(0, 1); m.poner(impar, 1); m.poner(static_cast<uint64_t>(yz), 17); m.poner(static_cast<uint64_t>(xz), 17);
                        break;
                    }
                    case 1: {   // velocidad
                        if (a.tierra) { m = df17(a); m.poner(4, 5); m.poner(0, 3); indicativo(m, a.vuelo); break; }
                        double vx = a.kt * std::sin(a.rumbo * PI / 180), vy = a.kt * std::cos(a.rumbo * PI / 180);
                        m = df17(a);
                        m.poner(19, 5); m.poner(1, 3); m.poner(0, 1); m.poner(0, 1); m.poner(0, 3);
                        m.poner(vx < 0, 1); m.poner(static_cast<uint64_t>(std::lround(std::fabs(vx)) + 1), 10);
                        m.poner(vy < 0, 1); m.poner(static_cast<uint64_t>(std::lround(std::fabs(vy)) + 1), 10);
                        m.poner(1, 1); m.poner(a.vr < 0, 1); m.poner(static_cast<uint64_t>(std::lround(std::fabs(a.vr) / 64) + 1), 9);
                        m.poner(0, 2); m.poner(0, 8);
                        break;
                    }
                    case 3: {   // identificación
                        m = df17(a);
                        m.poner(4, 5); m.poner(3, 3); indicativo(m, a.vuelo);
                        break;
                    }
                    default: {  // DF11 o respuestas a radar
                        if (a.tierra) { m.poner(11, 5); m.poner(4, 3); m.poner(a.icao, 24); cerrar(m, 0); break; }
                        int r = fase / 6 % 4;
                        if (r == 0) { m.poner(11, 5); m.poner(5, 3); m.poner(a.icao, 24); cerrar(m, (fase / 6) % 8 == 0 ? 3 : 0); }
                        else if (r == 1) { m.poner(4, 5); m.poner(0, 3); m.poner(0, 5); m.poner(0, 6); m.poner(alt13(alt), 13); cerrar(m, a.icao); }
                        else if (r == 2) { m.poner(5, 5); m.poner(0, 3); m.poner(0, 5); m.poner(0, 6); m.poner(id13(a.squawk), 13); cerrar(m, a.icao); }
                        else {
                            m.poner(20, 5); m.poner(0, 3); m.poner(0, 5); m.poner(0, 6); m.poner(alt13(alt), 13);
                            int bds = fase / 24 % 4;
                            if (bds == 0) { m.poner(0x20, 8); indicativo(m, a.vuelo); }
                            else if (bds == 1) { m.poner(1, 1); m.poner(38000 / 16, 12); m.poner(1, 1); m.poner(38000 / 16, 12); m.poner(1, 1); m.poner(std::lround((1013.2 - 800) / 0.1), 12); m.poner(0, 8); m.poner(0, 4); m.poner(0, 2); m.poner(0, 3); }
                            else if (bds == 2) {
                                double tas = machDesdeCAS(a.ias, alt) * 573.6;
                                m.poner(1, 1); signo(m, 1.4, 9, 45.0 / 256); m.poner(1, 1); signo(m, a.rumbo > 180 ? a.rumbo - 360 : a.rumbo, 10, 90.0 / 512);
                                m.poner(1, 1); m.poner(static_cast<uint64_t>(std::lround(a.kt / 2)), 10); m.poner(0, 11); m.poner(1, 1); m.poner(static_cast<uint64_t>(std::lround(tas / 2)), 10);
                            } else {
                                double mach = machDesdeCAS(a.ias, alt), h = a.rumbo + 3;
                                m.poner(1, 1); signo(m, h > 180 ? h - 360 : h, 10, 90.0 / 512); m.poner(1, 1); m.poner(static_cast<uint64_t>(a.ias), 10);
                                m.poner(1, 1); m.poner(static_cast<uint64_t>(std::lround(mach * 512 / 2.048)), 10);
                                m.poner(1, 1); signo(m, a.vr, 9, 32); m.poner(1, 1); signo(m, a.vr, 9, 32);
                            }
                            cerrar(m, a.icao);
                        }
                    }
                }
                if (m.b.size() == 88) {   // un DF17 sin cerrar: paridad, y uno de cada siete con un bit cambiado
                    cerrar(m, 0);
                    if (k == 0 && ++cuentaDF17 % 7 == 0) { m.b[5 + rng() % 107] ^= 1; errores++; }
                }
            } else {
                int r = fase % 4;
                if (r == 0) { m.poner(11, 5); m.poner(5, 3); m.poner(a.icao, 24); cerrar(m, 0); }
                else if (r == 1) { m.poner(4, 5); m.poner(0, 3); m.poner(0, 5); m.poner(0, 6); m.poner(alt13(alt), 13); cerrar(m, a.icao); }
                else if (r == 2) { m.poner(5, 5); m.poner(0, 3); m.poner(0, 5); m.poner(0, 6); m.poner(id13(a.squawk), 13); cerrar(m, a.icao); }
                else {
                    m.poner(20, 5); m.poner(0, 3); m.poner(0, 5); m.poner(0, 6); m.poner(alt13(alt), 13);
                    if (fase / 4 % 2 == 0) { m.poner(0x20, 8); indicativo(m, a.vuelo); }
                    else {
                        double mach = machDesdeCAS(a.ias, alt);
                        m.poner(1, 1); signo(m, -60, 10, 90.0 / 512); m.poner(1, 1); m.poner(static_cast<uint64_t>(a.ias), 10);
                        m.poner(1, 1); m.poner(static_cast<uint64_t>(std::lround(mach * 512 / 2.048)), 10);
                        m.poner(1, 1); signo(m, 0, 9, 32); m.poner(1, 1); signo(m, 0, 9, 32);
                    }
                    cerrar(m, a.icao);
                }
            }
            em.push_back({t, m, a.amp, a.df});
        }
    }
    const long n = static_cast<long>(dur * fs);
    std::vector<float> I(static_cast<size_t>(n)), Q(static_cast<size_t>(n));
    std::normal_distribution<float> G(0, 4.0f);   // ruido: 4 LSB por componente
    for (long k = 0; k < n; k++) { I[static_cast<size_t>(k)] = G(rng); Q[static_cast<size_t>(k)] = G(rng); }
    // un pulso de 0,5 µs con flancos de 50 ns, sumado con su portadora
    auto pulso = [&](double t0, double amp, double df, double fase) {
        long a = static_cast<long>(std::floor((t0 - 0.05e-6) * fs)), b = static_cast<long>(std::ceil((t0 + 0.55e-6) * fs));
        for (long k = std::max(0L, a); k < std::min(n, b); k++) {
            double t = k / fs, u = t - t0;
            double env = u < 0 ? 0 : u < 0.05e-6 ? u / 0.05e-6 : u < 0.45e-6 ? 1 : u < 0.5e-6 ? (0.5e-6 - u) / 0.05e-6 : 0;
            double ph = fase + 2 * PI * df * t;
            I[static_cast<size_t>(k)] += static_cast<float>(amp * env * std::cos(ph));
            Q[static_cast<size_t>(k)] += static_cast<float>(amp * env * std::sin(ph));
        }
    };
    for (const auto& e : em) {
        double fase = 2 * PI * U(rng);
        for (double p : {0.0, 1.0, 3.5, 4.5}) pulso(e.t + p * 1e-6, e.amp, e.df, fase);
        for (size_t i = 0; i < e.m.b.size(); i++) pulso(e.t + (8 + i + (e.m.b[i] ? 0 : 0.5)) * 1e-6, e.amp, e.df, fase);
    }
    // basura: trenes de 20 pulsos al azar (cada uno en un chip libre de 0,5 µs)
    int basura = 0;
    for (double t = 0.001; !solo && t < dur - 0.001; t += 1.0 / 300 * (0.5 + U(rng))) {
        double amp = 10 + 40 * U(rng), fase = 2 * PI * U(rng);
        for (int c = 0; c < 40; c++) if (U(rng) < 0.5) pulso(t + c * 0.5e-6, amp, 0, fase);
        basura++;
    }
    std::vector<int8_t> raw(static_cast<size_t>(2 * n));
    for (long k = 0; k < n; k++) {
        raw[static_cast<size_t>(2 * k)] = static_cast<int8_t>(std::max(-127.f, std::min(127.f, std::round(I[static_cast<size_t>(k)]))));
        raw[static_cast<size_t>(2 * k + 1)] = static_cast<int8_t>(std::max(-127.f, std::min(127.f, std::round(Q[static_cast<size_t>(k)]))));
    }
    FILE* f = std::fopen((base + ".cs8").c_str(), "wb");
    std::fwrite(raw.data(), 1, raw.size(), f);
    std::fclose(f);
    f = std::fopen((base + ".json").c_str(), "w");
    std::fprintf(f, "{\"fs\":%.0f,\"fc\":1090000000,\"frecuencia\":1090000000,\"formato\":\"int8 IQ entrelazado (hackrf_transfer)\",\"sintetica\":true}\n", fs);
    std::fclose(f);
    std::printf("%zu mensajes (%d DF17 de 3443C1 con un bit cambiado), %d trenes de basura, %.0f s a %.1f Msps\n",
                em.size(), errores, basura, dur, fs / 1e6);
}
