#include "modos.h"

#include <algorithm>
#include <cstdio>
#include <vector>

#include "util.h"

namespace sintonia {

namespace {
const char* const CARACTERES = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ##### ###############0123456789######";
constexpr double D17 = 131072.0;   // 2^17

int modulo(int a, int b) { return ((a % b) + b) % b; }
double moduloR(double a, double b) { return a - b * std::floor(a / b); }
double diferenciaAngular(double a, double b) { return std::fabs(moduloR(a - b + 180, 360) - 180); }

std::string hex6(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%06X", v);
    return b;
}
std::string squawkTexto(int s) {
    char b[16];
    std::snprintf(b, sizeof b, "%04d", s);
    return b;
}
std::string pies(int ft) { return ft == INT_MIN ? std::string("—") : std::to_string(ft) + " ft"; }

/// Velocidad en tierra (kt) del campo «movimiento» de 7 bits, cuantificado más fino a poca velocidad.
double movimiento(int mov) {
    if (mov == 1) return 0;
    if (mov >= 2 && mov <= 8) return 0.125 + (mov - 2) * 0.125;
    if (mov >= 9 && mov <= 12) return 1 + (mov - 9) * 0.25;
    if (mov >= 13 && mov <= 38) return 2 + (mov - 13) * 0.5;
    if (mov >= 39 && mov <= 93) return 15 + (mov - 39);
    if (mov >= 94 && mov <= 108) return 70 + (mov - 94) * 2;
    if (mov >= 109 && mov <= 123) return 100 + (mov - 109) * 5;
    if (mov == 124) return 175;
    return NAN;
}

/// Indicativo de 8 caracteres de 6 bits; vacío si lleva caracteres que no existen.
std::string indicativo(const MensajeModoS& m, int desde) {
    std::string s;
    for (int k = 0; k < 8; k++) {
        char c = CARACTERES[m.campo(desde + 6 * k, 6)];
        if (c == '#') return {};
        s += c;
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s;
}
}  // namespace

std::string MensajeModoS::hex() const {
    std::string s;
    char b[8];
    for (int k = 0; k < largo / 8; k++) {
        std::snprintf(b, sizeof b, "%02X", campo(8 * k, 8));
        s += b;
    }
    return s;
}

const char* MensajeModoS::nombreParidad(Paridad p) {
    switch (p) {
        case Paridad::LIMPIA: return "limpia";
        case Paridad::CORREGIDA: return "corregida";
        case Paridad::DIRECCION: return "dirección";
        case Paridad::INTERROGADOR: return "interrogador";
        default: return "mala";
    }
}

// ---------------------------------------------------------------------------------------------
// Campos de Mode S

namespace modos {

int gillham(uint32_t ac) {
    auto b = [&](int idx) { return static_cast<int>((ac >> (12 - idx)) & 1u); };
    const int c1 = b(0), a1 = b(1), c2 = b(2), a2 = b(3), c4 = b(4), a4 = b(5), b1 = b(7), d1 = b(8), b2 = b(9),
              d2 = b(10), b4 = b(11), d4 = b(12);
    // 500 ft: código Gray de D1 D2 D4 A1 A2 A4 B1 B2 B4; 100 ft: C1 C2 C4 en un Gray de 5 estados, reflejado si los
    // 500 ft son impares.
    int gris = (d1 << 8) | (d2 << 7) | (d4 << 6) | (a1 << 5) | (a2 << 4) | (a4 << 3) | (b1 << 2) | (b2 << 1) | b4;
    int n500 = gris;
    for (int g = gris >> 1; g; g >>= 1) n500 ^= g;
    int c = (c1 << 2) | (c2 << 1) | c4, n100;
    switch (c) {
        case 0b001: n100 = 1; break;
        case 0b011: n100 = 2; break;
        case 0b010: n100 = 3; break;
        case 0b110: n100 = 4; break;
        case 0b100: n100 = 5; break;
        default: return INT_MIN;
    }
    if (n500 & 1) n100 = 6 - n100;
    return n500 * 500 + n100 * 100 - 1300;
}

int altitudAC13(uint32_t ac) {
    if (ac == 0) return INT_MIN;
    if (ac & 0x40) return INT_MIN;   // M: metros, no se usa
    if (ac & 0x10) {                 // Q: de 25 en 25 pies
        int n = static_cast<int>(((ac >> 7) << 5) | (((ac >> 5) & 1u) << 4) | (ac & 0xFu));
        return n * 25 - 1000;
    }
    return gillham(ac);
}

int altitudAC12(uint32_t a) {
    if (a == 0) return INT_MIN;
    if (a & 0x10) {
        int n = static_cast<int>(((a >> 5) << 4) | (a & 0xFu));
        return n * 25 - 1000;
    }
    return gillham(((a >> 6) << 7) | (a & 0x3Fu));
}

int squawk(uint32_t id) {
    auto b = [&](int idx) { return static_cast<int>((id >> (12 - idx)) & 1u); };
    int A = 4 * b(5) + 2 * b(3) + b(1), B = 4 * b(11) + 2 * b(9) + b(7);
    int C = 4 * b(4) + 2 * b(2) + b(0), D = 4 * b(12) + 2 * b(10) + b(8);
    return A * 1000 + B * 100 + C * 10 + D;
}

int NL(double lat) {
    lat = std::fabs(lat);
    if (lat == 0) return 59;
    if (lat == 87) return 2;
    if (lat > 87) return 1;
    const double nz = 15;
    double a = 1 - std::cos(PI / (2 * nz)), c = std::cos(PI / 180 * lat);
    return static_cast<int>(std::floor(2 * PI / std::acos(1 - a / (c * c))));
}

bool cprGlobal(int latP, int lonP, int latI, int lonI, bool impar, double& lat, double& lon) {
    const double yP = latP / D17, yI = latI / D17, xP = lonP / D17, xI = lonI / D17;
    const double dP = 360.0 / 60, dI = 360.0 / 59;
    int j = static_cast<int>(std::floor(59 * yP - 60 * yI + 0.5));
    double rP = dP * (modulo(j, 60) + yP), rI = dI * (modulo(j, 59) + yI);
    if (rP >= 270) rP -= 360;
    if (rI >= 270) rI -= 360;
    if (rP < -90 || rP > 90 || rI < -90 || rI > 90) return false;
    if (NL(rP) != NL(rI)) return false;   // los dos mensajes caen en bandas de latitud distintas: esperar a otro par
    lat = impar ? rI : rP;
    int nl = NL(lat), ni = std::max(nl - (impar ? 1 : 0), 1);
    int m = static_cast<int>(std::floor(xP * (nl - 1) - xI * nl + 0.5));
    lon = (360.0 / ni) * (modulo(m, ni) + (impar ? xI : xP));
    if (lon >= 180) lon -= 360;
    return true;
}

bool cprGlobalTierra(int latP, int lonP, int latI, int lonI, bool impar, double refLat, double refLon, double& lat,
                     double& lon) {
    const double yP = latP / D17, yI = latI / D17, xP = lonP / D17, xI = lonI / D17;
    const double dP = 90.0 / 60, dI = 90.0 / 59;
    int j = static_cast<int>(std::floor(59 * yP - 60 * yI + 0.5));
    double rP = dP * (modulo(j, 60) + yP), rI = dI * (modulo(j, 59) + yI);
    double r = impar ? rI : rP;
    // en tierra la latitud sale en [0, 90): la del hemisferio sur es r − 90; gana la más cercana a la referencia
    double sur = r - 90;
    double rOtro = impar ? rP : rI;
    lat = std::fabs(r - refLat) <= std::fabs(sur - refLat) ? r : sur;
    double latOtro = lat == r ? rOtro : rOtro - 90;
    if (NL(lat) != NL(latOtro)) return false;
    int nl = NL(lat), ni = std::max(nl - (impar ? 1 : 0), 1);
    int m = static_cast<int>(std::floor(xP * (nl - 1) - xI * nl + 0.5));
    double base = (90.0 / ni) * (modulo(m, ni) + (impar ? xI : xP));
    double mejor = 1e9;
    for (int k = 0; k < 4; k++) {
        double c = moduloR(base + 90.0 * k + 180, 360) - 180;
        double d = diferenciaAngular(c, refLon);
        if (d < mejor) { mejor = d; lon = c; }
    }
    return true;
}

bool cprLocal(bool tierra, bool impar, int latC, int lonC, double refLat, double refLon, double& lat, double& lon) {
    const double ancho = tierra ? 90.0 : 360.0;
    const double dLat = ancho / (impar ? 59 : 60), y = latC / D17, x = lonC / D17;
    double j = std::floor(refLat / dLat) + std::floor(0.5 + moduloR(refLat, dLat) / dLat - y);
    lat = dLat * (j + y);
    if (lat < -90 || lat > 90) return false;
    int ni = std::max(NL(lat) - (impar ? 1 : 0), 1);
    double dLon = ancho / ni;
    double m = std::floor(refLon / dLon) + std::floor(0.5 + moduloR(refLon, dLon) / dLon - x);
    lon = dLon * (m + x);
    lon = moduloR(lon + 180, 360) - 180;
    return true;
}

double distanciaKm(double lat1, double lon1, double lat2, double lon2) {
    const double r = PI / 180;
    double a = std::sin((lat2 - lat1) * r / 2), b = std::sin((lon2 - lon1) * r / 2);
    double h = a * a + std::cos(lat1 * r) * std::cos(lat2 * r) * b * b;
    return 2 * 6371.0 * std::asin(std::min(1.0, std::sqrt(h)));
}

double machDesdeCAS(double cas, double altFt) {
    // Atmósfera tipo: troposfera hasta 11 km (−6,5 K/km) y estratosfera isoterma. La presión de impacto que da la CAS
    // a nivel del mar es la misma que mide el tubo de Pitot a esa altitud; con ella y la presión estática sale el Mach.
    double h = altFt * 0.3048;
    double p = h < 11'000 ? 101'325 * std::pow((288.15 - 0.0065 * h) / 288.15, 5.25588)
                          : 22'632 * std::exp(-(h - 11'000) / 6'341.62);
    double v = cas * 0.514444, a0 = 340.294;
    double qc = 101'325 * (std::pow(1 + 0.2 * (v / a0) * (v / a0), 3.5) - 1);
    return std::sqrt(5 * (std::pow(qc / p + 1, 2.0 / 7) - 1));
}

}  // namespace modos

// ---------------------------------------------------------------------------------------------
// Tabla de aviones

Trafico::Trafico() {}

bool Trafico::validar(MensajeModoS& m) {
    int df = static_cast<int>(m.campo(0, 5));
    if (df >= 24) df = 24;
    m.df = df;
    switch (df) {
        case 0: case 4: case 5: case 11: m.largo = 56; break;
        case 16: case 17: case 18: case 19: case 20: case 21: m.largo = 112; break;
        default: m.paridad = MensajeModoS::Paridad::MALA; malos++; return false;
    }
    m.crc = crc_.resto(m.bits, m.largo - 24);
    m.recibida = m.campo(m.largo - 24, 24);
    m.sindrome = m.crc ^ m.recibida;
    auto conocido = [&](uint32_t icao) {
        auto it = aviones.find(icao);
        return aceptarTodo || (it != aviones.end() && it->second.limpio);
    };
    if (df == 17 || df == 18 || df == 19) {
        if (m.sindrome == 0) {
            m.paridad = MensajeModoS::Paridad::LIMPIA;
            m.icao = m.campo(8, 24);
            limpios++;
            return true;
        }
        // Un bit: el síndrome dice cuál. No se tocan los del DF (cambiarían el formato entero) y sólo se acepta para
        // un avión ya conocido: con muchos preámbulos falsos por segundo, alguno cae por azar en uno de los 112
        // síndromes de la tabla.
        int b = crc_.bitErroneo(m.sindrome, 112);
        if (b < 5) { m.paridad = MensajeModoS::Paridad::MALA; malos++; return false; }
        m.bits[b] ^= 1;
        m.bitCorregido = b;
        m.icao = m.campo(8, 24);
        if (!conocido(m.icao)) {
            m.bits[b] ^= 1;
            m.bitCorregido = -1;
            m.paridad = MensajeModoS::Paridad::MALA;
            desconocidos++;
            return false;
        }
        m.crc = crc_.resto(m.bits, 88);
        m.recibida = m.campo(88, 24);
        m.paridad = MensajeModoS::Paridad::CORREGIDA;
        corregidos++;
        return true;
    }
    if (df == 11) {
        m.icao = m.campo(8, 24);
        if (m.sindrome == 0) {
            m.paridad = MensajeModoS::Paridad::LIMPIA;
            limpios++;
            return true;
        }
        if (m.sindrome < 0x80 && conocido(m.icao)) {
            m.paridad = MensajeModoS::Paridad::INTERROGADOR;
            porInterrogador++;
            return true;
        }
        m.paridad = MensajeModoS::Paridad::MALA;
        if (m.sindrome < 0x80) desconocidos++; else malos++;
        return false;
    }
    // DF0/4/5/16/20/21: el síndrome es la dirección
    m.icao = m.sindrome;
    if (!conocido(m.icao)) {
        m.paridad = MensajeModoS::Paridad::MALA;
        desconocidos++;
        return false;
    }
    m.paridad = MensajeModoS::Paridad::DIRECCION;
    porDireccion++;
    return true;
}

bool Trafico::procesar(MensajeModoS& m) {
    if (!validar(m)) return false;
    auto it = aviones.find(m.icao);
    if (it == aviones.end()) {
        Avion a;
        a.icao = m.icao;
        a.tPrimero = m.t;
        it = aviones.emplace(m.icao, a).first;
    }
    Avion& a = it->second;
    a.tUltimo = m.t;
    a.mensajes++;
    a.nivelDB = a.mensajes == 1 ? m.nivelDB : a.nivelDB + 0.2f * (m.nivelDB - a.nivelDB);
    if (m.paridad == MensajeModoS::Paridad::LIMPIA) a.limpio = true;
    decodificar(m, a);
    return true;
}

void Trafico::caducar(double t, double segundos) {
    for (auto it = aviones.begin(); it != aviones.end();) {
        if (t - it->second.tUltimo > segundos) it = aviones.erase(it);
        else ++it;
    }
}

void Trafico::decodificar(MensajeModoS& m, Avion& a) {
    auto estadoVuelo = [&](int fs) {
        // FS: 0 y 2 en vuelo, 1 y 3 en tierra; 4 y 5, alerta o SPI sin decir dónde
        if (fs <= 3) a.enTierra = (fs == 1 || fs == 3);
        if (fs == 2 || fs == 3 || fs == 4) return std::string(" · alerta (cambio de squawk)");
        if (fs == 4 || fs == 5) return std::string(" · SPI (ident)");
        return std::string();
    };
    switch (m.df) {
        case 0: case 16: {
            int alt = modos::altitudAC13(m.campo(19, 13));
            if (alt != INT_MIN) a.altitud = alt;
            a.enTierra = m.bits[5];
            m.tipo = m.df == 0 ? "DF0 ACAS corto" : "DF16 ACAS largo";
            m.descripcion = "altitud " + pies(alt) + (m.bits[5] ? " · en tierra" : "");
            break;
        }
        case 4: case 20: {
            int alt = modos::altitudAC13(m.campo(19, 13));
            if (alt != INT_MIN) a.altitud = alt;
            m.tipo = m.df == 4 ? "DF4 altitud" : "DF20 altitud";
            m.descripcion = "altitud " + pies(alt) + estadoVuelo(static_cast<int>(m.campo(5, 3)));
            if (m.df == 20) decodificarCommB(m, a);
            break;
        }
        case 5: case 21: {
            int s = modos::squawk(m.campo(19, 13));
            a.squawk = s;
            m.tipo = m.df == 5 ? "DF5 identidad" : "DF21 identidad";
            m.descripcion = "squawk " + squawkTexto(s) + estadoVuelo(static_cast<int>(m.campo(5, 3)));
            if (m.df == 21) decodificarCommB(m, a);
            break;
        }
        case 11: {
            int ca = static_cast<int>(m.campo(5, 3));
            if (ca == 4) a.enTierra = true;
            else if (ca == 5) a.enTierra = false;
            m.tipo = "DF11 llamada general";
            m.descripcion = std::string("capacidad ") + std::to_string(ca) +
                            (ca == 4 ? " (en tierra)" : ca == 5 ? " (en vuelo)" : "") +
                            (m.paridad == MensajeModoS::Paridad::INTERROGADOR
                                 ? " · interrogador " + std::to_string(m.sindrome) : std::string());
            break;
        }
        case 17: case 18: case 19: {
            if (m.df == 19 && m.campo(5, 3) != 0) { m.tipo = "DF19 militar"; m.descripcion = "formato militar"; break; }
            int cf = m.df == 18 ? static_cast<int>(m.campo(5, 3)) : 0;
            if (m.df == 18 && cf != 0 && cf != 1 && cf != 2 && cf != 6) {
                m.tipo = "DF18 CF" + std::to_string(cf);
                m.descripcion = "TIS-B o ADS-R no decodificado";
                break;
            }
            if (m.df == 17 || cf <= 1) a.adsb = true;
            decodificarME(m, a, 32);
            if (m.df == 18) m.tipo = (cf >= 2 ? "TIS-B " : "DF18 ") + m.tipo;
            break;
        }
        default: break;
    }
}

void Trafico::decodificarME(MensajeModoS& m, Avion& a, int me) {
    const int tc = static_cast<int>(m.campo(me, 5));
    auto bit = [&](int i) { return m.bits[me + i] != 0; };
    auto campo = [&](int i, int n) { return static_cast<int>(m.campo(me + i, n)); };
    if (tc >= 1 && tc <= 4) {
        std::string cs = indicativo(m, me + 8);
        a.categoria = std::string(1, static_cast<char>('E' - tc)) + std::to_string(campo(5, 3));
        if (!cs.empty()) {
            if (a.vuelo != cs && aviso) aviso("ADS-B: " + hex6(a.icao) + " es " + cs);
            a.vuelo = cs;
        }
        m.tipo = "ADS-B identificación";
        m.descripcion = "«" + cs + "» · categoría " + a.categoria;
    } else if (tc >= 5 && tc <= 8) {
        int mov = campo(5, 7);
        double gs = movimiento(mov);
        if (std::isfinite(gs)) a.gs = gs;
        if (bit(12)) a.rumbo = campo(13, 7) * 360.0 / 128;
        a.enTierra = true;
        a.tVel = m.t;
        bool impar = bit(21);
        m.tipo = "ADS-B en tierra";
        m.descripcion = std::string(impar ? "impar" : "par") + " · CPR " + std::to_string(campo(22, 17)) + ", " +
                        std::to_string(campo(39, 17)) + " · " + (std::isfinite(gs) ? num(gs, 1) + " kt" : "—");
        posicion(m, a, true, impar, campo(22, 17), campo(39, 17));
    } else if ((tc >= 9 && tc <= 18) || (tc >= 20 && tc <= 22)) {
        int alt = INT_MIN;
        if (tc <= 18) {
            alt = modos::altitudAC12(static_cast<uint32_t>(campo(8, 12)));
            if (alt != INT_MIN) a.altitud = alt;
        } else if (campo(8, 12)) {
            alt = static_cast<int>(std::lround(campo(8, 12) * 3.28084));
            a.altGNSS = alt;
        }
        a.enTierra = false;
        bool impar = bit(21);
        m.tipo = tc <= 18 ? "ADS-B posición" : "ADS-B posición GNSS";
        m.descripcion = std::string(impar ? "impar" : "par") + " · CPR " + std::to_string(campo(22, 17)) + ", " +
                        std::to_string(campo(39, 17)) + " · " + pies(alt);
        posicion(m, a, false, impar, campo(22, 17), campo(39, 17));
        if (std::isfinite(a.lat) && a.tPos == m.t) m.descripcion += " → " + num(a.lat, 4) + ", " + num(a.lon, 4) + " (" + a.tipoPos + ")";
    } else if (tc == 19) {
        int st = campo(5, 3);
        int vrc = campo(37, 9);
        double vr = vrc ? (vrc - 1) * 64.0 * (bit(36) ? -1 : 1) + 0.0 : NAN;   // + 0,0: sin «−0»
        if (st == 1 || st == 2) {
            int ew = campo(14, 10), ns = campo(25, 10);
            if (ew && ns) {
                double k = st == 2 ? 4 : 1;
                double vx = (ew - 1) * k * (bit(13) ? -1 : 1), vy = (ns - 1) * k * (bit(24) ? -1 : 1);
                a.gs = std::hypot(vx, vy);
                a.rumbo = moduloR(std::atan2(vx, vy) * 180 / PI, 360);
            }
            m.tipo = "ADS-B velocidad";
            m.descripcion = "sobre el suelo " + num(a.gs, 0) + " kt · derrota " + num(a.rumbo, 1) + "°";
        } else if (st == 3 || st == 4) {
            if (bit(13)) a.rumboMag = campo(14, 10) * 360.0 / 1024;
            int as = campo(25, 10);
            if (as) {
                double v = (as - 1) * (st == 4 ? 4.0 : 1.0);
                if (bit(24)) a.tas = v; else a.ias = v;
            }
            m.tipo = "ADS-B velocidad aérea";
            m.descripcion = std::string(bit(24) ? "TAS " : "IAS ") + (as ? num((as - 1) * (st == 4 ? 4.0 : 1.0), 0) + " kt" : "—") +
                            " · rumbo " + (bit(13) ? num(campo(14, 10) * 360.0 / 1024, 1) + "°" : "—");
        } else {
            m.tipo = "ADS-B velocidad";
            m.descripcion = "subtipo " + std::to_string(st);
        }
        if (std::isfinite(vr)) {
            a.vr = vr;
            m.descripcion += " · " + num(vr, 0) + " ft/min" + (bit(35) ? " (baro)" : " (GNSS)");
        }
        a.tVel = m.t;
    } else if (tc == 28) {
        int st = campo(5, 3);
        m.tipo = "ADS-B estado";
        if (st == 1) {
            a.emergencia = campo(8, 3);
            int s = modos::squawk(static_cast<uint32_t>(campo(11, 13)));
            if (s > 0) a.squawk = s;
            static const char* const nombres[8] = {"sin emergencia", "emergencia general", "emergencia médica",
                                                   "sin combustible", "sin comunicaciones", "interferencia ilícita",
                                                   "avión degradado", "reservado"};
            m.descripcion = std::string(nombres[a.emergencia]) + " · squawk " + squawkTexto(s);
        } else {
            m.descripcion = st == 2 ? "aviso de resolución del ACAS" : "subtipo " + std::to_string(st);
        }
    } else if (tc == 29) {
        m.tipo = "ADS-B intenciones";
        if (campo(5, 2) == 1) {
            int sa = campo(9, 11), q = campo(20, 9);
            if (sa) a.altSel = (sa - 1) * 32.0;
            if (q) a.qnh = 800 + (q - 1) * 0.8;
            if (bit(29)) a.rumboSel = campo(30, 9) * 180.0 / 256;
            m.descripcion = "altitud seleccionada " + (sa ? num((sa - 1) * 32.0, 0) + " ft" : std::string("—")) +
                            (bit(8) ? " (FMS)" : " (MCP)") + " · QNH " + (q ? num(800 + (q - 1) * 0.8, 1) + " hPa" : std::string("—")) +
                            " · rumbo sel. " + (bit(29) ? num(campo(30, 9) * 180.0 / 256, 1) + "°" : std::string("—"));
        } else {
            m.descripcion = "versión 1";
        }
    } else if (tc == 31) {
        a.versionADSB = campo(40, 3);
        m.tipo = "ADS-B estado operativo";
        m.descripcion = "versión " + std::to_string(a.versionADSB) + (campo(5, 3) == 1 ? " · en tierra" : "");
    } else {
        m.tipo = "ADS-B tipo " + std::to_string(tc);
        m.descripcion = tc == 0 ? "sin posición" : tc == 23 ? "prueba" : tc == 24 ? "estado del sistema en tierra" : "reservado";
    }
}

void Trafico::decodificarCommB(MensajeModoS& m, Avion& a) {
    auto B = [&](int i) { return m.bits[32 + i] != 0; };
    auto F = [&](int i, int n) { return static_cast<int>(m.campo(32 + i, n)); };
    if (m.campo(32, 32) == 0 && m.campo(64, 24) == 0) { m.descripcion += " · Comm-B vacío"; return; }
    commB++;
    const bool velReciente = m.t - a.tVel < 30;
    struct Candidato { const char* bds; int puntos; std::string texto; std::function<void()> aplicar; };
    std::vector<Candidato> c;

    // 2,0: identificación (empieza por 0x20 y lleva un indicativo con caracteres válidos)
    if (F(0, 8) == 0x20) {
        std::string cs = indicativo(m, 32 + 8);
        if (!cs.empty())
            c.push_back({"2,0", 2, "«" + cs + "»", [&a, cs] { if (!a.adsb || a.vuelo.empty()) a.vuelo = cs; }});
    }
    // 1,0 y 3,0: capacidad del enlace y aviso de resolución del ACAS; sólo se reconocen
    if (F(0, 8) == 0x10 && F(9, 5) == 0) c.push_back({"1,0", 1, "capacidad del enlace", [] {}});
    if (F(0, 8) == 0x30) c.push_back({"3,0", 1, "aviso de resolución del ACAS", [] {}});

    // 4,0: intención vertical. Cada bit de estado a 0 debe anular su campo; los reservados, a 0.
    {
        bool s1 = B(0), s2 = B(13), s3 = B(26), sm = B(47), ss = B(53);
        int v1 = F(1, 12), v2 = F(14, 12), v3 = F(27, 12);
        bool ok = (s1 || s2 || s3) && (s1 || !v1) && (s2 || !v2) && (s3 || !v3) && F(39, 8) == 0 &&
                  (sm || !F(48, 3)) && F(51, 2) == 0 && (ss || !F(54, 2));
        double mcp = v1 * 16.0, fms = v2 * 16.0, qnh = 800 + v3 * 0.1;
        if (ok && s1) ok = mcp > 0 && mcp <= 50'000;
        if (ok && s2) ok = fms > 0 && fms <= 50'000;
        if (ok && s3) ok = qnh >= 900 && qnh <= 1100;
        if (ok) {
            int p = 1 + (s1 && std::fmod(mcp, 100) < 32) + (s3 && std::fabs(qnh - 1013.2) < 60);
            std::string t = "altitud sel. " + (s1 ? num(mcp, 0) + " ft" : std::string("—")) + " · FMS " +
                            (s2 ? num(fms, 0) + " ft" : std::string("—")) + " · QNH " + (s3 ? num(qnh, 1) + " hPa" : std::string("—"));
            c.push_back({"4,0", p, t, [&a, s1, s2, s3, mcp, fms, qnh] {
                             if (s1) a.altSel = mcp; else if (s2) a.altSel = fms;
                             if (s3) a.qnh = qnh;
                         }});
        }
    }
    // 5,0: derrota y viraje
    {
        bool sr = B(0), st = B(11), sg = B(23), sa = B(34), sv = B(45);
        int r = F(2, 9), tr = F(13, 10), gs = F(24, 10), ra = F(36, 9), tas = F(46, 10);
        bool ok = (sr || st || sg || sv) && (sr || (!B(1) && !r)) && (st || (!B(12) && !tr)) && (sg || !gs) &&
                  (sa || (!B(35) && !ra)) && (sv || !tas);
        double alabeo = (B(1) ? r - 512 : r) * 45.0 / 256, derrota = moduloR((B(12) ? tr - 1024 : tr) * 90.0 / 512, 360);
        double vgs = gs * 2.0, vtas = tas * 2.0, giro = (B(35) ? ra - 512 : ra) * 8.0 / 256;
        if (ok && sr) ok = std::fabs(alabeo) <= 50;
        if (ok && sg) ok = vgs > 0 && vgs <= 600;
        if (ok && sv) ok = vtas > 0 && vtas <= 600;
        if (ok && sg && sv) ok = std::fabs(vgs - vtas) <= 200;
        int p = 1;
        if (ok && velReciente && std::isfinite(a.gs) && sg) {
            if (std::fabs(vgs - a.gs) <= 30) p += 2; else if (std::fabs(vgs - a.gs) > 60) ok = false;
        }
        if (ok && velReciente && std::isfinite(a.rumbo) && st) {
            double d = diferenciaAngular(derrota, a.rumbo);
            if (d <= 15) p += 2; else if (d > 45) ok = false;
        }
        if (ok) {
            std::string t = "alabeo " + (sr ? num(alabeo, 1) + "°" : std::string("—")) + " · derrota " +
                            (st ? num(derrota, 1) + "°" : std::string("—")) + " · GS " + (sg ? num(vgs, 0) + " kt" : std::string("—")) +
                            " · TAS " + (sv ? num(vtas, 0) + " kt" : std::string("—"));
            c.push_back({"5,0", p, t, [&a, sr, st, sg, sa, sv, alabeo, derrota, vgs, giro, vtas] {
                             if (sr) a.alabeo = alabeo;
                             if (st) a.derrotaB = derrota;
                             if (sg) a.gsB = vgs;
                             if (sa) a.tasaGiro = giro;
                             if (sv) a.tas = vtas;
                         }});
        }
    }
    // 6,0: rumbo y velocidad aérea
    {
        bool sh = B(0), si = B(12), sm = B(23), sb = B(34), sn = B(45);
        int h = F(2, 10), ias = F(13, 10), mach = F(24, 10), vb = F(36, 9), vi = F(47, 9);
        bool ok = (sh || si || sm) && (sh || (!B(1) && !h)) && (si || !ias) && (sm || !mach) &&
                  (sb || (!B(35) && !vb)) && (sn || (!B(46) && !vi));
        double rumbo = moduloR((B(1) ? h - 1024 : h) * 90.0 / 512, 360), vMach = mach * 2.048 / 512;
        double vrb = (B(35) ? vb - 512 : vb) * 32.0, vri = (B(46) ? vi - 512 : vi) * 32.0;
        if (ok && si) ok = ias > 0 && ias <= 500;
        if (ok && sm) ok = vMach > 0 && vMach <= 1;
        if (ok && sb) ok = std::fabs(vrb) <= 6'000;
        if (ok && sn) ok = std::fabs(vri) <= 6'000;
        int p = 1;
        if (ok && si && sm && a.altitud != INT_MIN) {
            double d = std::fabs(modos::machDesdeCAS(ias, a.altitud) - vMach);
            if (d <= 0.04) p += 2; else if (d > 0.12) ok = false;
        }
        if (ok && velReciente && std::isfinite(a.rumbo) && sh) {
            double d = diferenciaAngular(rumbo, a.rumbo);
            if (d <= 20) p += 1; else if (d > 60) ok = false;
        }
        if (ok) {
            std::string t = "rumbo " + (sh ? num(rumbo, 1) + "°" : std::string("—")) + " · IAS " +
                            (si ? std::to_string(ias) + " kt" : std::string("—")) + " · Mach " + (sm ? num(vMach, 3) : std::string("—")) +
                            " · " + (sb ? num(vrb, 0) + " ft/min" : std::string("—"));
            c.push_back({"6,0", p, t, [&a, sh, si, sm, sb, sn, rumbo, ias, vMach, vrb, vri] {
                             if (sh) a.rumboMag = rumbo;
                             if (si) a.ias = ias;
                             if (sm) a.mach = vMach;
                             if (sb) a.vrBaro = vrb;
                             if (sn) a.vrIns = vri;
                         }});
        }
    }
    if (c.empty()) { m.descripcion += " · Comm-B sin registro reconocible"; commBAmbiguos++; return; }
    std::sort(c.begin(), c.end(), [](const Candidato& x, const Candidato& y) { return x.puntos > y.puntos; });
    if (c.size() > 1 && c[0].puntos == c[1].puntos) {
        std::string l;
        for (auto& x : c) l += std::string(l.empty() ? "" : " o ") + x.bds;
        m.descripcion += " · Comm-B ambiguo (" + l + ")";
        commBAmbiguos++;
        return;
    }
    c[0].aplicar();
    a.tCommB = m.t;
    if (a.bds.find(c[0].bds) == std::string::npos) a.bds += std::string(a.bds.empty() ? "" : " ") + c[0].bds;
    m.tipo = "Comm-B " + std::string(c[0].bds);
    m.descripcion += " · BDS " + std::string(c[0].bds) + ": " + c[0].texto;
}

void Trafico::posicion(MensajeModoS& m, Avion& a, bool tierra, bool impar, int latC, int lonC) {
    Avion::CPR& f = impar ? a.impar : a.par;
    f = {latC, lonC, m.t, tierra};
    const Avion::CPR& o = impar ? a.par : a.impar;
    double lat = NAN, lon = NAN;
    std::string como;
    bool intentado = false;
    // velocidad máxima creíble (kt) para validar un salto
    const double vmax = tierra ? 100 : 1'000;
    auto salto = [&](double la, double lo) {
        double dt = std::max(0.0, m.t - a.tPos);
        return modos::distanciaKm(a.lat, a.lon, la, lo) <= vmax * 1.852 / 3600 * dt + (tierra ? 0.5 : 3);
    };
    // 1) local con la posición anterior del propio avión
    if (std::isfinite(a.lat) && m.t - a.tPos < (tierra ? 60 : 30)) {
        intentado = true;
        if (modos::cprLocal(tierra, impar, latC, lonC, a.lat, a.lon, lat, lon) && salto(lat, lon)) como = "local (avión)";
    }
    // 2) global, con el par y el impar en menos de 10 s (25 en tierra, que se mueven poco)
    if (como.empty() && o.t > -1e8 && o.sup == tierra && m.t - o.t < (tierra ? 25 : 10)) {
        intentado = true;
        int lP = impar ? o.lat : latC, nP = impar ? o.lon : lonC, lI = impar ? latC : o.lat, nI = impar ? lonC : o.lon;
        bool ok;
        if (!tierra) {
            ok = modos::cprGlobal(lP, nP, lI, nI, impar, lat, lon);
        } else {
            double rl = hayReceptor() ? refLat_ : a.lat, rn = hayReceptor() ? refLon_ : a.lon;
            ok = std::isfinite(rl) && modos::cprGlobalTierra(lP, nP, lI, nI, impar, rl, rn, lat, lon);
        }
        if (ok && hayReceptor() && modos::distanciaKm(refLat_, refLon_, lat, lon) > (tierra ? 100 : 600)) ok = false;
        if (ok) como = "global";
    }
    // 3) local con el receptor (a menos de media zona: unos 300 km en vuelo, 40 en tierra)
    if (como.empty() && hayReceptor()) {
        intentado = true;
        if (modos::cprLocal(tierra, impar, latC, lonC, refLat_, refLon_, lat, lon) &&
            modos::distanciaKm(refLat_, refLon_, lat, lon) < (tierra ? 40 : 300))
            como = "local (receptor)";
    }
    if (como.empty()) {
        if (intentado) posicionesRechazadas++;
        return;
    }
    if (como == "global") posicionesGlobales++; else posicionesLocales++;
    a.lat = lat;
    a.lon = lon;
    a.tPos = m.t;
    a.tipoPos = como;
}

void Trafico::json(EscritorJSON& j, double t) const {
    auto opt = [&](const char* k, double v, int d) { if (std::isfinite(v)) j.n(k, v, d); };
    j.clave("aviones").abrirLista();
    for (const auto& [icao, a] : aviones) {
        j.abrirObjeto().t("icao", hex6(icao)).t("vuelo", a.vuelo).t("cat", a.categoria).n("edad", t - a.tUltimo, 1)
            .i("msgs", a.mensajes).n("nivel", a.nivelDB, 1).b("adsb", a.adsb).b("tierra", a.enTierra);
        if (a.altitud != INT_MIN) j.i("alt", a.altitud);
        if (a.altGNSS != INT_MIN) j.i("altGNSS", a.altGNSS);
        if (a.squawk >= 0) j.t("squawk", squawkTexto(a.squawk));
        if (a.emergencia) j.i("emergencia", a.emergencia);
        opt("gs", a.gs, 1); opt("rumbo", a.rumbo, 1); opt("vr", a.vr, 0);
        opt("rumboMag", a.rumboMag, 1); opt("ias", a.ias, 0); opt("tas", a.tas, 0); opt("mach", a.mach, 3);
        opt("alabeo", a.alabeo, 1); opt("tasaGiro", a.tasaGiro, 2); opt("vrBaro", a.vrBaro, 0); opt("vrIns", a.vrIns, 0);
        opt("gsB", a.gsB, 0); opt("derrotaB", a.derrotaB, 1);
        opt("altSel", a.altSel, 0); opt("qnh", a.qnh, 1); opt("rumboSel", a.rumboSel, 1);
        if (!a.bds.empty()) j.t("bds", a.bds);
        if (a.versionADSB >= 0) j.i("version", a.versionADSB);
        if (std::isfinite(a.lat)) j.n("lat", a.lat, 5).n("lon", a.lon, 5).n("edadPos", t - a.tPos, 1).t("tipoPos", a.tipoPos);
        auto cpr = [&](const char* k, const Avion::CPR& c) {
            if (c.t < -1e8) return;
            j.clave(k).abrirLista().entero(c.lat).entero(c.lon).numero(t - c.t, 1).booleano(c.sup).cerrarLista();
        };
        cpr("cprPar", a.par);
        cpr("cprImpar", a.impar);
        j.cerrarObjeto();
    }
    j.cerrarLista();
}

}  // namespace sintonia
