#include "adsb.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "banda.h"
#include "json.h"

namespace sintonia {

CadenaADSB::CadenaADSB(double fsE) : fsEntrada(fsE) {
    // Por encima de 8 Msps se filtra a ±2 MHz (el lóbulo principal de un pulso de 0,5 µs) y se diezma a 6–10 Msps:
    // menos ruido en cada chip y menos trabajo. Por debajo, el filtro de banda base del HackRF ya basta.
    if (fsEntrada >= 8e6) {
        d = std::max(1, static_cast<int>(std::floor(fsEntrada / 6e6)));
        dis_ = {2.0e6, 3.5e6, fsEntrada, 40};
        filtro_ = std::make_unique<DecimadorComplejo>(d, dis_.coeficientes(), 1 << 18);
    }
    fs = fsEntrada / d;
    spc = fs * 0.5e-6;
}

void CadenaADSB::romper(bool sinAntialias, int acortar, int demas) {
    if (filtro_ && (sinAntialias != sinAA_ || acortar != acortar_)) filtro_->cambiar(dis_.coeficientes(sinAntialias, acortar));
    sinAA_ = sinAntialias;
    acortar_ = acortar;
    if (demas <= 1) demas_.reset();
    else if (!demas_ || demas_->k != demas) demas_ = std::make_unique<Submuestreo>(fs, demas, 1 << 18);
}

void CadenaADSB::procesar(const float* re, const float* im, int n) {
    const float *xr = re, *xi = im;
    int m = n;
    if (filtro_) {
        y_.asegurar(static_cast<size_t>(n / d + 64));
        m = filtro_->procesar(re, im, n, y_.re.p, y_.im.p);
        xr = y_.re.p;
        xi = y_.im.p;
    }
    if (demas_) {
        y_.asegurar(static_cast<size_t>(m + 64));
        m = demas_->procesar(xr, xi, m, y_.re.p, y_.im.p);
        xr = y_.re.p;
        xi = y_.im.p;
    }
    e_.asegurar(static_cast<size_t>(m));
    float* e = e_.p;
    for (int k = 0; k < m; k++) e[k] = xr[k] * xr[k] + xi[k] * xi[k];
    if (m > 0) {
        double s = 0;
        if (ruido_ < 0) {
            for (int k = 0; k < m; k++) s += e[k];
            ruido_ = s / m;
        } else {
            const float tope = static_cast<float>(10 * ruido_);
            for (int k = 0; k < m; k++) s += std::min(e[k], tope);
            ruido_ += 0.1 * (s / m - ruido_);
        }
        sueloDB = static_cast<float>(10 * std::log10(ruido_ + 1e-20));
        acc_.meter(e, m);
        buscar();
    }
    t_ += n / fsEntrada;
    if (t_ >= proxSegundo_) {
        proxSegundo_ = t_ + 1;
        ultimoSegundo = cuenta_;
        hPreambulos.meter(static_cast<float>(cuenta_.preambulos));
        hDF17.meter(static_cast<float>(cuenta_.df17));
        hDF11.meter(static_cast<float>(cuenta_.df11));
        hVigilancia.meter(static_cast<float>(cuenta_.vigilancia));
        hCommB.meter(static_cast<float>(cuenta_.commB));
        hMalos.meter(static_cast<float>(cuenta_.malos));
        for (float& v : histNivel) v *= 0.98f;   // el histograma olvida despacio (~50 s)
        cuenta_ = {};
        trafico.caducar(t_);
    }
}

double CadenaADSB::alineacion(double t) const {
    return chip(t, 0) + chip(t, 2) + chip(t, 7) + chip(t, 9) - chip(t, 1) - chip(t, 3) - chip(t, 8) - chip(t, 10);
}

bool CadenaADSB::preambulo(double t, double& nivel, double& snr) const {
    double E[17];
    for (int c = -1; c < 16; c++) E[c + 1] = chip(t, c);
    auto e = [&](int c) { return E[c + 1]; };
    // cada pulso, el doble que sus vecinos
    auto dobla = [&](int p, int a, int b) { return e(p) > vecino * e(a) && e(p) > vecino * e(b); };
    if (!dobla(0, -1, 1) || !dobla(2, 1, 3) || !dobla(7, 6, 8) || !dobla(9, 8, 10)) return false;
    double pulsos = (e(0) + e(2) + e(7) + e(9)) / 4;
    double callados = (e(1) + e(3) + e(4) + e(5) + e(6) + e(8) + e(10) + e(11) + e(12) + e(13) + e(14) + e(15)) / 12;
    if (pulsos < this->callados * callados) return false;
    snr = 10 * std::log10(pulsos / (ruido_ * spc + 1e-30));
    if (snr < umbralDB) return false;
    nivel = 10 * std::log10(pulsos / spc + 1e-20);
    return true;
}

void CadenaADSB::contar(const MensajeModoS& m, bool aceptado) {
    if (!aceptado) { cuenta_.malos++; return; }
    if (m.df == 17 || m.df == 18 || m.df == 19) cuenta_.df17++;
    else if (m.df == 11) cuenta_.df11++;
    else if (m.df == 20 || m.df == 21) cuenta_.commB++;
    else cuenta_.vigilancia++;
    int caja = static_cast<int>(std::floor((m.nivelDB + 60) / 2));
    if (caja >= 0 && caja < static_cast<int>(histNivel.size())) histNivel[static_cast<size_t>(caja)] += 1;
}

void CadenaADSB::buscar() {
    const long largoMax = static_cast<long>(std::ceil(244 * spc)) + 4;   // 16 chips de preámbulo, 224 de datos y margen
    const long fin = acc_.n() - largoMax;
    const float umbral = static_cast<float>(ruido_ * std::pow(10.0, umbralDB / 10));
    const long i0 = static_cast<long>(0.5 * spc), i1 = static_cast<long>(2.5 * spc), i2 = static_cast<long>(7.5 * spc),
               i3 = static_cast<long>(9.5 * spc);
    long k = std::max(pos_, static_cast<long>(std::ceil(2 * spc)) + 1);
    const float* e = acc_.datos();
    while (k < fin) {
        // compuerta barata: los centros de los cuatro pulsos por encima del ruido
        if (e[k + i0] < umbral || e[k + i1] < umbral || e[k + i2] < umbral || e[k + i3] < umbral) { k++; continue; }
        cuenta_.candidatos++;
        candidatos++;
        double mejorT = static_cast<double>(k), mejor = -1e30;
        for (int s = -4; s <= 4; s++) {
            double tt = k + s * spc / 8;
            double a = alineacion(tt);
            if (a > mejor) { mejor = a; mejorT = tt; }
        }
        double nivel = 0, snr = 0;
        if (!preambulo(mejorT, nivel, snr)) { k++; continue; }
        cuenta_.preambulos++;
        preambulos++;
        MensajeModoS m;
        float conf[112];
        for (int i = 0; i < 112; i++) {
            double a = chip(mejorT, 16 + 2 * i), b = chip(mejorT, 17 + 2 * i);
            m.bits[i] = a > b;
            conf[i] = static_cast<float>(std::fabs(a - b) / (a + b + 1e-30));
            if (i < 56 && conf[i] < 0.3f) m.dudosos++;
        }
        m.t = (static_cast<double>(base_) + mejorT) / fs;
        m.nivelDB = static_cast<float>(nivel);
        m.snrDB = static_cast<float>(snr);
        bool ok = trafico.procesar(m);
        contar(m, ok);
        if (!ok) {
            k = std::max(k + 1, static_cast<long>(mejorT + spc));   // un chip más allá: el mismo pulso no vuelve a pasar
            continue;
        }
        recientes.emplace_back(++numMensaje, m);
        while (recientes.size() > 80) recientes.pop_front();
        bool esADSB = m.df == 17 || m.df == 18;
        if (m.t - captura.t > 1.0 || (esADSB && captura.m.df != 17 && captura.m.df != 18 && m.t - captura.t > 0.3)) {
            long desde = static_cast<long>(std::floor(mejorT - 2 * spc));
            long hasta = std::min(acc_.n(), static_cast<long>(std::ceil(mejorT + (18 + 2 * m.largo) * spc)));
            captura.mag.assign(e + std::max(0L, desde), e + hasta);
            captura.inicio = mejorT - static_cast<double>(std::max(0L, desde));
            captura.m = m;
            captura.confianza.assign(conf, conf + m.largo);
            captura.numero++;
            captura.t = m.t;
        }
        k = std::max(k + 1, static_cast<long>(mejorT + (16 + 2 * m.largo) * spc));   // al final del mensaje
    }
    pos_ = std::max(k, fin);
    // se guarda lo que aún puede ser el principio de un mensaje (y un poco de antes, para la vecindad del preámbulo)
    long quitar = pos_ - static_cast<long>(4 * spc) - 8;
    if (quitar > 0) {
        acc_.descartar(quitar);
        base_ += quitar;
        pos_ -= quitar;
    }
}

// ---------------------------------------------------------------------------------------------
// Sin interfaz

namespace {
std::string leerTodo(const std::string& ruta) {
    std::ifstream f(ruta, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

void imprimirMensaje(const MensajeModoS& m) {
    char cab[96];
    std::snprintf(cab, sizeof cab, "%9.6f  DF%-2d %06X  %-28s %-12s %5.1f dB ", m.t, m.df, m.icao, m.hex().c_str(),
                  MensajeModoS::nombreParidad(m.paridad), m.snrDB);
    std::printf("%s %s · %s%s\n", cab, m.tipo.c_str(), m.descripcion.c_str(),
                m.bitCorregido >= 0 ? (" · bit " + std::to_string(m.bitCorregido) + " corregido").c_str() : "");
}

void imprimirAviones(const Trafico& tr, double t) {
    std::printf("\n%zu aviones\n", tr.aviones.size());
    for (const auto& [icao, a] : tr.aviones) {
        std::printf("  %06X %-8s %-3s msgs %4ld  alt %6s  squawk %4s  GS %5s kt  derrota %5s°  VR %6s  pos %s%s\n", icao,
                    a.vuelo.c_str(), a.categoria.c_str(), a.mensajes,
                    a.altitud == INT_MIN ? "—" : std::to_string(a.altitud).c_str(),
                    a.squawk < 0 ? "—" : std::to_string(a.squawk).c_str(), num(a.gs, 0).c_str(), num(a.rumbo, 1).c_str(),
                    num(a.vr, 0).c_str(),
                    std::isfinite(a.lat) ? (num(a.lat, 5) + ", " + num(a.lon, 5) + " (" + a.tipoPos + ")").c_str() : "—",
                    a.bds.empty() ? "" : ("  Comm-B " + a.bds).c_str());
        if (!a.bds.empty() || std::isfinite(a.ias) || std::isfinite(a.altSel))
            std::printf("         IAS %s  TAS %s  Mach %s  rumbo %s  alabeo %s  alt. sel. %s  QNH %s\n", num(a.ias, 0).c_str(),
                        num(a.tas, 0).c_str(), num(a.mach, 3).c_str(), num(a.rumboMag, 1).c_str(), num(a.alabeo, 1).c_str(),
                        num(a.altSel, 0).c_str(), num(a.qnh, 1).c_str());
    }
    (void)t;
}
}  // namespace

int analizarADSB(const std::vector<std::string>& a) {
    auto valor = [&](const char* nombre) -> const char* {
        for (size_t i = 0; i + 1 < a.size(); i++) if (a[i] == nombre) return a[i + 1].c_str();
        return nullptr;
    };
    auto hay = [&](const char* nombre) { return std::find(a.begin(), a.end(), nombre) != a.end(); };
    const char* ruta = valor("--adsb");
    if (!ruta) { std::fprintf(stderr, "falta la grabación\n"); return 1; }
    std::string r = ruta;
    std::string base = r.size() > 4 && r.compare(r.size() - 4, 4, ".cs8") == 0 ? r.substr(0, r.size() - 4) : r;
    double fs = 0;
    std::map<std::string, ValorJSON> meta;
    if (leerObjetoJSON(leerTodo(base + ".json"), meta) && meta["fs"].tipo == ValorJSON::NUMERO) fs = meta["fs"].num;
    if (valor("--fs")) fs = std::atof(valor("--fs"));
    if (fs <= 0) { std::fprintf(stderr, "falta --fs (o el .json de la grabación)\n"); return 1; }
    double segundos = valor("--segundos") ? std::atof(valor("--segundos")) : 1e9;
    FILE* f = std::fopen(ruta, "rb");
    if (!f) { std::fprintf(stderr, "no se puede abrir %s\n", ruta); return 1; }
    EtapaBanda banda(fs);
    CadenaADSB cad(fs);
    if (valor("--umbral")) cad.umbralDB = std::atof(valor("--umbral"));
    if (valor("--vecino")) cad.vecino = std::atof(valor("--vecino"));
    if (valor("--callados")) cad.callados = std::atof(valor("--callados"));
    if (const char* p = valor("--receptor")) {
        double la = 0, lo = 0;
        if (std::sscanf(p, "%lf,%lf", &la, &lo) == 2) cad.trafico.fijarReceptor(la, lo);
    }
    const bool mensajes = hay("--mensajes");
    long vistos = 0;
    std::vector<int8_t> raw(1 << 18);
    double t = 0;
    while (t < segundos) {
        size_t leidos = std::fread(raw.data(), 1, raw.size(), f);
        int n = static_cast<int>(leidos / 2);
        if (n <= 0) break;
        banda.procesar(raw.data(), n);
        cad.procesar(banda.i(), banda.q(), n);
        t += n / fs;
        if (mensajes) {
            for (const auto& [k, m] : cad.recientes) if (k > vistos) imprimirMensaje(m);
            vistos = cad.numMensaje;
        }
    }
    std::fclose(f);
    const Trafico& tr = cad.trafico;
    std::printf("\n%.2f s a %.1f Msps (trabajo a %.2f Msps, %.3f muestras por chip, ↓%d) · ruido %.1f dBFS · umbral %.0f dB\n",
                t, fs / 1e6, cad.fs / 1e6, cad.spc, cad.d, cad.sueloDB, cad.umbralDB);
    std::printf("candidatos %ld · preámbulos %ld · aceptados %ld (limpios %ld, corregidos %ld, por dirección %ld, por "
                "interrogador %ld) · malos %ld · de aviones desconocidos %ld\n",
                cad.candidatos, cad.preambulos, cad.numMensaje, tr.limpios, tr.corregidos, tr.porDireccion,
                tr.porInterrogador, tr.malos, tr.desconocidos);
    std::printf("Comm-B %ld (ambiguos o sin registro %ld) · posiciones globales %ld, locales %ld, rechazadas %ld\n", tr.commB,
                tr.commBAmbiguos, tr.posicionesGlobales, tr.posicionesLocales, tr.posicionesRechazadas);
    imprimirAviones(tr, cad.tiempo());
    return 0;
}

int decodificarModos(const std::vector<std::string>& a) {
    Trafico tr;
    tr.aceptarTodo = true;
    for (const auto& s : a) {
        if (s.size() != 14 && s.size() != 28) continue;
        MensajeModoS m;
        bool ok = true;
        for (size_t i = 0; i < s.size(); i++) {
            int v;
            char c = static_cast<char>(std::toupper(static_cast<unsigned char>(s[i])));
            if (c >= '0' && c <= '9') v = c - '0';
            else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
            else { ok = false; break; }
            for (int b = 0; b < 4; b++) m.bits[4 * i + static_cast<size_t>(b)] = static_cast<uint8_t>((v >> (3 - b)) & 1);
        }
        if (!ok) continue;
        static double t = 0;
        m.t = t += 1;
        bool acep = tr.procesar(m);
        std::printf("%s\n  DF%d · paridad %s (CRC %06X, recibida %06X, síndrome %06X)%s\n", s.c_str(), m.df,
                    MensajeModoS::nombreParidad(m.paridad), m.crc, m.recibida, m.sindrome, acep ? "" : " · RECHAZADO");
        if (acep) std::printf("  %06X · %s · %s\n", m.icao, m.tipo.c_str(), m.descripcion.c_str());
    }
    imprimirAviones(tr, 0);
    return 0;
}

}  // namespace sintonia
