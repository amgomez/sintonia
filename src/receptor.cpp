#include "receptor.h"

#include <dirent.h>
#include <pthread.h>
#include <sys/stat.h>

#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <deque>
#include <fstream>
#include <sstream>

#include "descubrimiento.h"

namespace sintonia {

const std::vector<double> Receptor::muestreos = {2'400'000, 4'800'000, 8'000'000, 9'600'000, 10'000'000,
                                                 12'800'000, 16'000'000, 19'200'000, 20'000'000};

namespace {
double ahora() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string hex4(uint16_t v) {
    char b[8];
    std::snprintf(b, sizeof b, "%04X", v);
    return b;
}

std::string leerFichero(const std::string& ruta) {
    std::ifstream f(ruta, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

/// Ceros en tiradas: un 0 seguido de cuántos; cualquier otro byte, tal cual.
void rle(const std::vector<uint8_t>& px, std::string& out) {
    out.clear();
    for (size_t k = 0; k < px.size();) {
        if (px[k]) { out.push_back(static_cast<char>(px[k])); k++; continue; }
        size_t j = k;
        while (j < px.size() && !px[j] && j - k < 255) j++;
        out.push_back(0);
        out.push_back(static_cast<char>(j - k));
        k = j;
    }
}

std::string psVisible(const DecodificadorRDS& d) {
    std::string s;
    for (int k = 0; k < 8; k++) s += d.psRecibido[k] ? DecodificadorRDS::caracter(d.ps[k]) : "·";
    return s;
}

void nombrarHilo(std::thread& t, const char* nombre) { pthread_setname_np(t.native_handle(), nombre); }

/// Mensaje de un módulo: u8 5, u8 0, u16 largo del id, u32 largo del JSON, id, JSON, alineado a 4, y bloques con
/// la cabecera de siempre (u8 id, u8 tipo: 0 f32, 1 u8 con los ceros en tiradas, 2 u8; u16 ancho, u16 alto,
/// u16 0, u32 bytes), cada uno alineado a 4.
struct ConstructorModulo {
    EscritorBinario w;
    std::vector<uint8_t> px;
    std::string comprimido;
    ConstructorModulo(const std::string& id, const std::string& json) {
        w.u8(Mensaje::MODULO); w.u8(0); w.u16(static_cast<uint16_t>(id.size()));
        w.u32(static_cast<uint32_t>(json.size()));
        w.bytes(id.data(), id.size());
        w.bytes(json.data(), json.size());
        w.alinear(4);
    }
    void cabecera(uint8_t id, uint8_t tipo, int ancho, int alto, size_t bytes) {
        w.u8(id); w.u8(tipo); w.u16(static_cast<uint16_t>(ancho)); w.u16(static_cast<uint16_t>(alto)); w.u16(0);
        w.u32(static_cast<uint32_t>(bytes));
    }
    void densidad(uint8_t id, const Densidad& dz, float compresion) {
        dz.imagen(px, compresion);
        rle(px, comprimido);
        cabecera(id, 1, dz.ancho, dz.alto, comprimido.size());
        w.bytes(comprimido.data(), comprimido.size());
        w.alinear(4);
    }
    void serie(uint8_t id, const std::vector<float>& v) {
        cabecera(id, 0, static_cast<int>(v.size()), 1, v.size() * 4);
        w.bytes(v.data(), v.size() * 4);
    }
    void filas(uint8_t id, const std::vector<std::vector<float>>& f) {
        if (f.empty()) return;
        size_t n = f.size(), ancho = f[0].size();
        cabecera(id, 0, static_cast<int>(ancho), static_cast<int>(n), n * ancho * 4);
        for (auto& x : f) w.bytes(x.data(), ancho * 4);
    }
    void octetos(uint8_t id, const std::vector<uint8_t>& b) {
        cabecera(id, 2, static_cast<int>(b.size()), 1, b.size());
        w.bytes(b.data(), b.size());
        w.alinear(4);
    }
    Mensaje mensaje(const std::string& id) {
        return {Mensaje::MODULO, std::make_shared<std::string>(std::move(w.b)), false, id};
    }
};
}  // namespace

// ---------------------------------------------------------------------------------------------
// Bitácora

const char* nombreReductor(ReductorVoz r) {
    return r == ReductorVoz::Espectral ? "espectral" : r == ReductorVoz::RNNoise ? "rnnoise" : "ninguno";
}
ReductorVoz parseReductor(const std::string& t) {
    if (t == "espectral") return ReductorVoz::Espectral;
    if (t == "rnnoise") return ReductorVoz::RNNoise;
    return ReductorVoz::Ninguno;
}
const char* nombreNivelMejora(NivelMejora n) {
    return n == NivelMejora::Suave ? "suave" : n == NivelMejora::Fuerte ? "fuerte" : "medio";
}
NivelMejora parseNivelMejora(const std::string& t) {
    if (t == "suave") return NivelMejora::Suave;
    if (t == "fuerte") return NivelMejora::Fuerte;
    return NivelMejora::Medio;
}

namespace bitacora {
namespace {
std::mutex cerrojo;
FILE* fichero = nullptr;
}  // namespace

void abrir(const std::string& dir) {
    std::lock_guard<std::mutex> g(cerrojo);
    mkdir(dir.c_str(), 0755);
    std::string ruta = dir + "/bitacora.log";
    std::rename(ruta.c_str(), (dir + "/bitacora-anterior.log").c_str());
    fichero = std::fopen(ruta.c_str(), "w");
}

void escribir(const std::string& s) {
    using namespace std::chrono;
    auto t = system_clock::now();
    std::time_t tt = system_clock::to_time_t(t);
    int ms = static_cast<int>(duration_cast<milliseconds>(t.time_since_epoch()).count() % 1000);
    std::tm lt;
    localtime_r(&tt, &lt);
    char h[32];
    std::snprintf(h, sizeof h, "%02d:%02d:%02d.%03d", lt.tm_hour, lt.tm_min, lt.tm_sec, ms);
    std::lock_guard<std::mutex> g(cerrojo);
    if (!fichero) return;
    std::fprintf(fichero, "%s  %s\n", h, s.c_str());
    std::fflush(fichero);
}

void avisar(const std::string& s) {
    escribir(s);
    std::time_t tt = std::time(nullptr);
    std::tm lt;
    localtime_r(&tt, &lt);
    std::lock_guard<std::mutex> g(cerrojo);
    std::fprintf(stderr, "%02d:%02d:%02d  %s\n", lt.tm_hour, lt.tm_min, lt.tm_sec, s.c_str());
    std::fflush(stderr);
}

std::string mhz(double f) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3f MHz", f / 1e6);
    return b;
}
}  // namespace bitacora

// ---------------------------------------------------------------------------------------------
// Arranque y parada

Receptor::Receptor(std::string dirDatos, Publicador* pub) : dir_(std::move(dirDatos)), pub_(pub) {
    destinos_.anillos[0] = &anilloA_;
    destinos_.anillos[1] = &anilloB_;
    destinos_.avisos[0] = &avisoA_;
    destinos_.avisos[1] = &avisoB_;
    mkdir((dir_ + "/grabaciones").c_str(), 0755);
    cargarListas();    // antes que los ajustes: para saber si la lista elegida en cada modo existe
    cargarAjustes();
    guardarAjustes();  // con lo corregido al cargar (frecuencias fuera de banda, listas de otra modulación)
    reparto_ = std::make_unique<Reparto>(3);
}

Receptor::~Receptor() { parar(); }

void Receptor::cargarAjustes() {
    std::map<std::string, ValorJSON> o;
    if (!leerObjetoJSON(leerFichero(dir_ + "/ajustes.json"), o)) return;
    // fs y frecuencia de cada modo: las de la FM sin prefijo (como antes de haber modos)
    const char* prefijos[NMODOS] = {"", "am", "nfm", "adsb", "barrido"};
    for (int m = 0; m < NMODOS; m++) {
        std::string p = prefijos[m];
        ValorJSON& fs = o[p.empty() ? "fs" : p + "Fs"];
        ValorJSON& f = o[p.empty() ? "frecuencia" : p + "Frecuencia"];
        if (fs.tipo == ValorJSON::NUMERO) for (double v : muestreos) if (v == fs.num) ajustesModo_[m].fs = v;
        if (f.tipo == ValorJSON::NUMERO && f.num >= (m ? 1e5 : 1e6) && f.num <= 6e9 && m < 3) ajustesModo_[m].frecuencia = f.num;
        auto clave = [&](const char* k) { return p.empty() ? std::string(k) : p + static_cast<char>(std::toupper(k[0])) + (k + 1); };
        ValorJSON& lna = o[clave("lna")];
        ValorJSON& vga = o[clave("vga")];
        if (lna.tipo == ValorJSON::NUMERO && lna.num >= 0 && lna.num <= 40) ajustesModo_[m].lna = static_cast<uint32_t>(lna.num) / 8 * 8;
        if (vga.tipo == ValorJSON::NUMERO && vga.num >= 0 && vga.num <= 62) ajustesModo_[m].vga = static_cast<uint32_t>(vga.num) / 2 * 2;
        if (o[clave("amp")].tipo == ValorJSON::BOOLEANO) ajustesModo_[m].amp = o[clave("amp")].b;
        if (o[clave("auto")].tipo == ValorJSON::BOOLEANO) ajustesModo_[m].gananciaAuto = o[clave("auto")].b;
    }
    for (double v : CadenaAM::anchos) if (o["amAncho"].tipo == ValorJSON::NUMERO && v == o["amAncho"].num) labAM_.ancho = v;
    for (double v : CadenaAM::pasos) {
        if (o["amPaso"].tipo == ValorJSON::NUMERO && std::fabs(v - o["amPaso"].num) < 0.5) labAM_.paso = v;
        if (o["nfmPaso"].tipo == ValorJSON::NUMERO && std::fabs(v - o["nfmPaso"].num) < 0.5) labNFM_.paso = v;
    }
    if (o["amSincrono"].tipo == ValorJSON::BOOLEANO) labAM_.sincrono = o["amSincrono"].b;
    if (o["amSilenciador"].tipo == ValorJSON::NUMERO) labAM_.silenciador = o["amSilenciador"].num;
    else if (o["amSilenciador"].tipo == ValorJSON::NULO) labAM_.silenciador = NAN;
    for (double v : CadenaNFM::anchos) if (o["nfmAncho"].tipo == ValorJSON::NUMERO && v == o["nfmAncho"].num) labNFM_.ancho = v;
    if (o["nfmSilenciador"].tipo == ValorJSON::NUMERO) labNFM_.silenciador = o["nfmSilenciador"].num;
    else if (o["nfmSilenciador"].tipo == ValorJSON::NULO) labNFM_.silenciador = NAN;
    if (o["nfmDesenfasis"].tipo == ValorJSON::BOOLEANO) labNFM_.desenfasis = o["nfmDesenfasis"].b;
    if (o["nfmC4fm"].tipo == ValorJSON::BOOLEANO) labNFM_.c4fm = o["nfmC4fm"].b;
    if (o["mejoraReductor"].tipo == ValorJSON::TEXTO) mejora_.reductor = parseReductor(o["mejoraReductor"].txt);
    if (o["mejoraNivel"].tipo == ValorJSON::TEXTO) mejora_.nivel = parseNivelMejora(o["mejoraNivel"].txt);
    if (o["mejoraDeclicker"].tipo == ValorJSON::BOOLEANO) mejora_.declicker = o["mejoraDeclicker"].b;
    if (o["mejoraAgc"].tipo == ValorJSON::BOOLEANO) mejora_.agc = o["mejoraAgc"].b;
    if (o["canalesNFM"].tipo == ValorJSON::TEXTO) {
        std::string txt = o["canalesNFM"].txt;
        size_t pos = 0;
        while (pos < txt.size()) {
            size_t nl = txt.find('\n', pos);
            if (nl == std::string::npos) nl = txt.size();
            std::string lin = txt.substr(pos, nl - pos);
            pos = nl + 1;
            size_t t1 = lin.find('\t');
            if (t1 == std::string::npos) continue;
            size_t t2 = lin.find('\t', t1 + 1);
            std::string bid = lin.substr(0, t1);
            std::string fStr = lin.substr(t1 + 1, t2 == std::string::npos ? std::string::npos : t2 - t1 - 1);
            std::string nom = t2 == std::string::npos ? "" : lin.substr(t2 + 1);
            const Banda* b = bandaPorId(bid, "nfm");
            if (!b) continue;
            double f = std::strtod(fStr.c_str(), nullptr);
            if (f < b->desde || f > b->hasta) continue;
            if (nom.empty()) { nom = num(f / 1e6, 3); std::replace(nom.begin(), nom.end(), '.', ','); }
            canalesPropios_[bid].push_back({f, nom, "personal", true});
        }
    }
    if (o["adsbUmbral"].tipo == ValorJSON::NUMERO && o["adsbUmbral"].num >= 2 && o["adsbUmbral"].num <= 20)
        labADSB_.umbral = o["adsbUmbral"].num;
    if (o["barridoDesde"].tipo == ValorJSON::NUMERO && o["barridoHasta"].tipo == ValorJSON::NUMERO) {
        int d = static_cast<int>(std::lround(o["barridoDesde"].num)), h = static_cast<int>(std::lround(o["barridoHasta"].num));
        ajustarRango(d, h);
        labBarrido_.desde = d;
        labBarrido_.hasta = h;
    }
    for (int n : CadenaBarrido::puntos) if (o["barridoN"].tipo == ValorJSON::NUMERO && n == o["barridoN"].num) labBarrido_.nPedido = n;
    labBarrido_.n = CadenaBarrido::puntosPara(labBarrido_.desde, labBarrido_.hasta, labBarrido_.nPedido);
    if (o["amPpm"].tipo == ValorJSON::NUMERO && std::fabs(o["amPpm"].num) < 100) ppmReloj_ = o["amPpm"].num;
    if (!o["escanerListaAM"].txt.empty()) escCfg_.listaAM = o["escanerListaAM"].txt;
    if (!o["escanerListaNFM"].txt.empty()) escCfg_.listaNFM = o["escanerListaNFM"].txt;
    if (o["escanerUmbral"].tipo == ValorJSON::NUMERO) escCfg_.umbral = o["escanerUmbral"].num;
    // el modo guardado no se lee: se arranca siempre en Panorama
    for (int m = 0; m < NMODOS; m++) aBanda(m);
    if (!listaDelModo(escCfg_.listaAM, Modo::AM)) escCfg_.listaAM = ConfigEscaner{}.listaAM;
    if (!listaDelModo(escCfg_.listaNFM, Modo::NFM)) escCfg_.listaNFM = ConfigEscaner{}.listaNFM;
    tomarAjustes(ajustesModo_[static_cast<int>(modo_)]);
}

/// un modo recuerda su frecuencia sólo si cae en una de sus bandas. Si no (por ejemplo,
/// la que quedó al arrastrar la banda a un sitio sin nada, o la AM en PMR446), entra por la de su banda de serie.
bool Receptor::aBanda(int m) {
    const Modo modo = static_cast<Modo>(m);
    if (modo == Modo::BARRIDO) return false;   // no sintoniza: barre un rango
    double& f = ajustesModo_[m].frecuencia;
    if (bandaDelModo(f, nombreModo(modo))) return false;
    const std::string nombre = nombreModo(modo);
    const Banda& b = bandaDeSerie(nombre);
    bitacora::avisar(std::string(nombreVisible(modo)) + ": " + bitacora::mhz(f) + " no está en ninguna de sus bandas; entra por " +
                     b.nombre + ", en " + bitacora::mhz(b.canal));
    f = b.canal;
    return true;
}

void Receptor::ajustarRango(int& desde, int& hasta) {
    desde = std::clamp(desde, 1, 5981);
    hasta = std::clamp(hasta, desde + 1, 6001);
    // pasos enteros de 20 MHz, hacia arriba, y como mucho la ventana (30 anchos)
    int ancho = std::min(LaboratorioBarrido::VENTANA_MAX, std::max(20, (hasta - desde + 19) / 20 * 20));
    hasta = desde + ancho;
    if (hasta > 6001) { hasta = 6001; desde = std::max(1, hasta - ancho); }
    if ((hasta - desde) % 20) hasta = desde + (hasta - desde) / 20 * 20;
}

bool Receptor::listaDelModo(const std::string& nombre, Modo m) const {
    for (auto& [n, t] : planesDeSerie())
        if (n == nombre) return n.find(m == Modo::AM ? "(AM)" : "(FM estrecha)") != std::string::npos;
    for (auto& l : listas_) if (l.nombre == nombre) return true;
    return false;
}

void Receptor::guardarAjustes() {
    ajustesModo_[static_cast<int>(modo_)] = ajustesActuales();
    const AjustesModo* a = ajustesModo_;
    auto nulo = [](EscritorJSON& j, const char* k, double v) { if (std::isnan(v)) j.clave(k).nulo(); else j.n(k, v, 1); };
    EscritorJSON j;
    j.abrirObjeto().t("modo", nombreModo(modo_)).n("fs", a[0].fs, 0).n("frecuencia", a[0].frecuencia, 0)
        .n("amFs", a[1].fs, 0).n("amFrecuencia", a[1].frecuencia, 0).n("nfmFs", a[2].fs, 0)
        .n("nfmFrecuencia", a[2].frecuencia, 1).n("amAncho", labAM_.ancho, 0)
        .n("amPaso", labAM_.paso, 3).b("amSincrono", labAM_.sincrono).n("amPpm", ppmReloj_, 3)
        .n("nfmAncho", labNFM_.ancho, 0).n("nfmPaso", labNFM_.paso, 3).b("nfmDesenfasis", labNFM_.desenfasis).b("nfmC4fm", labNFM_.c4fm)
        .t("mejoraReductor", nombreReductor(mejora_.reductor)).t("mejoraNivel", nombreNivelMejora(mejora_.nivel))
        .b("mejoraDeclicker", mejora_.declicker).b("mejoraAgc", mejora_.agc)
        .t("escanerListaAM", escCfg_.listaAM).t("escanerListaNFM", escCfg_.listaNFM).n("escanerUmbral", escCfg_.umbral, 1)
        .n("adsbFs", a[3].fs, 0).n("adsbUmbral", labADSB_.umbral, 1)
        .i("barridoDesde", labBarrido_.desde).i("barridoHasta", labBarrido_.hasta).i("barridoN", labBarrido_.nPedido);
    const char* prefijos[NMODOS] = {"", "am", "nfm", "adsb", "barrido"};
    for (int m = 0; m < NMODOS; m++) {
        std::string p = prefijos[m];
        auto clave = [&](const char* k) { return p.empty() ? std::string(k) : p + static_cast<char>(std::toupper(k[0])) + (k + 1); };
        j.i(clave("lna").c_str(), a[m].lna).i(clave("vga").c_str(), a[m].vga).b(clave("amp").c_str(), a[m].amp)
            .b(clave("auto").c_str(), a[m].gananciaAuto);
    }
    nulo(j, "amSilenciador", labAM_.silenciador);
    nulo(j, "nfmSilenciador", labNFM_.silenciador);
    {
        std::string flat;
        for (const auto& [bid, vec] : canalesPropios_) {
            for (const auto& ch : vec) {
                flat += bid + "\t" + num(ch.f, 1) + "\t" + ch.nombre + "\n";
            }
        }
        j.t("canalesNFM", flat);
    }
    j.cerrarObjeto();
    std::string tmp = dir_ + "/ajustes.json.tmp";
    if (FILE* f = std::fopen(tmp.c_str(), "w")) {
        std::fputs(j.s.c_str(), f);
        std::fputc('\n', f);
        std::fclose(f);
        std::rename(tmp.c_str(), (dir_ + "/ajustes.json").c_str());
    }
}

// ---------------------------------------------------------------------------------------------
// Listas de canales: las de serie y las propias, en <datos>/listas.json como {"nombre": "texto", …}

void Receptor::cargarListas() {
    listas_.clear();
    std::map<std::string, ValorJSON> o;
    if (!leerObjetoJSON(leerFichero(dir_ + "/listas.json"), o)) return;
    for (auto& [nombre, v] : o)
        if (v.tipo == ValorJSON::TEXTO) listas_.push_back(interpretarLista(nombre, v.txt));
}

void Receptor::guardarListas() {
    EscritorJSON j;
    j.abrirObjeto();
    for (auto& l : listas_) j.t(l.nombre.c_str(), l.texto);
    j.cerrarObjeto();
    std::string tmp = dir_ + "/listas.json.tmp";
    if (FILE* f = std::fopen(tmp.c_str(), "w")) {
        std::fputs(j.s.c_str(), f);
        std::fputc('\n', f);
        std::fclose(f);
        std::rename(tmp.c_str(), (dir_ + "/listas.json").c_str());
    }
}

ListaCanales Receptor::lista(const std::string& nombre) const {
    for (auto& [n, t] : planesDeSerie())
        if (n == nombre) { ListaCanales l = interpretarLista(n, t); l.deSerie = true; return l; }
    for (auto& l : listas_) if (l.nombre == nombre) return l;
    return ListaCanales{};
}

/// Lleva la configuración del escáner al hilo A; con `arrancar`, rehace sus ventanas y lo pone en marcha.
void Receptor::aplicarEscaner(bool arrancar) {
    ConfigEscaner c;
    {
        std::lock_guard<std::mutex> g(m_);
        c = escCfg_;
    }
    ListaCanales l = lista(modo_ == Modo::AM ? c.listaAM : c.listaNFM);
    double fs = fsActual_;
    auto f = [this, c, l, arrancar, fs] {
        escaner_.umbral = c.umbral;
        if (arrancar || escaner_.canales.size() != l.canales.size()) escaner_.fijar(l.canales, fs);
        if (!c.activo) { escaner_.parar(); return; }
        if (!arrancar || escaner_.centros.empty()) return;
        escaner_.arrancar(tA_);
        // a la primera ventana, si no es la que ya se ve
        double fc;
        {
            std::lock_guard<std::mutex> g(m_);
            fc = fc_;
        }
        escaner_.ventana = 0;
        double centro = escaner_.centros[0];
        double primero = escaner_.canales.front().f;
        if (std::fabs(centro - fc) > 1 && dispositivo_) recentrar(centro, primero);
        else sintonizarCadena(primero, fc);
        std::lock_guard<std::mutex> g(m_);
        frecuencia_ = primero;
    };
    if (seguir_) enA(f);
}

std::vector<Receptor::CanalBandaInfo> Receptor::canalesEfectivos(const std::string& id) const {
    std::vector<CanalBandaInfo> out;
    if (id.empty()) return out;
    for (const auto& ch : canalesDeBanda(id)) out.push_back({ch.f, ch.nombre, ch.detalle, false});
    auto it = canalesPropios_.find(id);
    if (it != canalesPropios_.end()) {
        for (const auto& ch : it->second) out.push_back(ch);
    }
    return out;
}

int Receptor::indiceCanalEfectivo(const std::string& id, double f) const {
    if (id.empty()) return -1;
    const auto chs = canalesEfectivos(id);
    for (size_t k = 0; k < chs.size(); k++)
        if (std::fabs(chs[k].f - f) < 500) return static_cast<int>(k);
    return -1;
}

void Receptor::aplicarSondas() {
    std::vector<CanalEscaner> canales;
    bool activar;
    double umbral;
    {
        std::lock_guard<std::mutex> g(m_);
        if (modo_ == Modo::AM) {
            canales = sondasAM_;
            activar = vigilar_;
        } else {
            activar = false;
            vigilar_ = false;
        }
        umbral = escCfg_.umbral;
        sondasResumen_ = "{}";
    }
    const double fs = fsActual_;
    auto aplicar = [this, canales, activar, umbral, fs] {
        sondas_.sondas = true;
        sondas_.umbral = umbral;
        sondas_.espera = 0.35;
        bool cambiaron = canales.size() != sondas_.canales.size() ||
            !std::equal(canales.begin(), canales.end(), sondas_.canales.begin(),
                        [](auto& a, auto& b) { return a.f == b.f; });
        if (cambiaron) sondas_.fijar(canales, fs);
        if (activar && (!sondas_.activo || cambiaron)) sondas_.arrancar(tA_);
        if (!activar) sondas_.parar();
    };
    if (seguir_) enA(aplicar);
    else aplicar();
}

void Receptor::aplicarCanalesBanda(bool forzar) {
    std::string id;
    double umbral, fc, frec, ppm;
    LaboratorioNFM lab;
    bool escActivo, silencio = false, multi = false;
    std::vector<MezcladorNFM::Entrada> entradas;
    {
        std::lock_guard<std::mutex> g(m_);
        const Banda* b = modo_ == Modo::NFM ? bandaDelModo(frecuencia_, "nfm") : nullptr;
        id = b ? b->id : "";
        if (id != bandaCanalesId_) {
            bandaCanalesId_ = id;
            canalesEstado_ = {};
            canalesSilencio_ = false;
            forzar = true;
            if (!id.empty() && canalesActivos_[id].empty()) {
                const int idx = indiceCanalEfectivo(id, frecuencia_);
                if (idx >= 0) canalesActivos_[id].insert(idx);
            }
        }
        umbral = escCfg_.umbral;
        fc = fc_;
        frec = frecuencia_;
        ppm = ppmReloj_;
        lab = labNFM_;
        escActivo = escCfg_.activo;
        if (!id.empty() && !escActivo) {
            const auto chs = canalesEfectivos(id);
            const auto& act = canalesActivos_[id];
            if (act.empty()) {
                silencio = canalesSilencio_;
            } else if (act.size() == 1 && *act.begin() >= 0 && *act.begin() < static_cast<int>(chs.size()) &&
                       std::fabs(chs[*act.begin()].f - frec) < 500) {
                // Un solo canal activo y coincide con el enfocado: la cadena principal lo demodula sin coste extra.
                multi = false;
            } else {
                multi = true;
                for (int k : act)
                    if (k >= 0 && k < static_cast<int>(chs.size())) entradas.push_back({k, chs[static_cast<size_t>(k)].f});
            }
        }
    }
    std::vector<CanalEscaner> lista;
    if (!id.empty()) {
        for (const auto& ch : canalesEfectivos(id)) lista.push_back({ch.f, ch.nombre});
    }
    const double fs = fsActual_ > 0 ? fsActual_ : fs_;
    auto aplicar = [this, lista = std::move(lista), entradas = std::move(entradas),
                    umbral, fc, ppm, lab, multi, silencio, fs, forzar] {
        canales_.sondas = true;
        canales_.umbral = umbral;
        canales_.parar();
        bool cambiaron = forzar || lista.size() != canales_.canales.size() ||
            !std::equal(lista.begin(), lista.end(), canales_.canales.begin(),
                        [](auto& a, auto& b) { return a.f == b.f; });
        if (cambiaron) canales_.fijar(lista, fs);
        multiNFMActivo_ = multi && cadenaNFM_ != nullptr;
        silencioNFMActivo_ = silencio && cadenaNFM_ != nullptr;
        if (multiNFMActivo_) {
            if (!mezcladorNFM_) mezcladorNFM_ = std::make_unique<MezcladorNFM>(fs, reparto_.get());
            const float refDB = cadenaNFM_ ? cadenaNFM_->ruidoRefDB : 0.f;
            const double ppmActual = cadenaNFM_ ? cadenaNFM_->ppmReloj : ppm;
            AjustesMejora mej;
            { std::lock_guard<std::mutex> g(m_); mej = mejora_; }
            mezcladorNFM_->configurar(fc, entradas, lab.ancho, lab.silenciador, lab.desenfasis, lab.c4fm, ppmActual, refDB, mej);
        } else if (mezcladorNFM_) {
            mezcladorNFM_->configurar(fc, {}, lab.ancho, lab.silenciador, lab.desenfasis, lab.c4fm, ppm, 0.f, AjustesMejora{});
        }
    };
    if (seguir_) enA(std::move(aplicar));
    else aplicar();
}

void Receptor::usarFicheroInicial(const std::string& ruta) {
    deseada_ = Fuente::FICHERO;
    rutaFichero_ = ruta;
}

std::string Receptor::resumenAjustes() {
    std::lock_guard<std::mutex> g(m_);
    std::string s = std::string("ajustes: modo ") + nombreVisible(modo_);
    if (modo_ == Modo::BARRIDO)
        s += " · de " + std::to_string(labBarrido_.desde) + " a " + std::to_string(labBarrido_.hasta) + " MHz";
    else s += " · " + num(fs_ / 1e6, 1) + " Msps";
    if (!sinSintonia()) s += " · " + bitacora::mhz(frecuencia_);
    if (!listas_.empty()) s += " · " + std::to_string(listas_.size()) + " listas propias del escáner";
    if (deseada_ == Fuente::FICHERO) s += " · empezará con la grabación " + rutaFichero_.substr(rutaFichero_.find_last_of('/') + 1);
    return s;
}

void Receptor::hayClientes(bool si) {
    if (si && !funcionando_ && deseada_ != Fuente::PARADA) {
        bitacora::avisar(std::string("hay un navegador: se arranca la fuente, en modo ") + nombreVisible(modo_));
        panoramaPendiente_ = true;   // el barrido empieza con un mapa nuevo del espectro entero
        arrancar();
    } else if (!si && funcionando_) {
        bitacora::avisar("ningún navegador desde hace un rato: se para la fuente");
        parar();
    }
}

void Receptor::arrancar() {
    if (deseada_ == Fuente::HACKRF) arrancarHackRF();
    else if (deseada_ == Fuente::FICHERO) arrancarFichero(rutaFichero_);
}

double Receptor::centroPara(double f, double fs) const {
    // ADS-B: el HackRF centrado en 1090 MHz. La continua cae en medio del mensaje, pero la etapa de banda la quita y la
    // detección por energía no ve la fase; la imagen IQ de una señal centrada cae sobre ella misma.
    if (modo_ == Modo::ADSB) return F_ADSB;
    if (modo_ == Modo::BARRIDO) return (labBarrido_.desde + labBarrido_.hasta) * 0.5e6;   // sólo para el estado
    // centrar siempre en el punto medio de la banda correspondiente mientras la
    // frecuencia sintonizada quepa en la ventana visible (±0,5·fs). Si la banda es más ancha que la ventana y la
    // frecuencia queda fuera con la banda centrada, se centra alrededor de f sin salirse de la banda.
    const Banda* b = bandaDelModo(f, nombreModo(modo_));
    auto red = [](double x) { return std::round(std::clamp(x, 1e6, 6e9) / 100'000) * 100'000; };
    double c;
    if (b) {
        // En bandas muy estrechas (p. ej. PMR446, 200 kHz), el punto medio cae sobre los canales centrales
        // y la continua del HackRF (±25 kHz) taparía PMR 7–10; desplazarlo 200 kHz deja los 16 limpios.
        double medio = red((b->desde + b->hasta) * 0.5);
        if (b->hasta - b->desde <= 400'000 && 0.5 * fs >= 500'000) medio = red(b->desde - 100'000);
        if (std::fabs(f - medio) <= 0.5 * fs) {
            c = medio;
        } else {
            const double lo = b->desde + 0.5 * fs, hi = b->hasta - 0.5 * fs;
            c = red(lo <= hi ? std::clamp(f, lo, hi) : f);
            if (std::fabs(f - c) < 50'000) {
                double alt = red(c - 100'000);
                if (lo <= hi && alt < lo) alt = red(c + 100'000);
                c = alt;
            }
        }
    } else {
        c = red(f);
    }
    if (std::fabs(f - c) > 0.5 * fs) {
        const double lo = std::max(1e6, std::ceil((f - 0.5 * fs) / 100'000) * 100'000);
        const double hi = std::min(6e9, std::floor((f + 0.5 * fs) / 100'000) * 100'000);
        if (lo <= hi) c = std::clamp(c, lo, hi);
    }
    return c;
}

bool Receptor::hayQueRecentrar(double f, double fc, double fs) const {
    // no desplazar la ventana sola al elegir una frecuencia dentro de lo visible
    // (ni en los lados ni cerca del centro); sólo se recentra si cae fuera de la ventana [fc − fs/2, fc + fs/2].
    if (sinSintonia()) return false;
    return std::fabs(f - fc) > 0.5 * fs;
}

void Receptor::arrancarHackRF(bool conservarCentro) {
    parar();
    tArranque_ = ahora();
    auto d = std::make_unique<DispositivoHackRF>();
    double fc;
    uint32_t lna, vga;
    bool amp;
    const bool barrido = modo_ == Modo::BARRIDO;
    LaboratorioBarrido lb;
    {
        std::lock_guard<std::mutex> g(m_);
        if (conservarCentro && !sinSintonia()) {
            // Al hacer zoom (cambiar fs), se mantiene el centro actual si la emisora sigue dentro; si se sale, se
            // centra en la emisora para no perderla de vista.
            fc = std::fabs(frecuencia_ - fc_) <= 0.5 * fs_
                     ? fc_
                     : std::round(std::clamp(frecuencia_, 1e6, 6e9) / 100'000) * 100'000;
        } else {
            fc = centroPara(frecuencia_, fs_);
        }
        lna = lna_; vga = vga_; amp = amp_;
        lb = labBarrido_;
        if (barrido) fs_ = CadenaBarrido::FS;   // el barrido del firmware va siempre a 20 Msps
        // primero, el panorama: una pasada de 1 a 6001 MHz para el mapa de la barra; luego, la ventana
        enPanorama_ = barrido && panoramaPendiente_;
        if (enPanorama_) { lb.desde = 1; lb.hasta = 6001; lb.n = PANORAMA_N; }
    }
    bitacora::avisar("abriendo el HackRF…");
    try {
        d->abrir();
        bitacora::avisar("HackRF abierto" + (d->version.empty() ? std::string() : " · firmware " + d->version) + " · " +
                         num(ahora() - tArranque_, 2) + " s");
        // en el barrido, la primera frecuencia: el firmware la cambia él solo en cuanto arranca
        d->configurar(fs_, barrido ? static_cast<uint64_t>(lb.desde) * 1'000'000 + 7'500'000 : static_cast<uint64_t>(fc), lna, vga, amp);
        if (barrido)
            d->prepararBarrido(static_cast<uint16_t>(lb.desde), static_cast<uint16_t>(lb.hasta), CadenaBarrido::BYTES_BLOQUE,
                               static_cast<uint32_t>(CadenaBarrido::PASO), static_cast<uint32_t>(CadenaBarrido::DESPLAZAMIENTO));
    } catch (const ErrorRadio& e) {
        {
            std::lock_guard<std::mutex> g(m_);
            error_ = e.what();
            etiqueta_ = "Sin fuente";
        }
        bitacora::avisar(std::string("ERROR al arrancar el HackRF: ") + e.what() +
                         " (¿está enchufado? ¿lo usa otro programa, como hackrf_transfer u otra Sintonía?)");
        publicarEstado();
        return;
    }
    dispositivo_ = std::move(d);
    {
        std::lock_guard<std::mutex> g(m_);
        fsActual_ = fs_;
        fc_ = fc;
        esFichero_ = false;
    }
    if (enPanorama_)
        bitacora::avisar("barrido: primero, el mapa del espectro entero (una pasada de 1 a 6001 MHz)");
    else if (barrido)
        bitacora::avisar("HackRF configurado para barrer de " + std::to_string(lb.desde) + " a " + std::to_string(lb.hasta) +
                         " MHz (" + std::to_string((lb.hasta - lb.desde) / 10) + " sintonías por pasada, bin de " +
                         num(CadenaBarrido::FS / lb.n / 1e3, 1) + " kHz), LNA " + std::to_string(lna) + " VGA " +
                         std::to_string(vga) + " amp " + (amp ? "sí" : "no"));
    else
        bitacora::avisar("HackRF configurado: " + num(fs_ / 1e6, 1) + " Msps, centro " + bitacora::mhz(fc) +
                         (modo_ == Modo::ADSB ? std::string() : ", emisora " + bitacora::mhz(frecuencia_)) + ", LNA " +
                         std::to_string(lna) + " VGA " + std::to_string(vga) + " amp " + (amp ? "sí" : "no"));
    std::string v = dispositivo_->version;
    arrancarComun("HackRF One" + (v.empty() ? std::string() : " · firmware " + v));
    lanzarHilos();
    try {
        dispositivo_->arrancar(&destinos_);
    } catch (const ErrorRadio& e) {
        bitacora::avisar(std::string("ERROR al arrancar la recepción: ") + e.what());
        parar();
        std::lock_guard<std::mutex> g(m_);
        error_ = e.what();
        return;
    }
    {
        std::lock_guard<std::mutex> g(m_);
        funcionando_ = true;
        error_.clear();
    }
    bitacora::avisar("recibiendo · arranque en " + num(ahora() - tArranque_, 2) + " s");
    publicarEstado();
}

void Receptor::arrancarFichero(const std::string& ruta) {
    parar();
    tArranque_ = ahora();
    if (modo_ == Modo::BARRIDO) {
        {
            std::lock_guard<std::mutex> g(m_);
            error_ = "El barrido necesita el HackRF en directo: las grabaciones se abren desde los otros modos";
        }
        bitacora::avisar("ERROR: " + error_);
        publicarEstado();
        return;
    }
    std::string base = ruta.size() > 4 && ruta.compare(ruta.size() - 4, 4, ".cs8") == 0 ? ruta.substr(0, ruta.size() - 4) : ruta;
    std::map<std::string, ValorJSON> meta;
    leerObjetoJSON(leerFichero(base + ".json"), meta);
    std::string nombre = ruta.substr(ruta.find_last_of('/') + 1);
    bitacora::avisar("abriendo la grabación " + nombre + "…");
    if (meta["fs"].tipo != ValorJSON::NUMERO || meta["fc"].tipo != ValorJSON::NUMERO) {
        {
            std::lock_guard<std::mutex> g(m_);
            error_ = "Falta " + base.substr(base.find_last_of('/') + 1) + ".json con «fs» y «fc»";
        }
        bitacora::avisar("ERROR: " + error_);
        publicarEstado();
        return;
    }
    double fs = meta["fs"].num, fc = meta["fc"].num;
    try {
        fichero_ = std::make_unique<FuenteFichero>(ruta, fs, fc);
    } catch (const ErrorRadio& e) {
        {
            std::lock_guard<std::mutex> g(m_);
            error_ = e.what();
        }
        bitacora::avisar(std::string("ERROR al abrir la grabación: ") + e.what());
        publicarEstado();
        return;
    }
    {
        std::lock_guard<std::mutex> g(m_);
        if (frecuencia_ < fc - 0.40 * fs || frecuencia_ > fc + 0.40 * fs) frecuencia_ = fc - 2'000'000;
        fsActual_ = fs;
        fc_ = fc;
        esFichero_ = true;
    }
    bitacora::avisar("grabación: " + nombre + " a " + num(fs / 1e6, 1) + " Msps, centro " + bitacora::mhz(fc) +
                     (modo_ == Modo::ADSB ? std::string() : ", emisora " + bitacora::mhz(frecuencia_)));
    arrancarComun("Grabación: " + nombre);
    lanzarHilos();
    fichero_->arrancar(&destinos_);
    {
        std::lock_guard<std::mutex> g(m_);
        funcionando_ = true;
        error_.clear();
    }
    bitacora::avisar("reproduciendo la grabación · arranque en " + num(ahora() - tArranque_, 2) + " s");
    publicarEstado();
}

void Receptor::arrancarComun(const std::string& etiqueta) {
    double fs = fsActual_;
    const double t0 = ahora();
    bitacora::avisar(std::string("preparando el procesado de ") + nombreVisible(modo_) + "…");
    avisoMuestras_ = avisoPiloto_ = avisoRDS_ = avisoPortadora_ = avisoADSB_ = avisoPosicion_ = avisoBarrido_ = false;
    banda_ = std::make_unique<EtapaBanda>(fs);
    canal_.reset(); cadena_.reset(); canalFino_.reset(); cadenaAM_.reset(); cadenaNFM_.reset(); mezcladorNFM_.reset();
    cadenaADSB_.reset(); pfb_.reset(); cadenaBarrido_.reset();
    multiNFMActivo_ = false; silencioNFMActivo_ = false;
    if (modo_ == Modo::BARRIDO) {
        cadenaBarrido_ = enPanorama_ ? std::make_unique<CadenaBarrido>(1, 6001, PANORAMA_N)
                                     : std::make_unique<CadenaBarrido>(labBarrido_.desde, labBarrido_.hasta, labBarrido_.n);
    } else if (modo_ == Modo::ADSB) {
        cadenaADSB_ = std::make_unique<CadenaADSB>(fs);
        cadenaADSB_->trafico.fijarReceptor(receptorLat_, receptorLon_);
        cadenaADSB_->trafico.aviso = bitacora::escribir;
        tResumen_ = tAviones_ = tMensajes_ = tMensajesTodos_ = tTrafico_ = -1e9;
        capturaEnviada_ = mensajeEnviado_ = -1;
    } else if (modo_ == Modo::NFM) {
        canalFino_ = std::make_unique<CanalizadorFino>(fs);
        canalFino_->sintonizar(frecuencia_ - fc_);
        cadenaNFM_ = std::make_unique<CadenaNFM>(canalFino_->fs2);
        cadenaNFM_->ppmReloj = ppmReloj_;
        cadenaNFM_->sintonizada(frecuencia_, canalFino_->residuoHz());
        cadenaNFM_->alAudio = [this](const float* l, const float* r, int n) {
            if (multiNFMActivo_) return;
            if (silencioNFMActivo_) {
                ceroAudio_.asegurar(static_cast<size_t>(n));
                ceroAudio_.ceros(static_cast<size_t>(n));
                alAudio(ceroAudio_.p, ceroAudio_.p, n, cadenaNFM_->fs);
                return;
            }
            alAudio(l, r, n, cadenaNFM_->fs);
        };
    } else if (modo_ == Modo::AM) {
        canalFino_ = std::make_unique<CanalizadorFino>(fs);
        canalFino_->sintonizar(frecuencia_ - fc_);
        cadenaAM_ = std::make_unique<CadenaAM>(canalFino_->fs2);
        cadenaAM_->ppmReloj = ppmReloj_;
        cadenaAM_->sintonizada(frecuencia_, canalFino_->residuoHz());
        cadenaAM_->alAudio = [this](const float* l, const float* r, int n) { alAudio(l, r, n, cadenaAM_->fs); };
    } else {
        canal_ = std::make_unique<Canalizador>(fs);
        canal_->sintonizar(frecuencia_ - fc_);
        cadena_ = std::make_unique<CadenaEmisora>(canal_->fs2);
        cadena_->frecuencia = frecuencia_;
        cadena_->alAudio = [this](const float* l, const float* r, int n) { alAudio(l, r, n, cadena_->estereo.fsAudio); };
        cadena_->bitacora = bitacora::escribir;
        pfb_ = BancoPolifasico::admite(fs) ? std::make_unique<BancoPolifasico>(fs, reparto_.get()) : nullptr;
    }
    bandaB_ = std::make_unique<EtapaBanda>(fs, 8192, 1 << 18, 1);
    monitores_.clear();
    nivelesCanal_.clear();
    anilloA_.vaciar();
    anilloB_.vaciar();
    {
        std::lock_guard<std::mutex> g(m_);
        etiqueta_ = etiqueta;
        frontal_ = Frontal();
        emisoras_.clear();
        sueloBanda_ = 0;
        ppmConsenso_ = ppmDispersion_ = NAN;
        pfbRespuesta_ = pfb_ ? diseno::respuesta(pfb_->prototipo, fs, 400'000, 200) : std::vector<float>();
    }
    aplicarLaboratorio();
    aplicarAM();
    aplicarNFM();
    aplicarADSB();
    demas_.reset();
    aplicarRotura();
    // el escáner vuelve a empezar parado (cambia la fuente o su fs), con la lista elegida
    {
        std::lock_guard<std::mutex> g(m_);
        escResumen_ = "{}";
        escCfg_.activo = false;
        vigilar_ = false;
        canalesEstado_ = {};
    }
    escaner_.fijar(estrecho() ? lista(listaEsc()).canales : std::vector<CanalEscaner>{}, fs);
    escaner_.umbral = escCfg_.umbral;
    // portadora fija: en aviación las transmisiones son cortas y lo continuo es un ATIS; en la FM estrecha un
    // comunicado puede durar un par de minutos
    escaner_.fijo = modo_ == Modo::AM ? 30 : 120;
    escaner_.parar();
    aplicarSondas();
    aplicarCanalesBanda(true);
    tA_ = 0;
    std::string detalle;
    if (pfb_) detalle = " (banco polifásico de " + std::to_string(pfb_->m) + " canales)";
    else if (cadenaBarrido_) detalle = " (" + std::to_string(cadenaBarrido_->bins) + " bins de " + num(cadenaBarrido_->binHz / 1e3, 1) + " kHz)";
    else if (cadenaADSB_) detalle = " (" + num(cadenaADSB_->fs / 1e6, 2) + " Msps de trabajo, " + num(cadenaADSB_->spc, 2) + " muestras por chip)";
    bitacora::avisar("procesado listo en " + num(ahora() - t0, 2) + " s" + detalle);
}

void Receptor::lanzarHilos() {
    {
        std::lock_guard<std::mutex> g(cerrojoOrdenes_);
        ordenesA_.clear();
        ordenesB_.clear();
    }
    seguir_ = true;
    hiloA_ = std::thread(modo_ == Modo::BARRIDO ? &Receptor::bucleBarrido : &Receptor::bucleA, this);
    hiloB_ = std::thread(&Receptor::bucleB, this);
    nombrarHilo(hiloA_, "sintonia-A");
    nombrarHilo(hiloB_, "sintonia-B");
}

void Receptor::parar() {
    if (!funcionando_ && !dispositivo_ && !fichero_ && !hiloA_.joinable()) return;
    bitacora::avisar(dispositivo_ ? "se para el HackRF" : fichero_ ? "se para la grabación" : "se para la fuente");
    if (dispositivo_) dispositivo_->parar();
    if (fichero_) fichero_->parar();
    seguir_ = false;
    avisoA_.avisar();
    avisoB_.avisar();
    if (hiloA_.joinable()) hiloA_.join();
    if (hiloB_.joinable()) hiloB_.join();
    if (dispositivo_) dispositivo_->cerrar();
    dispositivo_.reset();
    fichero_.reset();
    if (grabacion_) {
        std::fclose(grabacion_);
        grabacion_ = nullptr;
        bitacora::avisar("grabación IQ cerrada al parar");
    }
    grabando_ = false;
    {
        std::lock_guard<std::mutex> g(m_);
        funcionando_ = false;
        vigilar_ = false;
        sondasResumen_ = "{}";
        canalesEstado_ = {};
        etiqueta_ = "Sin fuente";
        emisoras_.clear();
    }
    publicarEstado();
}

// ---------------------------------------------------------------------------------------------
// Órdenes

void Receptor::enA(std::function<void()> f) {
    if (!seguir_) return;
    {
        std::lock_guard<std::mutex> g(cerrojoOrdenes_);
        ordenesA_.push_back(std::move(f));
    }
    avisoA_.avisar();
}

void Receptor::enB(std::function<void()> f) {
    if (!seguir_) return;
    {
        std::lock_guard<std::mutex> g(cerrojoOrdenes_);
        ordenesB_.push_back(std::move(f));
    }
    avisoB_.avisar();
}

void Receptor::ejecutarOrdenes(bool a) {
    std::vector<std::function<void()>> lista;
    {
        std::lock_guard<std::mutex> g(cerrojoOrdenes_);
        lista.swap(a ? ordenesA_ : ordenesB_);
    }
    for (auto& f : lista) f();
}

void Receptor::aplicarLaboratorio() {
    Laboratorio l;
    {
        std::lock_guard<std::mutex> g(m_);
        l = lab_;
    }
    auto enCadena = [this, l] {
        if (banda_) banda_->corregirIQ = l.corregirIQ;
        if (!cadena_ || !canal_ || !banda_) return;
        cadena_->cma.activo = l.cma;
        cadena_->hayRuido = l.hayRuido;
        cadena_->snrRuido = l.ruido;
        cadena_->pll.fijarAnchoBanda(l.bnPLL);
        cadena_->rds.usarCostas = l.costas;
        cadena_->rds.usarSincronismo = l.gardner;
        cadena_->rds.usarFiltroAdaptado = l.adaptado;
        cadena_->rds.usarPiloto = l.conPiloto;
        cadena_->estereo.desenfasis = l.desenfasis;
        cadena_->estereo.forzarMono = l.mono;
        if (canal_->anchoBanda != l.anchoCanal) canal_->cambiarAnchoBanda(l.anchoCanal);
        banda_->corregirIQ = l.corregirIQ;
    };
    auto enBanda = [this, l] { if (bandaB_) bandaB_->corregirIQ = l.corregirIQ; };
    if (seguir_) { enA(enCadena); enB(enBanda); }
    else { enCadena(); enBanda(); }
}

void Receptor::aplicarAM() {
    LaboratorioAM l;
    AjustesMejora mej;
    {
        std::lock_guard<std::mutex> g(m_);
        l = labAM_;
        mej = mejora_;
    }
    auto f = [this, l, mej] {
        if (!cadenaAM_) return;
        if (cadenaAM_->ancho != l.ancho) cadenaAM_->fijarAncho(l.ancho);
        cadenaAM_->sincrono = l.sincrono;
        cadenaAM_->silenciador.umbralDB = l.silenciador;
        if (cadenaAM_->pll.anchoBanda != l.bn) cadenaAM_->pll.fijarAnchoBanda(l.bn);
        cadenaAM_->mejora.configurar(mej);
    };
    if (seguir_) enA(f);
    else f();
}

void Receptor::aplicarNFM() {
    LaboratorioNFM l;
    AjustesMejora mej;
    {
        std::lock_guard<std::mutex> g(m_);
        l = labNFM_;
        mej = mejora_;
    }
    auto f = [this, l, mej] {
        if (!cadenaNFM_) return;
        if (cadenaNFM_->ancho != l.ancho) cadenaNFM_->fijarAncho(l.ancho);
        cadenaNFM_->silenciador.umbralDB = l.silenciador;
        cadenaNFM_->desenfasis = l.desenfasis;
        cadenaNFM_->c4fm = l.c4fm;
        cadenaNFM_->mejora.configurar(mej);
        if (mezcladorNFM_) mezcladorNFM_->aplicarAjustes(l.ancho, l.silenciador, l.desenfasis, l.c4fm, cadenaNFM_->ppmReloj, mej);
    };
    if (seguir_) enA(f);
    else f();
}

void Receptor::aplicarMejora() {
    AjustesMejora mej;
    LaboratorioNFM l;
    {
        std::lock_guard<std::mutex> g(m_);
        mej = mejora_;
        l = labNFM_;
    }
    auto f = [this, mej, l] {
        if (cadenaAM_) cadenaAM_->mejora.configurar(mej);
        if (cadenaNFM_) {
            cadenaNFM_->mejora.configurar(mej);
            if (mezcladorNFM_) mezcladorNFM_->aplicarAjustes(l.ancho, l.silenciador, l.desenfasis, l.c4fm, cadenaNFM_->ppmReloj, mej);
        }
    };
    if (seguir_) enA(f);
    else f();
}

void Receptor::aplicarADSB() {
    LaboratorioADSB l;
    {
        std::lock_guard<std::mutex> g(m_);
        l = labADSB_;
    }
    auto f = [this, l] {
        if (cadenaADSB_) cadenaADSB_->umbralDB = l.umbral;
    };
    if (seguir_) enA(f);
    else f();
}

void Receptor::aplicarRotura() {
    Rotura r;
    {
        std::lock_guard<std::mutex> g(m_);
        r = rotura_;
    }
    auto f = [this, r] {
        if (banda_) banda_->bitsADC = r.bits;
        if (cadenaBarrido_) cadenaBarrido_->bitsADC = r.bits;
        for (int e = 1; e <= 2; e++) {
            if (canal_) canal_->romper(e, r.sinAntialias[e], r.acortar[e]);
            if (canalFino_) canalFino_->romper(e, r.sinAntialias[e], r.acortar[e]);
        }
        if (cadenaADSB_) cadenaADSB_->romper(r.sinAntialias[1], r.acortar[1], r.demas);
        const double fs2 = canal_ ? canal_->fs2 : canalFino_ ? canalFino_->fs2 : 0;
        if (r.demas <= 1 || fs2 <= 0) demas_.reset();
        else if (!demas_ || demas_->k != r.demas || demas_->fs != fs2) demas_ = std::make_unique<Submuestreo>(fs2, r.demas);
    };
    if (seguir_) enA(f);
    else f();
}

void Receptor::cambiarModo(Modo m) {
    if (m == modo_) return;
    bool estaba = funcionando_;
    bitacora::avisar(std::string("modo ") + nombreVisible(modo_) + " → " + nombreVisible(m) + ": se para la fuente y se vuelve a arrancar");
    parar();
    {
        std::lock_guard<std::mutex> g(m_);
        ajustesModo_[static_cast<int>(modo_)] = ajustesActuales();
        modo_ = m;
        aBanda(static_cast<int>(m));
        tomarAjustes(ajustesModo_[static_cast<int>(m)]);
        escCfg_.activo = false;
        vigilar_ = false;
        bandaCanalesId_.clear();
        canalesSilencio_ = false;
        sondasResumen_ = "{}";
        canalesEstado_ = {};
        rotura_ = Rotura();   // lo roto vuelve a lo normal al cambiar de modo
        if (m == Modo::BARRIDO) panoramaPendiente_ = true;
    }
    guardarAjustes();
    if (estaba || (deseada_ != Fuente::PARADA && pub_ && pub_->clientes() > 0)) arrancar();
}

void Receptor::orden(const std::map<std::string, ValorJSON>& o) {
    auto valor = [&](const char* k) -> const ValorJSON& {
        static const ValorJSON nada;
        auto it = o.find(k);
        return it == o.end() ? nada : it->second;
    };
    const std::string c = valor("c").txt;
    const ValorJSON& v = valor("v");
    auto conmutar = [&](bool Laboratorio::*campo) {
        if (v.tipo != ValorJSON::BOOLEANO) return;
        { std::lock_guard<std::mutex> g(m_); lab_.*campo = v.b; }
        aplicarLaboratorio();
    };
    if (c == "modo") {
        Modo m;
        if (v.txt == "am") m = Modo::AM;
        else if (v.txt == "nfm") m = Modo::NFM;
        else if (v.txt == "adsb") m = Modo::ADSB;
        else if (v.txt == "barrido") m = Modo::BARRIDO;
        else if (v.txt == "fm") m = Modo::FM;
        else return;
        // con `f` (la ficha de una señal: «Escuchar en …»), el modo entra sintonizado ahí
        const ValorJSON& f = valor("f");
        const bool conF = f.tipo == ValorJSON::NUMERO && f.num >= 1e5 && f.num <= 6e9 && m != Modo::ADSB && m != Modo::BARRIDO;
        if (m == modo_) {
            if (conF) {
                pararEscanerAMano();
                sintonizar(f.num);
            } else if (!sinSintonia() && funcionando_ && !esFichero_) {
                // Volver a pulsar el botón del modo activo: centrar la ventana en su banda.
                pararEscanerAMano();
                double fc, fs, frec;
                bool cambioF = false;
                {
                    std::lock_guard<std::mutex> g(m_);
                    ajustesModo_[static_cast<int>(m)] = ajustesActuales();
                    cambioF = aBanda(static_cast<int>(m));
                    if (cambioF) frecuencia_ = ajustesModo_[static_cast<int>(m)].frecuencia;
                    fc = fc_; fs = fsActual_; frec = frecuencia_;
                }
                double nuevo = centroPara(frec, fs);
                if (std::fabs(nuevo - fc) > 1) {
                    guardarAjustes();
                    recentrar(nuevo, frec);
                } else if (cambioF) {
                    guardarAjustes();
                    enA([this, frec, fc] { sintonizarCadena(frec, fc); });
                }
            }
        } else {
            if (conF) { std::lock_guard<std::mutex> g(m_); ajustesModo_[static_cast<int>(m)].frecuencia = f.num; }
            cambiarModo(m);
        }
    } else if (c == "adsbReceptor") {
        // la posición del receptor, de un navegador: sólo en memoria y sin escribirla en la bitácora
        const ValorJSON &la = valor("lat"), &lo = valor("lon");
        bool hay = la.tipo == ValorJSON::NUMERO && lo.tipo == ValorJSON::NUMERO && std::fabs(la.num) <= 90 &&
                   std::fabs(lo.num) <= 180;
        double lat = hay ? la.num : NAN, lon = hay ? lo.num : NAN;
        bool cambia = hay != std::isfinite(receptorLat_) || (hay && (lat != receptorLat_ || lon != receptorLon_));
        receptorLat_ = lat;
        receptorLon_ = lon;
        if (cambia) bitacora::escribir(hay ? "ADS-B: un navegador da la posición del receptor (sólo en memoria)"
                                           : "ADS-B: sin posición del receptor");
        enA([this, lat, lon] { if (cadenaADSB_) cadenaADSB_->trafico.fijarReceptor(lat, lon); });
        return;
    } else if (c == "barridoRango" && valor("desde").tipo == ValorJSON::NUMERO && valor("hasta").tipo == ValorJSON::NUMERO) {
        int d = static_cast<int>(std::floor(valor("desde").num)), h = static_cast<int>(std::ceil(valor("hasta").num));
        ajustarRango(d, h);
        {
            std::lock_guard<std::mutex> g(m_);
            if (d == labBarrido_.desde && h == labBarrido_.hasta) return;
            labBarrido_.desde = d;
            labBarrido_.hasta = h;
            // con la resolución que se eligió, si cabe; si no, la más fina que quepa
            labBarrido_.n = CadenaBarrido::puntosPara(d, h, labBarrido_.nPedido);
        }
        bitacora::avisar("barrido: de " + std::to_string(d) + " a " + std::to_string(h) + " MHz");
        guardarAjustes();
        if (funcionando_ && modo_ == Modo::BARRIDO) arrancarHackRF();   // el firmware sólo cambia de rango rearrancando
    } else if (c == "barridoPanorama") {
        panoramaPendiente_ = true;
        bitacora::escribir("barrido: rehacer el mapa del espectro entero");
        if (funcionando_ && modo_ == Modo::BARRIDO) arrancarHackRF();
    } else if (c == "barridoPuntos" && v.tipo == ValorJSON::NUMERO) {
        if (std::find(CadenaBarrido::puntos.begin(), CadenaBarrido::puntos.end(), static_cast<int>(v.num)) == CadenaBarrido::puntos.end()) return;
        int n;
        LaboratorioBarrido l;
        {
            std::lock_guard<std::mutex> g(m_);
            labBarrido_.nPedido = static_cast<int>(v.num);
            labBarrido_.n = n = CadenaBarrido::puntosPara(labBarrido_.desde, labBarrido_.hasta, labBarrido_.nPedido);
            l = labBarrido_;
        }
        guardarAjustes();
        enA([this, l] {
            if (cadenaBarrido_ && cadenaBarrido_->n != l.n) cadenaBarrido_ = std::make_unique<CadenaBarrido>(l.desde, l.hasta, l.n);
        });
    } else if (c == "romper") {
        const std::string clave = valor("clave").txt;
        auto entre = [&](std::initializer_list<int> admitidos, int& destino) {
            if (v.tipo != ValorJSON::NUMERO) return false;
            for (int a : admitidos) if (a == static_cast<int>(v.num)) { destino = a; return true; }
            return false;
        };
        {
            std::lock_guard<std::mutex> g(m_);
            Rotura& r = rotura_;
            bool ok = false;
            if (clave == "bits") ok = entre({8, 6, 4, 3, 2, 1}, r.bits);
            else if (clave == "demas") ok = entre({1, 2, 4, 8}, r.demas);
            else if ((clave == "aa1" || clave == "aa2") && v.tipo == ValorJSON::BOOLEANO) { r.sinAntialias[clave[2] - '0'] = v.b; ok = true; }
            else if (clave == "corto1" || clave == "corto2") ok = entre({1, 2, 4, 8}, r.acortar[clave[5] - '0']);
            else if (clave == "reparar") { r = Rotura(); ok = true; }
            if (!ok) return;
        }
        bitacora::escribir("cadena: romper " + clave + (v.tipo == ValorJSON::NUMERO ? " = " + num(v.num, 0) : v.tipo == ValorJSON::BOOLEANO ? (v.b ? " sí" : " no") : ""));
        aplicarRotura();
    } else if (c == "adsbUmbral" && v.tipo == ValorJSON::NUMERO && v.num >= 2 && v.num <= 20) {
        { std::lock_guard<std::mutex> g(m_); labADSB_.umbral = v.num; }
        guardarAjustes();
        aplicarADSB();
    } else if (c == "nfmAncho" && v.tipo == ValorJSON::NUMERO) {
        if (std::find(CadenaNFM::anchos.begin(), CadenaNFM::anchos.end(), v.num) == CadenaNFM::anchos.end()) return;
        { std::lock_guard<std::mutex> g(m_); labNFM_.ancho = v.num; }
        guardarAjustes();
        aplicarNFM();
    } else if (c == "nfmSilenciador") {
        {
            std::lock_guard<std::mutex> g(m_);
            labNFM_.silenciador = v.tipo == ValorJSON::NUMERO && v.num >= 1 && v.num <= 40 ? v.num : NAN;
        }
        guardarAjustes();
        aplicarNFM();
    } else if (c == "nfmDesenfasis" && v.tipo == ValorJSON::BOOLEANO) {
        { std::lock_guard<std::mutex> g(m_); labNFM_.desenfasis = v.b; }
        guardarAjustes();
        aplicarNFM();
    } else if (c == "nfmC4fm" && v.tipo == ValorJSON::BOOLEANO) {
        { std::lock_guard<std::mutex> g(m_); labNFM_.c4fm = v.b; }
        guardarAjustes();
        aplicarNFM();
    } else if (c == "mejoraReductor" && v.tipo == ValorJSON::TEXTO) {
        { std::lock_guard<std::mutex> g(m_); mejora_.reductor = parseReductor(v.txt); }
        guardarAjustes();
        aplicarMejora();
        publicarEstado();
    } else if (c == "mejoraNivel" && v.tipo == ValorJSON::TEXTO) {
        { std::lock_guard<std::mutex> g(m_); mejora_.nivel = parseNivelMejora(v.txt); }
        guardarAjustes();
        aplicarMejora();
        publicarEstado();
    } else if (c == "mejoraDeclicker" && v.tipo == ValorJSON::BOOLEANO) {
        { std::lock_guard<std::mutex> g(m_); mejora_.declicker = v.b; }
        guardarAjustes();
        aplicarMejora();
        publicarEstado();
    } else if (c == "mejoraAgc" && v.tipo == ValorJSON::BOOLEANO) {
        { std::lock_guard<std::mutex> g(m_); mejora_.agc = v.b; }
        guardarAjustes();
        aplicarMejora();
        publicarEstado();
    } else if (c == "nfmPaso" && v.tipo == ValorJSON::NUMERO) {
        bool ok = false;
        for (double p : CadenaAM::pasos) if (std::fabs(p - v.num) < 0.5) { std::lock_guard<std::mutex> g(m_); labNFM_.paso = p; ok = true; }
        if (!ok) return;
        guardarAjustes();
    } else if (c == "sonda" && valor("f").tipo == ValorJSON::NUMERO) {
        if (modo_ != Modo::AM) return;
        const double f = valor("f").num;
        if (!std::isfinite(f) || f < 1e5 || f > 6e9) return;
        {
            std::lock_guard<std::mutex> g(m_);
            auto& canales = sondasAM_;
            auto it = std::find_if(canales.begin(), canales.end(), [f](auto& x) { return std::fabs(x.f - f) < 1; });
            if (it != canales.end()) {
                if (v.tipo == ValorJSON::BOOLEANO && v.b) return;
                canales.erase(it);
            } else {
                if ((v.tipo == ValorJSON::BOOLEANO && !v.b) || canales.size() >= 128) return;
                canales.push_back({f, ""});
            }
            if (canales.empty()) vigilar_ = false;
        }
        aplicarSondas();
    } else if (c == "banda") {
        if (sinSintonia()) return;
        const std::string id = valor("id").txt;
        const std::string mn = nombreModo(modo_);
        const Banda* b = bandaPorId(id, mn);
        if (!b) return;
        double f, fc, fs;
        bool fichero, func;
        {
            std::lock_guard<std::mutex> g(m_);
            f = frecuencia_; fc = fc_; fs = fsActual_ > 0 ? fsActual_ : fs_;
            fichero = esFichero_; func = funcionando_;
        }
        const bool misma = bandaDelModo(f, mn) == b;
        if (fichero && func) {
            double destino = b->canal;
            if (std::fabs(destino - fc) > 0.5 * fs) {
                destino = NAN;
                for (const auto& ch : canalesEfectivos(id))
                    if (std::fabs(ch.f - fc) <= 0.5 * fs) { destino = ch.f; break; }
            }
            if (!std::isfinite(destino)) return;
            pararEscanerAMano();
            sintonizar(destino);
            return;
        }
        if (misma) {
            if (func) {
                const double nuevo = centroPara(f, fs);
                if (std::fabs(nuevo - fc) > 1) recentrar(nuevo, f);
            }
            return;
        }
        pararEscanerAMano();
        double destino = b->canal > 0 ? b->canal : (b->desde + b->hasta) * 0.5;
        {
            std::lock_guard<std::mutex> g(m_);
            if (modo_ == Modo::NFM) {
                const auto chs = canalesEfectivos(id);
                auto& act = canalesActivos_[id];
                if (!act.empty() && *act.begin() >= 0 && *act.begin() < static_cast<int>(chs.size())) {
                    destino = chs[static_cast<size_t>(*act.begin())].f;
                } else if (act.empty()) {
                    const int idx = indiceCanalEfectivo(id, destino);
                    if (idx >= 0) act.insert(idx);
                }
                canalesSilencio_ = false;
            }
            frecuencia_ = destino;
        }
        const double nuevo = centroPara(destino, fs);
        guardarAjustes();
        if (func) recentrar(nuevo, destino);
        else aplicarCanalesBanda(true);
    } else if (c == "canalActivo" && valor("i").tipo == ValorJSON::NUMERO) {
        if (modo_ != Modo::NFM) return;
        const int idx = static_cast<int>(std::lround(valor("i").num));
        double enfocarF = NAN;
        {
            std::lock_guard<std::mutex> g(m_);
            const Banda* b = bandaDelModo(frecuencia_, "nfm");
            if (!b || !b->id[0]) return;
            const std::string bid = b->id;
            const auto chs = canalesEfectivos(bid);
            if (idx < 0 || idx >= static_cast<int>(chs.size())) return;
            auto& act = canalesActivos_[bid];
            const bool encender = v.tipo == ValorJSON::BOOLEANO ? v.b : (act.count(idx) == 0);
            if (encender) {
                act.insert(idx);
                canalesSilencio_ = false;
                if (act.size() == 1) enfocarF = chs[static_cast<size_t>(idx)].f;
            } else {
                act.erase(idx);
                if (act.empty()) canalesSilencio_ = true;
                else if (act.size() == 1) enfocarF = chs[static_cast<size_t>(*act.begin())].f;
            }
        }
        pararEscanerAMano();
        if (std::isfinite(enfocarF)) sintonizar(enfocarF);
        else aplicarCanalesBanda();
    } else if (c == "canalesTodos" && v.tipo == ValorJSON::BOOLEANO) {
        if (modo_ != Modo::NFM) return;
        {
            std::lock_guard<std::mutex> g(m_);
            const Banda* b = bandaDelModo(frecuencia_, "nfm");
            if (!b || !b->id[0]) return;
            const std::string bid = b->id;
            const auto chs = canalesEfectivos(bid);
            auto& act = canalesActivos_[bid];
            act.clear();
            if (v.b) {
                const double fs = fsActual_ > 0 ? fsActual_ : fs_;
                const double semi = 0.5 * fs - 16'000;
                for (size_t k = 0; k < chs.size(); k++) {
                    const double off = std::fabs(chs[k].f - fc_);
                    const bool enV = (canalesEstado_.banda == b->id && k < canalesEstado_.niveles.size())
                        ? std::isfinite(canalesEstado_.niveles[k])
                        : (off <= semi && off >= 25'000);
                    if (enV) act.insert(static_cast<int>(k));
                }
                canalesSilencio_ = act.empty();
            } else {
                canalesSilencio_ = true;
            }
        }
        pararEscanerAMano();
        aplicarCanalesBanda();
    } else if (c == "canalEnfocar" && valor("i").tipo == ValorJSON::NUMERO) {
        if (modo_ != Modo::NFM) return;
        const int idx = static_cast<int>(std::lround(valor("i").num));
        double destino = NAN;
        {
            std::lock_guard<std::mutex> g(m_);
            const Banda* b = bandaDelModo(frecuencia_, "nfm");
            if (!b || !b->id[0]) return;
            const std::string bid = b->id;
            const auto chs = canalesEfectivos(bid);
            if (idx < 0 || idx >= static_cast<int>(chs.size())) return;
            destino = chs[static_cast<size_t>(idx)].f;
        }
        pararEscanerAMano();
        sintonizar(destino);
    } else if (c == "canalAnadir" && valor("f").tipo == ValorJSON::NUMERO) {
        if (modo_ != Modo::NFM) return;
        const double f = valor("f").num;
        std::string nom = valor("nombre").tipo == ValorJSON::TEXTO ? valor("nombre").txt : "";
        while (!nom.empty() && nom.front() == ' ') nom.erase(nom.begin());
        while (!nom.empty() && nom.back() == ' ') nom.pop_back();
        if (nom.size() > 32) nom.resize(32);
        {
            std::lock_guard<std::mutex> g(m_);
            const Banda* b = bandaDelModo(frecuencia_, "nfm");
            if (!b || !b->id[0]) return;
            if (f < b->desde || f > b->hasta) return;
            const std::string bid = b->id;
            if (indiceCanalEfectivo(bid, f) >= 0) return;
            if (nom.empty()) {
                nom = num(f / 1e6, 3);
                std::replace(nom.begin(), nom.end(), '.', ',');
            }
            const int nuevoIdx = static_cast<int>(canalesEfectivos(bid).size());
            canalesPropios_[bid].push_back({f, nom, "personal", true});
            canalesActivos_[bid].insert(nuevoIdx);
            canalesSilencio_ = false;
        }
        guardarAjustes();
        pararEscanerAMano();
        aplicarCanalesBanda(true);
        publicarEstado();
    } else if (c == "canalQuitar" && valor("i").tipo == ValorJSON::NUMERO) {
        if (modo_ != Modo::NFM) return;
        const int idx = static_cast<int>(std::lround(valor("i").num));
        {
            std::lock_guard<std::mutex> g(m_);
            const Banda* b = bandaDelModo(frecuencia_, "nfm");
            if (!b || !b->id[0]) return;
            const std::string bid = b->id;
            const int base = static_cast<int>(canalesDeBanda(bid).size());
            auto& vec = canalesPropios_[bid];
            if (idx < base || idx >= base + static_cast<int>(vec.size())) return;
            vec.erase(vec.begin() + (idx - base));
            auto& act = canalesActivos_[bid];
            std::set<int> nuevoAct;
            for (int k : act) {
                if (k < idx) nuevoAct.insert(k);
                else if (k > idx) nuevoAct.insert(k - 1);
            }
            act = std::move(nuevoAct);
            if (act.empty()) canalesSilencio_ = true;
        }
        guardarAjustes();
        pararEscanerAMano();
        aplicarCanalesBanda(true);
        publicarEstado();
    } else if (c == "vigilar" && v.tipo == ValorJSON::BOOLEANO) {
        if (modo_ != Modo::AM) return;
        {
            std::lock_guard<std::mutex> g(m_);
            vigilar_ = v.b && !sondasAM_.empty();
            if (vigilar_) { escCfg_.activo = false; escResumen_ = "{}"; }
        }
        if (v.b) aplicarEscaner(false);
        aplicarSondas();
    } else if (c == "escaner" && v.tipo == ValorJSON::BOOLEANO) {
        if (!estrecho()) return;
        { std::lock_guard<std::mutex> g(m_); escCfg_.activo = v.b; if (v.b) vigilar_ = false; }
        if (v.b) aplicarSondas();
        aplicarCanalesBanda();
        bitacora::escribir(std::string("escáner: ") + (v.b ? "arranca con «" + listaEsc() + "»" : "parado"));
        aplicarEscaner(v.b);
    } else if (c == "escanerLista") {
        std::string n = valor("nombre").txt;
        if (lista(n).nombre.empty() || !estrecho() || !listaDelModo(n, modo_)) return;
        { std::lock_guard<std::mutex> g(m_); listaEsc() = n; }
        // Si la lista es de otra banda que la sintonizada, se salta a ella, por donde se entra en esa banda (pedido por
        // elegir «Aviación militar UHF» lleva a la UHF).
        if (const ListaCanales l = lista(n); !l.canales.empty()) {
            const std::string mn = nombreModo(modo_);
            const Banda* bl = bandaDelModo(l.canales.front().f, mn);
            double f;
            { std::lock_guard<std::mutex> g(m_); f = frecuencia_; }
            if (bandaDelModo(f, mn) != bl) sintonizar(bl && bl->canal > 0 ? bl->canal : l.canales.front().f);
        }
        guardarAjustes();
        aplicarEscaner(escCfg_.activo);
    } else if (c == "escanerUmbral" && v.tipo == ValorJSON::NUMERO && v.num >= 3 && v.num <= 40) {
        { std::lock_guard<std::mutex> g(m_); escCfg_.umbral = v.num; }
        guardarAjustes();
        aplicarEscaner(false);
        aplicarSondas();
        aplicarCanalesBanda();
    } else if (c == "escanerExcluir") {
        enA([this] { escaner_.excluir(escaner_.actual); });
        return;
    } else if (c == "escanerReadmitir") {
        enA([this] { escaner_.readmitir(); });
        return;
    } else if (c == "lista") {
        ListaCanales l = lista(valor("nombre").txt);
        EscritorJSON j;
        j.abrirObjeto().t("t", "lista").t("nombre", l.nombre).t("texto", l.texto).b("deSerie", l.deSerie)
            .i("canales", static_cast<long>(l.canales.size())).t("error", l.error).cerrarObjeto();
        pub_->publicar({Mensaje::GRABACIONES, std::make_shared<std::string>(j.s), true});
        return;
    } else if (c == "listaGuardar") {
        std::string n = valor("nombre").txt, texto = valor("texto").txt;
        if (n.empty() || n.size() > 60 || texto.size() > 100'000) return;
        for (auto& [s, t] : planesDeSerie()) if (s == n) return;   // las de serie no se pisan
        ListaCanales l = interpretarLista(n, texto);
        auto it = std::find_if(listas_.begin(), listas_.end(), [&](auto& x) { return x.nombre == n; });
        if (it != listas_.end()) *it = l; else listas_.push_back(l);
        guardarListas();
        bitacora::escribir("lista guardada: «" + n + "», " + std::to_string(l.canales.size()) + " canales");
        if (listaEsc() == n) aplicarEscaner(escCfg_.activo);
    } else if (c == "listaBorrar") {
        std::string n = valor("nombre").txt;
        auto it = std::find_if(listas_.begin(), listas_.end(), [&](auto& x) { return x.nombre == n; });
        if (it == listas_.end()) return;
        listas_.erase(it);
        guardarListas();
        if (escCfg_.listaAM == n || escCfg_.listaNFM == n) {
            {
                std::lock_guard<std::mutex> g(m_);
                if (escCfg_.listaAM == n) escCfg_.listaAM = ConfigEscaner{}.listaAM;
                if (escCfg_.listaNFM == n) escCfg_.listaNFM = ConfigEscaner{}.listaNFM;
                escCfg_.activo = false;
            }
            guardarAjustes();
            aplicarEscaner(false);
        }
    } else if (c == "amAncho" && v.tipo == ValorJSON::NUMERO) {
        if (std::find(CadenaAM::anchos.begin(), CadenaAM::anchos.end(), v.num) == CadenaAM::anchos.end()) return;
        { std::lock_guard<std::mutex> g(m_); labAM_.ancho = v.num; }
        guardarAjustes();
        aplicarAM();
    } else if (c == "amSincrono" && v.tipo == ValorJSON::BOOLEANO) {
        { std::lock_guard<std::mutex> g(m_); labAM_.sincrono = v.b; }
        guardarAjustes();
        aplicarAM();
    } else if (c == "amSilenciador") {
        {
            std::lock_guard<std::mutex> g(m_);
            labAM_.silenciador = v.tipo == ValorJSON::NUMERO && v.num >= -140 && v.num <= 0 ? v.num : NAN;
        }
        guardarAjustes();
        aplicarAM();
    } else if (c == "amBn" && v.tipo == ValorJSON::NUMERO && v.num >= 1 && v.num <= 300) {
        { std::lock_guard<std::mutex> g(m_); labAM_.bn = v.num; }
        aplicarAM();
    } else if (c == "amPaso" && v.tipo == ValorJSON::NUMERO) {
        bool ok = false;
        for (double p : CadenaAM::pasos) if (std::fabs(p - v.num) < 0.5) { std::lock_guard<std::mutex> g(m_); labAM_.paso = p; ok = true; }
        if (!ok) return;
        guardarAjustes();
    } else if (c == "hackrf") {
        deseada_ = Fuente::HACKRF;
        arrancarHackRF();
    } else if (c == "abrir") {
        std::string nombre = valor("nombre").txt;
        if (nombre.empty() || nombre.find('/') != std::string::npos || nombre.find("..") != std::string::npos) return;
        deseada_ = Fuente::FICHERO;
        rutaFichero_ = dir_ + "/grabaciones/" + nombre;
        arrancarFichero(rutaFichero_);
    } else if (c == "parar") {
        deseada_ = Fuente::PARADA;
        parar();
    } else if (c == "fs" && v.tipo == ValorJSON::NUMERO) {
        if (modo_ == Modo::BARRIDO) return;   // 20 Msps fijos
        cambiarMuestreo(v.num);
    } else if (c == "sintonizar" && valor("f").tipo == ValorJSON::NUMERO) {
        if (sinSintonia()) return;   // ADS-B: 1090 MHz fijos; barrido: un rango
        pararEscanerAMano();
        sintonizar(valor("f").num);
    } else if (c == "paso" && v.tipo == ValorJSON::NUMERO) {
        if (sinSintonia()) return;
        pararEscanerAMano();
        double paso = modo_ == Modo::AM ? labAM_.paso : modo_ == Modo::NFM ? labNFM_.paso : 100'000;
        sintonizar((std::round(frecuencia_ / paso) + std::round(v.num)) * paso);
    } else if (c == "centrar" && !sinSintonia() && funcionando_ && !esFichero_) {
        // El centro de la banda del modo actual, sin desactivar las sondas.
        double f, fs;
        {
            std::lock_guard<std::mutex> g(m_);
            f = frecuencia_; fs = fsActual_ > 0 ? fsActual_ : fs_;
        }
        const std::string modo = nombreModo(modo_);
        const Banda* banda = bandaDelModo(f, modo);
        moverBanda(centroPara(banda ? f : bandaDeSerie(modo).canal, fs));
    } else if (c == "mover" && valor("centro").tipo == ValorJSON::NUMERO && !sinSintonia()) {
        moverBanda(valor("centro").num);
    } else if (c == "ganancias") {
        uint32_t lna = valor("lna").tipo == ValorJSON::NUMERO ? static_cast<uint32_t>(valor("lna").num) : lna_;
        uint32_t vga = valor("vga").tipo == ValorJSON::NUMERO ? static_cast<uint32_t>(valor("vga").num) : vga_;
        bool amp = valor("amp").tipo == ValorJSON::BOOLEANO ? valor("amp").b : amp_;
        fijarGanancias(lna, vga, amp);
        guardarAjustes();
    } else if (c == "auto" && v.tipo == ValorJSON::BOOLEANO) {
        gananciaAuto_ = v.b;
        guardarAjustes();
    } else if (c == "cma") {
        conmutar(&Laboratorio::cma);
    } else if (c == "ancho" && v.tipo == ValorJSON::NUMERO) {
        double bw = v.num;
        if (bw != 200'000 && bw != 150'000 && bw != 100'000 && bw != 60'000) return;
        { std::lock_guard<std::mutex> g(m_); lab_.anchoCanal = bw; }
        aplicarLaboratorio();
    } else if (c == "ruido") {
        {
            std::lock_guard<std::mutex> g(m_);
            if (v.tipo == ValorJSON::NUMERO && v.num >= 0 && v.num <= 60) { lab_.hayRuido = true; lab_.ruido = v.num; }
            else lab_.hayRuido = false;
        }
        aplicarLaboratorio();
    } else if (c == "bn" && v.tipo == ValorJSON::NUMERO && v.num >= 0.5 && v.num <= 500) {
        { std::lock_guard<std::mutex> g(m_); lab_.bnPLL = v.num; }
        aplicarLaboratorio();
    } else if (c == "costas") {
        conmutar(&Laboratorio::costas);
    } else if (c == "gardner") {
        conmutar(&Laboratorio::gardner);
    } else if (c == "adaptado") {
        conmutar(&Laboratorio::adaptado);
    } else if (c == "piloto") {
        conmutar(&Laboratorio::conPiloto);
    } else if (c == "desenfasis") {
        conmutar(&Laboratorio::desenfasis);
    } else if (c == "mono") {
        conmutar(&Laboratorio::mono);
    } else if (c == "iq") {
        conmutar(&Laboratorio::corregirIQ);
    } else if (c == "bandaActiva") {
        conmutar(&Laboratorio::bandaActiva);
    } else if (c == "grabar") {
        if (modo_ == Modo::BARRIDO) return;   // lo que llega son bloques de muchas frecuencias: no es una grabación de IQ
        alternarGrabacion();
    } else if (c == "grabaciones") {
        pub_->publicar({Mensaje::GRABACIONES, std::make_shared<std::string>(grabacionesJSON()), true});
        return;
    } else {
        return;
    }
    publicarEstado();
}

void Receptor::sintonizar(double f) {
    // Sin límite de banda: sólo el margen de sintonía del HackRF (1 MHz–6 GHz)
    double g = std::min(std::max(f, estrecho() ? 1e5 : 1e6), 6e9);
    double fc, fs;
    bool fichero;
    {
        std::lock_guard<std::mutex> l(m_);
        if (esFichero_ && funcionando_ && std::fabs(g - fc_) > 0.5 * fsActual_) return;
        frecuencia_ = g;
        fc = fc_; fs = fsActual_; fichero = esFichero_;
        if (modo_ == Modo::NFM) {
            const Banda* b = bandaDelModo(g, "nfm");
            if (b && b->id[0]) {
                const int idx = indiceCanalEfectivo(b->id, g);
                auto& act = canalesActivos_[b->id];
                if (b->id != bandaCanalesId_) {
                    canalesSilencio_ = false;
                    if (act.empty() && idx >= 0) act.insert(idx);
                } else if (act.size() <= 1) {
                    canalesSilencio_ = false;
                    act.clear();
                    if (idx >= 0) act.insert(idx);
                }
            }
        }
    }
    guardarAjustes();
    aplicarCanalesBanda();
    if (!funcionando_) return;
    if (!fichero && hayQueRecentrar(g, fc, fs)) {
        recentrar(centroPara(g, fs), g);
        return;
    }
    bitacora::escribir("sintoniza " + bitacora::mhz(g) + " (centro " + bitacora::mhz(fc) + ")");
    enA([this, g, fc] { sintonizarCadena(g, fc); });
}

void Receptor::recentrar(double nuevo, double f) {
    double viejo;
    {
        std::lock_guard<std::mutex> l(m_);
        viejo = fc_;
        fc_ = nuevo;
        frecuencia_ = f;
    }
    std::string resultado = "sin HackRF";
    if (dispositivo_) {
        try { dispositivo_->sintonizar(static_cast<uint64_t>(nuevo)); resultado = "ok"; }
        catch (const ErrorRadio& e) { resultado = std::string("ERROR ") + e.what(); }
    }
    bitacora::escribir("recentra: centro " + bitacora::mhz(viejo) + " → " + bitacora::mhz(nuevo) + ", emisora " +
                       bitacora::mhz(f) + "; HackRF " + resultado + "; en cola A " +
                       std::to_string(anilloA_.disponibles() / 2) + " muestras");
    enA([this, f, nuevo] { sintonizarCadena(f, nuevo); });
    if (modo_ == Modo::NFM) aplicarCanalesBanda(true);
    enB([this] {
        monitores_.clear();
        nivelesCanal_.clear();
        if (pfb_) { pfb_->fijarCanales({}); pfb_->vaciarPotencias(); }
        std::lock_guard<std::mutex> l(m_);
        emisoras_.clear();
    });
}

void Receptor::sintonizarCadena(double f, double fc) {
    if (cadenaNFM_) {
        canalFino_->sintonizar(f - fc);
        cadenaNFM_->sintonizada(f, canalFino_->residuoHz());
    } else if (cadenaAM_) {
        canalFino_->sintonizar(f - fc);
        cadenaAM_->sintonizada(f, canalFino_->residuoHz());
    } else if (cadena_) {
        canal_->sintonizar(f - fc);
        cadena_->frecuencia = f;
        cadena_->reiniciar();
    }
}

/// Sintonizar a mano (clic, flechas, doble clic en una lista) para el escáner.
void Receptor::pararEscanerAMano() {
    if (!escCfg_.activo && !vigilar_) return;
    { std::lock_guard<std::mutex> g(m_); escCfg_.activo = false; vigilar_ = false; }
    aplicarSondas();
    aplicarCanalesBanda();
    bitacora::escribir("escáner: parado al sintonizar a mano");
    enA([this] { escaner_.parar(); });
}

void Receptor::moverBanda(double centro) {
    // La emisora sintonizada se conserva mientras siga dentro de la ventana visible (±0,5·fs del centro); si no, pasa
    // al borde de la ventana, en la rejilla de 100 kHz. Sin límite de banda: se puede salir de la de FM.
    if (!funcionando_ || esFichero_) return;
    double fs, fcViejo, f;
    {
        std::lock_guard<std::mutex> l(m_);
        fs = fsActual_; fcViejo = fc_; f = frecuencia_;
    }
    double margen = 0.5 * fs;
    double c = std::round(std::min(std::max(centro, 1e6), 6e9) / 100'000) * 100'000;
    if (c == fcViejo) return;
    double lo = std::max(estrecho() ? 1e5 : 1e6, std::ceil((c - margen) / 100'000) * 100'000);
    double hi = std::min(6e9, std::floor((c + margen) / 100'000) * 100'000);
    f = std::min(std::max(f, lo), hi);
    bitacora::escribir("arrastre: centro pedido " + bitacora::mhz(centro));
    {
        std::lock_guard<std::mutex> l(m_);
        frecuencia_ = f;
    }
    guardarAjustes();
    aplicarCanalesBanda();
    recentrar(c, f);
}

void Receptor::cambiarMuestreo(double fs) {
    bool valido = false;
    for (double v : muestreos) valido |= v == fs;
    if (!valido || fs == fs_) return;
    fs_ = fs;
    guardarAjustes();
    if (funcionando_ && !esFichero_) arrancarHackRF(true);
}

void Receptor::fijarGanancias(uint32_t lna, uint32_t vga, bool amp) {
    gananciaAuto_ = false;
    lna = std::min<uint32_t>(40, lna / 8 * 8);
    vga = std::min<uint32_t>(62, vga / 2 * 2);
    {
        std::lock_guard<std::mutex> l(m_);
        lna_ = lna; vga_ = vga; amp_ = amp;
    }
    bitacora::escribir("ganancias a mano: LNA " + std::to_string(lna) + " VGA " + std::to_string(vga) + " amp " +
                       (amp ? "sí" : "no"));
    if (dispositivo_) {
        try { dispositivo_->ganancias(lna, vga, amp); } catch (const ErrorRadio&) {}
    }
}

void Receptor::alternarGrabacion() {
    if (!funcionando_) return;
    if (grabando_) {
        enA([this] {
            if (grabacion_) std::fclose(grabacion_);
            grabacion_ = nullptr;
            grabando_ = false;
            bitacora::avisar("grabación IQ: fin, " + num(bytesGrabados_ / 2.0 / fsActual_, 1) + " s");
        });
        return;
    }
    double fs, fc, f;
    {
        std::lock_guard<std::mutex> l(m_);
        fs = fsActual_; fc = fc_; f = frecuencia_;
    }
    std::time_t tt = std::time(nullptr);
    std::tm lt;
    localtime_r(&tt, &lt);
    char fecha[32], iso[40];
    std::strftime(fecha, sizeof fecha, "%Y%m%d-%H%M%S", &lt);
    std::strftime(iso, sizeof iso, "%Y-%m-%dT%H:%M:%S%z", &lt);
    std::string base = dir_ + "/grabaciones/banda-" + num(fc / 1e6, 1) + "MHz-" + num(fs / 1e6, 1) + "Msps-" + fecha;
    FILE* h = std::fopen((base + ".cs8").c_str(), "wb");
    if (!h) {
        std::lock_guard<std::mutex> l(m_);
        error_ = "No se puede grabar en " + base + ".cs8";
        return;
    }
    EscritorJSON j;
    j.abrirObjeto().n("fs", fs, 0).n("fc", fc, 0).n("frecuencia", f, 0).t("fecha", iso)
        .t("formato", "int8 IQ entrelazado (hackrf_transfer)").cerrarObjeto();
    if (FILE* m = std::fopen((base + ".json").c_str(), "w")) { std::fputs(j.s.c_str(), m); std::fputc('\n', m); std::fclose(m); }
    bitacora::avisar("grabación IQ: empieza en " + base + ".cs8");
    grabando_ = true;
    enA([this, h] {
        grabacion_ = h;
        bytesGrabados_ = 0;
    });
}

std::string Receptor::grabacionesJSON() {
    struct G { std::string nombre; double fs, fc, segundos, mb; };
    std::vector<G> lista;
    std::string dir = dir_ + "/grabaciones";
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            std::string n = e->d_name;
            if (n.size() < 5 || n.compare(n.size() - 4, 4, ".cs8") != 0) continue;
            std::map<std::string, ValorJSON> meta;
            if (!leerObjetoJSON(leerFichero(dir + "/" + n.substr(0, n.size() - 4) + ".json"), meta)) continue;
            if (meta["fs"].tipo != ValorJSON::NUMERO || meta["fc"].tipo != ValorJSON::NUMERO) continue;
            struct stat st;
            if (stat((dir + "/" + n).c_str(), &st) != 0) continue;
            double fs = meta["fs"].num;
            lista.push_back({n, fs, meta["fc"].num, st.st_size / 2.0 / fs, st.st_size / 1e6});
        }
        closedir(d);
    }
    std::sort(lista.begin(), lista.end(), [](const G& a, const G& b) { return a.nombre > b.nombre; });
    EscritorJSON j;
    j.abrirObjeto().t("t", "grabaciones").clave("lista").abrirLista();
    for (auto& g : lista)
        j.abrirObjeto().t("nombre", g.nombre).n("fs", g.fs, 0).n("fc", g.fc, 0).n("segundos", g.segundos, 1)
            .n("mb", g.mb, 0).cerrarObjeto();
    j.cerrarLista().cerrarObjeto();
    return j.s;
}

// ---------------------------------------------------------------------------------------------
// Estado para la web

std::string Receptor::estadoJSON() {
    std::lock_guard<std::mutex> l(m_);
    EscritorJSON j;
    j.abrirObjeto().t("t", "estado").t("modo", nombreModo(modo_));
    j.clave("am").abrirObjeto().n("ancho", labAM_.ancho, 0).b("sincrono", labAM_.sincrono).n("paso", labAM_.paso, 3)
        .n("bn", labAM_.bn, 1).n("ppmReloj", ppmReloj_, 2);
    if (std::isnan(labAM_.silenciador)) j.clave("silenciador").nulo(); else j.n("silenciador", labAM_.silenciador, 1);
    j.clave("anchos").abrirLista();
    for (double v : CadenaAM::anchos) j.numero(v, 0);
    j.cerrarLista().clave("pasos").abrirLista();
    for (double v : CadenaAM::pasos) j.numero(v, 3);
    j.cerrarLista().cerrarObjeto();
    j.clave("nfm").abrirObjeto().n("ancho", labNFM_.ancho, 0).n("paso", labNFM_.paso, 3).b("desenfasis", labNFM_.desenfasis).b("c4fm", labNFM_.c4fm);
    if (std::isnan(labNFM_.silenciador)) j.clave("silenciador").nulo(); else j.n("silenciador", labNFM_.silenciador, 1);
    j.clave("anchos").abrirLista();
    for (double v : CadenaNFM::anchos) j.numero(v, 0);
    j.cerrarLista().cerrarObjeto();
    j.clave("adsb").abrirObjeto().n("umbral", labADSB_.umbral, 1).cerrarObjeto();
    j.clave("mejora").abrirObjeto().t("reductor", nombreReductor(mejora_.reductor))
        .t("nivel", nombreNivelMejora(mejora_.nivel)).b("declicker", mejora_.declicker).b("agc", mejora_.agc).cerrarObjeto();
    {
        const Rotura& r = rotura_;
        j.clave("rotura").abrirObjeto().i("bits", r.bits).b("aa1", r.sinAntialias[1]).b("aa2", r.sinAntialias[2])
            .i("corto1", r.acortar[1]).i("corto2", r.acortar[2]).i("demas", r.demas).b("rota", r.rota()).cerrarObjeto();
    }
    j.clave("barrido").abrirObjeto().i("desde", labBarrido_.desde).i("hasta", labBarrido_.hasta).i("n", labBarrido_.n)
        .i("nPedido", labBarrido_.nPedido).n("binHz", CadenaBarrido::FS / labBarrido_.n, 1)
        .b("panorama", enPanorama_ && funcionando_).i("ventanaMax", LaboratorioBarrido::VENTANA_MAX).clave("puntos").abrirLista();
    for (int n : CadenaBarrido::puntos) j.numero(n, 0);
    j.cerrarLista().cerrarObjeto();
    j.clave("sondas").abrirObjeto().b("activo", modo_ == Modo::AM && vigilar_).clave("ahora")
        .crudo(modo_ == Modo::AM ? sondasResumen_ : "{}").clave("marcas").abrirLista();
    if (modo_ == Modo::AM) for (const auto& canal : sondasAM_) j.numero(canal.f, 1);
    j.cerrarLista().cerrarObjeto();
    j.clave("escaner").abrirObjeto().b("activo", escCfg_.activo).t("lista", modo_ == Modo::AM ? escCfg_.listaAM : escCfg_.listaNFM).n("umbral", escCfg_.umbral, 1)
        .clave("ahora").crudo(escResumen_).clave("listas").abrirLista();
    for (auto& [n, t] : planesDeSerie())
        if (!estrecho() || listaDelModo(n, modo_)) j.abrirObjeto().t("nombre", n).b("deSerie", true).cerrarObjeto();
    for (auto& l : listas_)
        j.abrirObjeto().t("nombre", l.nombre).b("deSerie", false).i("canales", static_cast<long>(l.canales.size()))
            .t("error", l.error).cerrarObjeto();
    j.cerrarLista().cerrarObjeto();
    j.b("funcionando", funcionando_).b("esFichero", esFichero_).t("fuente", etiqueta_).t("error", error_)
        .t("deseada", deseada_ == Fuente::HACKRF ? "hackrf" : deseada_ == Fuente::FICHERO ? "fichero" : "parada")
        .n("fs", funcionando_ ? fsActual_ : 0, 0).n("fsPreferida", fs_, 0).n("fc", fc_, 0).n("frecuencia", frecuencia_, 0);
    // la banda de la emisora y las que se ven en el espectro, para rotularlas
    const std::string mn = nombreModo(modo_);
    const Banda* bm = bandaDelModo(frecuencia_, mn);
    j.t("bandaId", bm ? bm->id : "").clave("bandasModo").abrirLista();
    for (const Banda* b : bandasDelModo(mn))
        j.abrirObjeto().t("id", b->id).t("nombre", b->nombre).t("corto", b->corto).t("rango", b->rango)
            .n("desde", b->desde, 0).n("hasta", b->hasta, 0).n("canal", b->canal, 1)
            .t("resumen", b->resumen).cerrarObjeto();
    j.cerrarLista().clave("canales").abrirObjeto();
    const std::string cid = (modo_ == Modo::NFM && bm) ? bm->id : "";
    const auto chs = canalesEfectivos(cid);
    const bool hayMed = !cid.empty() && canalesEstado_.banda == cid;
    const auto itAct = canalesActivos_.find(cid);
    const int nEsc = (!cid.empty() && !escCfg_.activo && itAct != canalesActivos_.end())
        ? static_cast<int>(itAct->second.size()) : 0;
    const int nAb = hayMed ? static_cast<int>(canalesEstado_.abiertos.size()) : 0;
    j.t("banda", cid).i("escuchando", nEsc).i("abiertos", nAb).b("silencio", !cid.empty() && !escCfg_.activo && nEsc == 0 && canalesSilencio_);
    j.clave("lista").abrirLista();
    for (size_t k = 0; k < chs.size(); k++) {
        const int ki = static_cast<int>(k);
        const bool esc = itAct != canalesActivos_.end() && itAct->second.count(ki) > 0;
        const float niv = hayMed && k < canalesEstado_.niveles.size() ? canalesEstado_.niveles[k] : NAN;
        const bool enV = std::isfinite(niv);
        const bool act = hayMed && canalesEstado_.activos.count(ki) > 0;
        const bool abi = hayMed && canalesEstado_.abiertos.count(ki) > 0;
        const auto itC4 = hayMed ? canalesEstado_.c4fm.find(ki) : canalesEstado_.c4fm.end();
        const bool esC4 = hayMed && itC4 != canalesEstado_.c4fm.end();
        j.abrirObjeto().i("i", ki).n("f", chs[k].f, 1).t("nombre", chs[k].nombre).t("detalle", chs[k].detalle)
            .b("enVentana", enV).b("activo", act).b("escuchando", esc).b("abierto", abi)
            .b("c4fm", esC4).t("indicativo", esC4 ? itC4->second : "").b("propio", chs[k].propio);
        if (enV) j.n("nivel", niv, 1); else j.clave("nivel").nulo();
        j.cerrarObjeto();
    }
    j.cerrarLista().cerrarObjeto();
    const Banda* bf = bandaEn(frecuencia_);
    j.t("banda", bf ? bf->nombre : "").clave("bandas").abrirLista();
    const double fsV = funcionando_ ? fsActual_ : fs_;
    const double vDesde = modo_ == Modo::BARRIDO ? labBarrido_.desde * 1e6 : fc_ - fsV / 2;
    const double vHasta = modo_ == Modo::BARRIDO ? labBarrido_.hasta * 1e6 : fc_ + fsV / 2;
    for (const auto& b : bandas())
        if (b.hasta > vDesde && b.desde < vHasta)
            j.abrirObjeto().t("n", b.nombre).n("d", b.desde, 0).n("h", b.hasta, 0).t("m", b.modo).cerrarObjeto();
    j.cerrarLista();
    j.clave("muestreos").abrirLista();
    for (double v : muestreos) j.numero(v, 0);
    j.cerrarLista().n("fsRecomendada", fsRecomendada(modo_), 0);
    j.i("lna", lna_).i("vga", vga_).b("amp", amp_).b("gananciaAuto", gananciaAuto_);
    j.clave("lab").abrirObjeto().b("cma", lab_.cma).n("anchoCanal", lab_.anchoCanal, 0);
    if (lab_.hayRuido) j.n("ruido", lab_.ruido, 1); else j.clave("ruido").nulo();
    j.n("bnPLL", lab_.bnPLL, 1).b("costas", lab_.costas).b("gardner", lab_.gardner).b("adaptado", lab_.adaptado)
        .b("conPiloto", lab_.conPiloto).b("desenfasis", lab_.desenfasis).b("mono", lab_.mono)
        .b("corregirIQ", lab_.corregirIQ).b("bandaActiva", lab_.bandaActiva).cerrarObjeto();
    j.b("grabando", grabando_).n("segundosGrabados", fsActual_ > 0 ? bytesGrabados_ / 2.0 / fsActual_ : 0, 1);
    if (fichero_ && funcionando_) j.n("posicionFichero", fichero_->posicion(), 1).n("duracionFichero", fichero_->duracion, 1);
    const Frontal& f = frontal_;
    j.clave("frontal").abrirObjeto()
        .n("irrAntes", f.irrAntes, 2).n("irrDespues", f.irrDespues, 2).n("nuR", f.nuR, 7).n("nuI", f.nuI, 7)
        .n("picoADC", f.picoADC, 0).n("recorte", f.recorte, 8).n("rmsADC", f.rmsADC, 3).n("dcI", f.dcI, 6)
        .n("dcQ", f.dcQ, 6).i("perdidas", f.perdidas).n("cargaA", f.cargaA, 3).n("cargaB", f.cargaB, 3)
        .n("tiempoSenal", f.tiempoSenal, 1).i("usb", f.usb).i("usbMax", f.usbMax).i("usbRecientes", f.usbRecientes)
        .n("cascadaMin", f.cascadaMin, 2).n("cascadaMax", f.cascadaMax, 2).cerrarObjeto();
    j.clave("emisoras").abrirLista();
    for (const auto& e : emisoras_) {
        j.abrirObjeto().n("f", e.frecuencia, 0).n("nivel", e.nivelDB, 1).n("sobreSuelo", e.sobreSuelo, 1)
            .t("nombre", e.nombre);
        if (e.hayPI) j.t("pi", hex4(e.pi)); else j.clave("pi").nulo();
        if (e.pty >= 0) j.t("pty", DecodificadorRDS::nombresPTY[e.pty]); else j.t("pty", "");
        j.t("rt", e.rt).b("estereo", e.estereo).b("rds", e.rds).n("bler", e.bler, 4).n("mer", e.mer, 1)
            .n("desvioHz", e.desvioHz, 0).n("ppm", e.ppm, 1).n("pilotoHz", e.pilotoHz, 2)
            .n("fasePiloto", e.fasePiloto, 1).i("grupos", e.grupos).cerrarObjeto();
    }
    j.cerrarLista();
    j.n("suelo", sueloBanda_, 1).n("ppmConsenso", ppmConsenso_, 2).n("ppmDispersion", ppmDispersion_, 2);
    j.clave("pfb").abrirObjeto();
    if (pfb_ && funcionando_) {
        j.i("M", pfb_->m).i("K", pfb_->k).n("atenuacion", pfb_->atenuacion, 1).n("fsCanal", pfb_->fsCanal, 0);
        j.clave("respuesta").abrirLista();
        for (float v : pfbRespuesta_) j.numero(v, 1);
        j.cerrarLista();
    } else {
        j.i("M", 0);
    }
    j.cerrarObjeto();
    j.i("clientes", pub_ ? pub_->clientes() : 0);
    j.cerrarObjeto();
    return j.s;
}

void Receptor::publicarEstado() {
    if (!pub_ || pub_->clientes() == 0) return;
    pub_->publicar({Mensaje::ESTADO, std::make_shared<std::string>(estadoJSON()), true});
}

// ---------------------------------------------------------------------------------------------
// Hilo A: emisora

void Receptor::alAudio(const float* l, const float* r, int n, double fsAudio) {
    // Ganancia fija de salida (la de la app de Mac): el MPX va normalizado a 75 kHz = 1 y las emisoras dan picos de
    // audio de 1,2–1,4, así que con 0,6 quedan por debajo de 0,85 y el navegador no recorta.
    // Si estamos vigilando, el silencio entre transmisiones no lleva ruido al navegador.
    const bool enEspera =
        sondas_.activo && std::none_of(sondas_.activos.begin(), sondas_.activos.end(),
            [this](const auto& a) { return a.canal == sondas_.actual; });
    const float g = enEspera ? 0.f : 0.6f;
    float pico = picoBloque_;
    for (int k = 0; k < n; k++) {
        float a = l[k] * g, b = r[k] * g;
        if (!std::isfinite(a) || !std::isfinite(b)) noFinitas_++;
        pico = std::max({pico, std::fabs(a), std::fabs(b)});
    }
    picoBloque_ = pico;
    if (!pub_ || !pub_->quiereAudio()) return;
    EscritorBinario w;
    w.u8(Mensaje::AUDIO); w.u8(0); w.u16(0);
    w.f32(static_cast<float>(fsAudio));
    w.b.reserve(8 + 4 * static_cast<size_t>(n));
    for (int k = 0; k < n; k++) {
        float a = l[k] * g, b = r[k] * g;
        if (!std::isfinite(a)) a = 0;
        if (!std::isfinite(b)) b = 0;
        int16_t x = static_cast<int16_t>(std::lrint(std::min(1.f, std::max(-1.f, a)) * 32767));
        int16_t y = static_cast<int16_t>(std::lrint(std::min(1.f, std::max(-1.f, b)) * 32767));
        w.bytes(&x, 2);
        w.bytes(&y, 2);
    }
    pub_->publicar({Mensaje::AUDIO, std::make_shared<std::string>(std::move(w.b)), false});
}

void Receptor::publicarEspectro(const std::vector<float>& rf, const std::vector<float>& rfSuave) {
    const int nb = static_cast<int>(rf.size() / 2);
    double fc, fs;
    float cmin, cmax;
    {
        std::lock_guard<std::mutex> l(m_);
        fc = fc_; fs = fsActual_; cmin = frontal_.cascadaMin; cmax = frontal_.cascadaMax;
    }
    EscritorBinario w;
    w.u8(Mensaje::ESPECTRO); w.u8(0); w.u16(0);
    w.u32(static_cast<uint32_t>(nb));
    w.f64(fc); w.f64(fs);
    w.f32(cmin); w.f32(cmax);
    std::vector<int16_t> a(nb), b(nb);
    auto q = [](float v) { return static_cast<int16_t>(std::lrint(std::min(300.f, std::max(-300.f, v)) * 100)); };
    for (int k = 0; k < nb; k++) {
        a[k] = q(std::max(rf[2 * k], rf[2 * k + 1]));
        b[k] = q(std::max(rfSuave[2 * k], rfSuave[2 * k + 1]));
    }
    w.bytes(a.data(), nb * 2);
    w.bytes(b.data(), nb * 2);
    pub_->publicar({Mensaje::ESPECTRO, std::make_shared<std::string>(std::move(w.b)), false});
}

void Receptor::publicarEmisora() {
    CadenaEmisora& c = *cadena_;
    const DecodificadorRDS& d = c.datos;
    EscritorJSON j;
    j.abrirObjeto();
    j.n("frecuencia", c.frecuencia, 0).n("fsCanal", c.fs, 1).n("anchoCanal", canal_->anchoBanda, 0)
        .b("cmaActivo", c.cma.activo).i("cmaCentro", c.cma.centro).n("costeAntes", c.cma.costeEntrada, 5)
        .n("costeDespues", c.cma.costeSalida, 5).n("nivelCanalDB", c.nivelCanal, 2);
    if (c.hayRuido) j.n("snrRuido", c.snrRuido, 1); else j.clave("snrRuido").nulo();
    j.n("desviacionPico", c.desvPico, 2).b("pilotoEnganchado", c.pll.enganchado).n("pilotoAmplitud", c.pll.amplitud, 5)
        .n("pilotoFrecuencia", c.pll.frecuenciaMedia(), 4).n("pilotoCoherencia", c.pll.coherencia, 4)
        .n("pilotoJitter", c.pll.jitter(), 3).n("pllAnchoBanda", c.pll.anchoBanda, 1)
        .n("mezclaEstereo", c.estereo.separacionActiva(), 3).n("desvioPortadoraHz", c.desvioPortadora.valor, 1);
    double ppmPort = c.frecuencia > 0 ? -c.desvioPortadora.valor / c.frecuencia * 1e6 : NAN;
    double ppmPil = (c.pll.enganchado && c.pll.muestrasEnganchado > static_cast<long>(c.fs * 2))
                        ? -(c.pll.frecuenciaMedia() - 19'000) / 19'000 * 1e6 : NAN;
    double ppmRDS = d.sincronizado ? -(c.rds.tasaMedida() - DemoduladorRDS::tasaChip) / DemoduladorRDS::tasaChip * 1e6 : NAN;
    j.n("ppmPortadora", ppmPort, 2).n("ppmPiloto", ppmPil, 2).n("ppmRDS", ppmRDS, 2)
        .n("mer", c.rds.mer, 2).n("bloqueoCostas", c.rds.bloqueoCostas, 3).n("confianzaBifase", c.rds.confianzaBifase, 3)
        .n("tasaChip", c.rds.tasaMedida(), 4).n("relacionFasePiloto", c.rds.relacionFasePiloto, 2)
        .b("mezclaCoherente", c.rds.mezclandoConPiloto).n("nivelL", c.nivelL, 2).n("nivelR", c.nivelR, 2)
        .b("desenfasis", c.estereo.desenfasis).b("forzarMono", c.estereo.forzarMono)
        .b("usarFiltroAdaptado", c.rds.usarFiltroAdaptado).b("usarSincronismo", c.rds.usarSincronismo)
        .b("usarCostas", c.rds.usarCostas).b("usarPiloto", c.rds.usarPiloto);
    j.clave("rds").abrirObjeto().b("sincronizado", d.sincronizado);
    if (d.hayPI) j.t("pi", hex4(d.pi)); else j.clave("pi").nulo();
    j.t("pty", d.pty >= 0 ? DecodificadorRDS::nombresPTY[d.pty] : "").b("tp", d.tp).b("ta", d.ta)
        .t("psVisible", psVisible(d)).t("nombre", d.psEstable).t("rt", DecodificadorRDS::textoRT(d.rt, d.rtRecibido, 64))
        .t("rtCompleto", d.rtCompleto).t("hora", d.horaTexto()).n("bler", d.bler(), 4).i("bloques", d.bloques)
        .i("buenos", d.bloquesBuenos).i("corregidos", d.bloquesCorregidos).i("bitsCorregidos", d.bitsCorregidos)
        .i("grupos", d.grupos);
    j.clave("afs").abrirLista();
    for (int af : d.afs) j.numero(af / 1000.0, 1);
    j.cerrarLista();
    std::vector<std::pair<std::string, int>> rec(d.recuentoGrupos.begin(), d.recuentoGrupos.end());
    std::stable_sort(rec.begin(), rec.end(), [](auto& a, auto& b) { return a.second > b.second; });
    j.clave("recuento").abrirLista();
    for (auto& [tipo, n] : rec) j.abrirLista().texto(tipo).entero(n).cerrarLista();
    j.cerrarLista().cerrarObjeto();
    j.i("indiceBit", d.indiceBit);
    j.clave("marcas").abrirLista();
    for (const auto& [k, m] : d.marcas) j.abrirLista().entero(k).texto(m.nombre).entero(m.estado).cerrarLista();
    j.cerrarLista().cerrarObjeto();

    // Un módulo por panel: el resumen (escalares) y, de cada uno, sólo los bloques que dibuja. Lo que nadie tiene a
    // la vista no se calcula; las densidades decaen igual y las filas del MPX se vacían igual.
    auto quiere = [&](const char* id) { return pub_->quiereModulo(id); };
    if (quiere("fm.resumen")) pub_->publicar(ConstructorModulo("fm.resumen", j.s).mensaje("fm.resumen"));
    if (quiere("fm.canal")) {
        ConstructorModulo m("fm.canal", "{}");
        m.densidad(1, c.iqAntes, 40);
        m.densidad(2, c.iqDespues, 40);
        m.serie(10, c.cma.coeficientesDB());
        m.serie(11, c.cma.canalEstimadoDB(128));
        m.serie(12, c.costeHistA.ordenada());
        m.serie(13, c.costeHistD.ordenada());
        pub_->publicar(m.mensaje("fm.canal"));
    }
    if (quiere("fm.mpx")) {
        ConstructorModulo m("fm.mpx", "{}");
        m.serie(14, c.mpxSuave);
        m.filas(15, c.filasMPX);
        pub_->publicar(m.mensaje("fm.mpx"));
    }
    c.filasMPX.clear();
    if (quiere("fm.piloto")) {
        ConstructorModulo m("fm.piloto", "{}");
        m.serie(16, c.pll.fasorR.ordenada());
        m.serie(17, c.pll.fasorI.ordenada());
        m.serie(18, c.pll.errorFase.ordenada());
        pub_->publicar(m.mensaje("fm.piloto"));
    }
    if (quiere("fm.relojes")) {
        ConstructorModulo m("fm.relojes", "{}");
        m.densidad(6, c.gonio, 40);
        pub_->publicar(m.mensaje("fm.relojes"));
    }
    if (quiere("fm.costas")) {
        ConstructorModulo m("fm.costas", "{}");
        m.densidad(3, c.constPre, 40);
        m.densidad(4, c.constPost, 40);
        m.serie(21, c.rds.fasesCostas.ordenada());
        pub_->publicar(m.mensaje("fm.costas"));
    }
    if (quiere("fm.gardner")) {
        ConstructorModulo m("fm.gardner", "{}");
        m.densidad(5, c.ojo, 20);
        m.serie(19, c.rds.errorTiempo.ordenada());
        m.serie(20, c.rds.periodoHist.ordenada());
        pub_->publicar(m.mensaje("fm.gardner"));
    }
    if (quiere("fm.bloques")) {
        ConstructorModulo m("fm.bloques", "{}");
        m.octetos(22, d.bitsRecientes());
        pub_->publicar(m.mensaje("fm.bloques"));
    }
    c.decaer();
}

void Receptor::publicarAM() {
    CadenaAM& c = *cadenaAM_;
    double desvio = c.desvioHz();
    EscritorJSON j;
    j.abrirObjeto().n("frecuencia", c.frecuencia, 0).n("fsCanal", c.fs, 1).n("ancho", c.ancho, 0)
        .n("nivelDB", c.nivelDB, 2).b("enganchado", c.pll.enganchado).b("hayPortadora", c.hayPortadora)
        .n("coherencia", c.pll.coherencia, 3).n("desvioHz", desvio, 1)
        .n("ppm", c.frecuencia > 0 ? -desvio / c.frecuencia * 1e6 : NAN, 2).n("ppmReloj", c.ppmReloj, 2)
        .n("cnrDB", c.cnrDB, 1).n("indicePico", c.indicePico, 3).n("nivelAudioDB", c.nivelAudioDB, 1)
        .b("sincrono", c.sincrono).b("usandoSincrono", c.usandoSincrono).b("silenciado", !c.silenciador.abierto)
        .n("bn", c.pll.anchoBanda, 1).n("residuoHz", c.residuo, 1)
        .i("d1", canalFino_->d1).n("fs1", canalFino_->fs1, 0).i("coef1", canalFino_->coeficientes1)
        .i("coef2", canalFino_->coeficientes2)
        .b("mejoraActivo", c.mejora.activoAhora).n("mejoraAten", c.mejora.atenuacionDB, 1)
        .n("mejoraAgcDB", c.mejora.agcDB, 1).n("mejoraVad", c.mejora.vad, 2).n("mejoraClics", c.mejora.clicsPorSeg, 1);
    if (std::isnan(c.silenciador.umbralDB)) j.clave("umbral").nulo(); else j.n("umbral", c.silenciador.umbralDB, 1);
    j.cerrarObjeto();
    auto quiere = [&](const char* id) { return pub_->quiereModulo(id); };
    if (quiere("am.resumen")) pub_->publicar(ConstructorModulo("am.resumen", j.s).mensaje("am.resumen"));
    if (quiere("am.canal")) {
        ConstructorModulo m("am.canal", "{}");
        m.serie(40, c.espCanal.media);
        pub_->publicar(m.mensaje("am.canal"));
    }
    if (quiere("am.portadora")) {
        ConstructorModulo m("am.portadora", "{}");
        m.densidad(41, c.constelacion, 40);
        m.serie(42, c.pll.errorFase.ordenada());
        pub_->publicar(m.mensaje("am.portadora"));
    }
    if (quiere("am.audio")) {
        ConstructorModulo m("am.audio", "{}");
        m.serie(43, c.espAudio.media);
        pub_->publicar(m.mensaje("am.audio"));
    }
    if (quiere("am.deriva")) {
        ConstructorModulo m("am.deriva", "{}");
        m.serie(44, c.desvioHist.ordenada());
        m.serie(45, c.nivelHist.ordenada());
        pub_->publicar(m.mensaje("am.deriva"));
    }
    c.decaer();
}

void Receptor::publicarNFM() {
    CadenaNFM& c = *cadenaNFM_;
    const DecodificadorYSF& y = *c.ysf;
    double desvio = c.desvioHz();
    const std::string& repYsf = !y.downlink.empty() ? y.downlink : y.uplink;
    EscritorJSON j;
    j.abrirObjeto().n("frecuencia", c.frecuencia, 1).n("fsCanal", c.fs, 1).n("ancho", c.ancho, 0)
        .n("desviacion", c.desviacion, 0).n("nivelDB", c.nivelDB, 2).n("ruidoDB", c.ruidoDB, 1)
        .n("ruidoRefDB", c.ruidoRefDB, 1).n("quieting", c.ruidoRefDB - c.ruidoDB, 1).b("abierto", c.silenciador.abierto)
        .n("desvioHz", desvio, 1).n("ppm", c.frecuencia > 0 ? -desvio / c.frecuencia * 1e6 : NAN, 2)
        .n("ppmReloj", c.ppmReloj, 2).n("desvPicoHz", c.desvPicoHz, 0).n("nivelAudioDB", c.nivelAudioDB, 1)
        .n("subtono", c.subtono, 1).n("desvSubtonoHz", c.desvSubtonoHz, 0).b("desenfasis", c.desenfasis)
        .b("c4fm", c.c4fm).b("ysfActivo", y.activo).b("ysfBloqueado", y.bloqueado).b("ysfAudio", c.c4fmActivo())
        .t("ysfOrigen", y.origen).t("ysfRepetidor", repYsf).t("ysfModo", DecodificadorYSF::nombreDT(y.dt))
        .b("ysfVoip", y.voip).i("ysfDgId", y.dgId).n("ysfCorr", y.corrSinc, 3).n("ysfMer", y.merDB, 1)
        .n("residuoHz", c.residuo, 1).i("d1", canalFino_->d1).i("coef1", canalFino_->coeficientes1)
        .i("coef2", canalFino_->coeficientes2)
        .b("mejoraActivo", c.mejora.activoAhora).n("mejoraAten", c.mejora.atenuacionDB, 1)
        .n("mejoraAgcDB", c.mejora.agcDB, 1).n("mejoraVad", c.mejora.vad, 2).n("mejoraClics", c.mejora.clicsPorSeg, 1);
    if (std::isnan(c.silenciador.umbralDB)) j.clave("umbral").nulo(); else j.n("umbral", c.silenciador.umbralDB, 1);
    j.cerrarObjeto();
    auto quiere = [&](const char* id) { return pub_->quiereModulo(id); };
    if (quiere("nfm.resumen")) pub_->publicar(ConstructorModulo("nfm.resumen", j.s).mensaje("nfm.resumen"));
    if (quiere("nfm.canal")) {
        ConstructorModulo m("nfm.canal", "{}");
        m.serie(50, c.espCanal.media);
        pub_->publicar(m.mensaje("nfm.canal"));
    }
    if (quiere("nfm.discriminador")) {
        ConstructorModulo m("nfm.discriminador", "{}");
        m.serie(51, c.espDisc.media);
        pub_->publicar(m.mensaje("nfm.discriminador"));
    }
    if (quiere("nfm.subtono")) {
        ConstructorModulo m("nfm.subtono", "{}");
        m.serie(52, c.ctcss);
        pub_->publicar(m.mensaje("nfm.subtono"));
    }
    if (quiere("nfm.deriva")) {
        ConstructorModulo m("nfm.deriva", "{}");
        m.serie(53, c.desvioHist.ordenada());
        m.serie(54, c.ruidoHist.ordenada());
        pub_->publicar(m.mensaje("nfm.deriva"));
    }
    if (quiere("ysf.ojo")) {
        EscritorJSON jo;
        jo.abrirObjeto().b("activo", y.activo).b("bloqueado", y.bloqueado).b("audio", c.c4fmActivo())
            .t("modo", DecodificadorYSF::nombreDT(y.dt)).n("corr", y.corrSinc, 4).n("mer", y.merDB, 1)
            .n("baud", y.tasaMedida, 2).n("desvioHz", y.desvioEstimHz, 1).n("pasoHz", y.pasoEstimHz, 1)
            .i("tramas", y.tramasTotal).i("tramasOK", y.tramasOK).i("tramasMal", y.tramasCRCmal)
            .i("dchOK", y.dchOK).i("dchMal", y.dchMal).cerrarObjeto();
        ConstructorModulo m("ysf.ojo", jo.s);
        m.densidad(80, y.ojo, 18);
        m.serie(81, y.histSimbolos);
        pub_->publicar(m.mensaje("ysf.ojo"));
    }
    if (quiere("ysf.tramas")) {
        EscritorJSON jt;
        jt.abrirObjeto().b("activo", y.activo).b("bloqueado", y.bloqueado).b("audio", c.c4fmActivo())
            .i("fi", y.fi).t("fiTxt", DecodificadorYSF::nombreFI(y.fi))
            .i("dt", y.dt).t("modo", DecodificadorYSF::nombreDT(y.dt))
            .i("cm", y.cm).t("cmTxt", DecodificadorYSF::nombreCM(y.cm))
            .i("fn", y.fn).i("ft", y.ft).i("dgId", y.dgId).b("voip", y.voip).b("devEstrecha", y.devEstrecha)
            .t("origen", y.origen).t("destino", y.destino).t("radioId", y.radioId)
            .t("downlink", y.downlink).t("uplink", y.uplink)
            .t("rem1", y.rem1).t("rem2", y.rem2).t("rem3", y.rem3).t("rem4", y.rem4)
            .n("corr", y.corrSinc, 4).n("mer", y.merDB, 1).i("vitMet", y.ultimaMetVit).i("golayErr", y.ultimosErrGolay)
            .i("tramasOK", y.tramasOK).i("tramasMal", y.tramasCRCmal)
            .i("dchOK", y.dchOK).i("dchMal", y.dchMal)
            .i("bloquesVoz", y.bloquesVoz).i("erroresVoz", y.erroresFECVoz);
        jt.clave("llamadas").abrirLista();
        for (auto it = y.llamadas.rbegin(); it != y.llamadas.rend(); ++it) {
            jt.abrirObjeto().i("id", it->id).n("duracion", it->duracion, 1).t("origen", it->origen)
                .t("destino", it->destino).t("radioId", it->radioId).t("downlink", it->downlink)
                .t("uplink", it->uplink).t("modo", it->modo).b("voip", it->voip).i("dgId", it->dgId)
                .i("tramas", it->tramas).b("enCurso", it->enCurso).cerrarObjeto();
        }
        jt.cerrarLista().clave("tramas").abrirLista();
        for (auto it = y.tramas.rbegin(); it != y.tramas.rend(); ++it) {
            jt.abrirObjeto().i("num", it->num).n("t", it->t, 2).t("fi", DecodificadorYSF::nombreFI(it->fi))
                .t("dt", DecodificadorYSF::nombreDT(it->dt)).i("fn", it->fn).i("ft", it->ft)
                .i("dgId", it->dgId).b("voip", it->voip).b("crcOk", it->crcOk)
                .n("corr", it->corr, 3).i("vitMet", it->vitMet).i("golayErr", it->golayErr)
                .i("vchErr", it->vchErr).t("origen", it->origen).t("repetidor", it->repetidor).cerrarObjeto();
        }
        jt.cerrarLista().cerrarObjeto();
        pub_->publicar(ConstructorModulo("ysf.tramas", jt.s).mensaje("ysf.tramas"));
    }
    if (quiere("ysf.vocoder")) {
        EscritorJSON jv;
        jv.abrirObjeto().b("activo", y.activo).b("bloqueado", y.bloqueado)
            .t("modo", DecodificadorYSF::nombreDT(y.dt)).n("f0", y.f0Hz, 1).i("L", y.numArmonicos)
            .n("sonora", y.fraccionSonora, 3).i("err1", y.mbeErrs).i("err2", y.mbeErrs2)
            .i("bloquesVoz", y.bloquesVoz).i("erroresVoz", y.erroresFECVoz);
        jv.clave("voicing").abrirLista();
        for (int i = 0; i < y.numArmonicos; i++) jv.numero(y.voicing[static_cast<size_t>(i)], 0);
        jv.cerrarLista().clave("amplitudes").abrirLista();
        for (int i = 0; i < y.numArmonicos; i++) jv.numero(y.amplitudes[static_cast<size_t>(i)], 3);
        jv.cerrarLista().clave("histF0").abrirLista();
        auto hf = y.histF0.ordenada();
        for (float f : hf) jv.numero(f, 1);
        jv.cerrarLista().cerrarObjeto();
        pub_->publicar(ConstructorModulo("ysf.vocoder", jv.s).mensaje("ysf.vocoder"));
    }
    c.decaer();
}

namespace {
std::string hex6(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%06X", v);
    return b;
}
}  // namespace

/// ADS-B: el resumen cada 0,25 s, la lista de aviones cada 0,5 s, los mensajes nuevos cada 0,25 s (y los 80 últimos cada
/// 5 s, para el navegador que acaba de llegar), la gráfica del tráfico cada segundo y los pulsos de un mensaje cuando
/// cambia la captura (más o menos cada segundo).
void Receptor::publicarADSB() {
    CadenaADSB& c = *cadenaADSB_;
    const Trafico& tr = c.trafico;
    const double t = c.tiempo();
    auto quiere = [&](const char* id) { return pub_->quiereModulo(id); };
    if (quiere("adsb.resumen") && t - tResumen_ >= 0.25) {
        tResumen_ = t;
        int conPos = 0;
        for (const auto& [k, a] : tr.aviones) conPos += std::isfinite(a.lat);
        const auto& u = c.ultimoSegundo;
        EscritorJSON j;
        j.abrirObjeto().n("fsEntrada", c.fsEntrada, 0).n("fs", c.fs, 0).i("d", c.d).n("spc", c.spc, 3)
            .n("suelo", c.sueloDB, 1).n("umbral", c.umbralDB, 1).n("vecino", c.vecino, 1).n("callados", c.callados, 1)
            .i("aviones", static_cast<long>(tr.aviones.size())).i("conPosicion", conPos).b("receptor", tr.hayReceptor())
            .i("candidatosS", u.candidatos).i("preambulosS", u.preambulos).i("df17S", u.df17).i("df11S", u.df11)
            .i("vigilanciaS", u.vigilancia).i("commBS", u.commB).i("malosS", u.malos)
            .i("mensajes", c.numMensaje).i("preambulos", c.preambulos).i("limpios", tr.limpios)
            .i("corregidos", tr.corregidos).i("porDireccion", tr.porDireccion).i("porInterrogador", tr.porInterrogador)
            .i("malos", tr.malos).i("desconocidos", tr.desconocidos).i("commB", tr.commB)
            .i("commBAmbiguos", tr.commBAmbiguos).i("globales", tr.posicionesGlobales).i("locales", tr.posicionesLocales)
            .i("rechazadas", tr.posicionesRechazadas).n("t", t, 2).cerrarObjeto();
        pub_->publicar(ConstructorModulo("adsb.resumen", j.s).mensaje("adsb.resumen"));
    }
    if (quiere("adsb.aviones") && t - tAviones_ >= 0.5) {
        tAviones_ = t;
        EscritorJSON j;
        j.abrirObjeto().n("t", t, 2);
        tr.json(j, t);
        j.cerrarObjeto();
        pub_->publicar(ConstructorModulo("adsb.aviones", j.s).mensaje("adsb.aviones"));
    }
    if (quiere("adsb.mensajes") && t - tMensajes_ >= 0.25 && c.numMensaje != mensajeEnviado_) {
        tMensajes_ = t;
        // los nuevos; cada 5 s, los 80 últimos (el navegador quita los que ya tiene por su número)
        const bool todos = t - tMensajesTodos_ >= 5;
        if (todos) tMensajesTodos_ = t;
        const long desde = todos ? 0 : mensajeEnviado_;
        mensajeEnviado_ = c.numMensaje;
        EscritorJSON j;
        j.abrirObjeto().clave("lista").abrirLista();
        for (const auto& [n, m] : c.recientes) {
            if (n <= desde) continue;
            j.abrirObjeto().i("n", n).n("t", m.t, 3).i("df", m.df).t("icao", hex6(m.icao)).t("hex", m.hex())
                .t("paridad", MensajeModoS::nombreParidad(m.paridad)).i("bit", m.bitCorregido).t("tipo", m.tipo)
                .t("desc", m.descripcion).n("nivel", m.nivelDB, 1).n("snr", m.snrDB, 1).i("dudosos", m.dudosos)
                .cerrarObjeto();
        }
        j.cerrarLista().cerrarObjeto();
        pub_->publicar(ConstructorModulo("adsb.mensajes", j.s).mensaje("adsb.mensajes"));
    }
    if (quiere("adsb.trafico") && t - tTrafico_ >= 1) {
        tTrafico_ = t;
        ConstructorModulo m("adsb.trafico", "{}");
        m.serie(62, c.hPreambulos.ordenada());
        m.serie(63, c.hDF17.ordenada());
        m.serie(64, c.hDF11.ordenada());
        m.serie(65, c.hVigilancia.ordenada());
        m.serie(66, c.hCommB.ordenada());
        m.serie(67, c.hMalos.ordenada());
        m.serie(68, c.histNivel);
        pub_->publicar(m.mensaje("adsb.trafico"));
    }
    if (quiere("adsb.pulsos") && c.captura.numero != capturaEnviada_ && !c.captura.mag.empty()) {
        capturaEnviada_ = c.captura.numero;
        const auto& cp = c.captura;
        const MensajeModoS& m = cp.m;
        std::string bits;
        for (int i = 0; i < m.largo; i++) bits += m.bits[i] ? '1' : '0';
        EscritorJSON j;
        j.abrirObjeto().i("n", cp.numero).n("inicio", cp.inicio, 3).n("spc", c.spc, 4).n("fs", c.fs, 0)
            .n("suelo", c.sueloDB, 1).i("df", m.df).i("largo", m.largo).t("icao", hex6(m.icao)).t("hex", m.hex())
            .t("bits", bits).t("paridad", MensajeModoS::nombreParidad(m.paridad)).t("crc", hex6(m.crc))
            .t("recibida", hex6(m.recibida)).t("sindrome", hex6(m.sindrome)).i("bit", m.bitCorregido).t("tipo", m.tipo)
            .t("desc", m.descripcion).n("nivel", m.nivelDB, 1).n("snr", m.snrDB, 1).i("dudosos", m.dudosos)
            .n("t", m.t, 3).cerrarObjeto();
        ConstructorModulo mo("adsb.pulsos", j.s);
        mo.serie(60, cp.mag);
        mo.serie(61, cp.confianza);
        pub_->publicar(mo.mensaje("adsb.pulsos"));
    }
}

/// Las sondas usan el mismo detector que el escáner, pero conservan la ventana del HackRF.
void Receptor::vigilarSondas(const std::vector<float>& rf, double t, double fc, double fs, double ancho, double ppm) {
    if (sondas_.canales.empty()) return;
    auto d = sondas_.paso(rf.data(), static_cast<int>(rf.size()), fc, fs, ancho, ppm, t);
    if (d.tipo == Escaner::Decision::SINTONIZAR) {
        double anterior;
        {
            std::lock_guard<std::mutex> g(m_);
            anterior = frecuencia_;
            frecuencia_ = d.f;
        }
        if (std::fabs(anterior - d.f) >= 1) sintonizarCadena(d.f, fc);
    }
    EscritorJSON j;
    j.abrirObjeto().clave("activos").abrirLista();
    for (const auto& a : sondas_.activos)
        j.abrirObjeto().n("f", sondas_.canales[a.canal].f, 1).n("nivel", a.nivel, 1).cerrarObjeto();
    j.cerrarLista().clave("enVentana").abrirLista();
    for (int k : sondas_.enVentana) j.numero(sondas_.canales[k].f, 1);
    j.cerrarLista().clave("actual");
    if (sondas_.actual >= 0) j.numero(sondas_.canales[sondas_.actual].f, 1); else j.nulo();
    j.cerrarObjeto();
    std::lock_guard<std::mutex> g(m_);
    sondasResumen_ = std::move(j.s);
}

/// Canales fijos o de referencia de la banda NFM activa: mide sus niveles RF en el espectro y recoge qué canales
/// activos tienen el silenciador abierto ahora mismo.
void Receptor::medirCanalesBanda(const std::vector<float>& rf, double t, double fc, double fs, double ancho, double ppm) {
    if (canales_.canales.empty()) return;
    canales_.paso(rf.data(), static_cast<int>(rf.size()), fc, fs, ancho, ppm, t);
    EstadoCanalesBanda est;
    est.niveles = canales_.niveles;
    for (const auto& a : canales_.activos) est.activos.insert(a.canal);
    std::lock_guard<std::mutex> g(m_);
    est.banda = bandaCanalesId_;
    if (multiNFMActivo_ && mezcladorNFM_) {
        est.abiertos = mezcladorNFM_->abiertos();
        est.c4fm = mezcladorNFM_->c4fm();
    } else if (!silencioNFMActivo_ && !escCfg_.activo && cadenaNFM_) {
        const int idx = indiceCanalEfectivo(est.banda, frecuencia_);
        if (idx >= 0) {
            if (cadenaNFM_->silenciador.abierto) est.abiertos.insert(idx);
            if (cadenaNFM_->ysf && cadenaNFM_->ysf->activo) est.c4fm[idx] = cadenaNFM_->ysf->origen;
        }
    }
    canalesEstado_ = std::move(est);
}

/// En el hilo A, con cada espectro de banda ancha: el escáner vigila sus canales y decide.
void Receptor::escanear(const std::vector<float>& rf, double t) {
    tA_ = t;
    double fc, fs = fsActual_;
    {
        std::lock_guard<std::mutex> g(m_);
        fc = fc_;
    }
    double ancho = cadenaNFM_ ? cadenaNFM_->ancho : cadenaAM_->ancho;
    double ppm = cadenaNFM_ ? cadenaNFM_->ppmReloj : cadenaAM_->ppmReloj;
    if (cadenaAM_) vigilarSondas(rf, t, fc, fs, ancho, ppm);
    if (cadenaNFM_) medirCanalesBanda(rf, t, fc, fs, ancho, ppm);
    if (escaner_.canales.empty() || sondas_.activo) return;
    Escaner::Decision d = escaner_.paso(rf.data(), static_cast<int>(rf.size()), fc, fs, ancho, ppm, t);
    // Una portadora sin modulación es una espuria: si la mediana del nivel del audio entre los 2 y los 7 s de llegar
    // queda por debajo de −30 dB, se excluye. La mediana, no el máximo: la adquisición del lazo deja un transitorio en
    // los primeros segundos, y la voz, aun con pausas, la sube a −25..−10 dB. Una portadora débil (C/N de unos 10 dB)
    // da ese ruido aunque no lleve nada: a ésa sólo la saca la regla del tiempo.
    if (escaner_.activo && escaner_.actual >= 0) {
        if (escaner_.actual != canalVigilado_) {
            canalVigilado_ = escaner_.actual;
            tVigilado_ = t;
            audioVigilado_.clear();
            vigiladoDecidido_ = false;
            abrioVigilado_ = false;
        }
        // En FM estrecha, además: si el silenciador no abre en 2,5 s (o el quieting no pasa de 6 dB, sin silenciador),
        // la señal no se puede leer: una portadora débil o una espuria, que dan ruido y no se distinguen de la voz.
        if (cadenaNFM_) {
            const CadenaNFM& c = *cadenaNFM_;
            bool abre = std::isnan(c.silenciador.umbralDB) ? c.ruidoRefDB - c.ruidoDB > 6 : c.silenciador.abierto;
            if (t - tVigilado_ > 0.5 && abre) abrioVigilado_ = true;
            if (t - tVigilado_ > 2.5 && !abrioVigilado_ && !vigiladoDecidido_) {
                vigiladoDecidido_ = true;
                bitacora::escribir("escáner: " + bitacora::mhz(escaner_.canales[escaner_.actual].f) +
                                   " no abre el silenciador: se excluye");
                escaner_.excluir(escaner_.actual);
                canalVigilado_ = -1;
            }
        }
        if (canalVigilado_ >= 0 && t - tVigilado_ > 2)
            audioVigilado_.push_back(cadenaNFM_ ? cadenaNFM_->nivelAudioDB : cadenaAM_->nivelAudioDB);
        if (canalVigilado_ >= 0 && t - tVigilado_ > 7 && !vigiladoDecidido_) {
            vigiladoDecidido_ = true;
            std::string f = bitacora::mhz(escaner_.canales[escaner_.actual].f);
            std::vector<float> v = audioVigilado_;
            std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
            double mediana = v.empty() ? 0 : v[v.size() / 2];
            if (mediana < -30) {
                bitacora::escribir("escáner: " + f + " es una portadora sin modulación (audio, mediana " + num(mediana, 0) +
                                   " dB): se excluye");
                escaner_.excluir(escaner_.actual);
                canalVigilado_ = -1;
            } else {
                bitacora::escribir("escáner: " + f + " lleva modulación (audio, mediana " + num(mediana, 0) + " dB)");
            }
        }
    } else {
        canalVigilado_ = -1;
    }
    if (d.tipo == Escaner::Decision::SINTONIZAR) {
        sintonizarCadena(d.f, fc);
        std::lock_guard<std::mutex> g(m_);
        frecuencia_ = d.f;
    } else if (d.tipo == Escaner::Decision::VENTANA && dispositivo_) {
        recentrar(d.centro, d.f);
    }
    auto canal = [&](EscritorJSON& j, int k, float nivel) {
        j.abrirObjeto().n("f", escaner_.canales[k].f, 1).t("nombre", escaner_.canales[k].nombre).n("nivel", nivel, 1)
            .i("i", k).cerrarObjeto();
    };
    EscritorJSON j;
    j.abrirObjeto().b("activo", escaner_.activo).i("canales", static_cast<long>(escaner_.canales.size()))
        .i("ventanas", static_cast<long>(escaner_.centros.size())).i("ventana", static_cast<long>(escaner_.ventana))
        .i("enVentana", static_cast<long>(escaner_.enVentana.size()))
        .i("excluidos", static_cast<long>(escaner_.excluidos.size())).clave("actual");
    if (escaner_.actual >= 0) canal(j, escaner_.actual, escaner_.nivelActual); else j.nulo();
    j.clave("activos").abrirLista();
    for (size_t k = 0; k < escaner_.activos.size() && k < 24; k++) canal(j, escaner_.activos[k].canal, escaner_.activos[k].nivel);
    j.cerrarLista().clave("marcas").abrirLista();
    if (escaner_.enVentana.size() <= 400)
        for (int k : escaner_.enVentana) j.numero(escaner_.canales[k].f, 0);
    j.cerrarLista().cerrarObjeto();
    std::lock_guard<std::mutex> g(m_);
    escResumen_ = std::move(j.s);
}

namespace {
/// Escalera de ganancias del HackRF, de menos a más (amplificador, LNA, VGA). Primero sube el LNA, hasta 32 dB, con el
/// VGA entre 16 y 22: la primera etapa es la que fija el ruido, y el VGA no amplifica el de las anteriores sin necesidad.
/// Luego el VGA hasta 40; luego el amplificador de entrada (unos 11 dB), con el VGA más bajo para no dar un salto; y al
/// final el LNA a 40 y el VGA hasta 62. Cada peldaño sube 2 dB: el LNA va de 8 en 8, y el VGA rellena los huecos (con
/// peldaños de 8 dB el automático no podía corregir 3 dB y se quedaba a 1 dB de saturar).
struct Peldano {
    bool amp;
    uint32_t lna, vga;
    int total() const { return (amp ? 11 : 0) + static_cast<int>(lna + vga); }
};
const std::vector<Peldano>& escaleraGanancias() {
    static const std::vector<Peldano> e = [] {
        std::vector<Peldano> v;
        for (uint32_t l = 0; l <= 24; l += 8)
            for (uint32_t g = 16; g <= 22; g += 2) v.push_back({false, l, g});
        for (uint32_t g = 16; g <= 40; g += 2) v.push_back({false, 32, g});
        for (uint32_t g = 30; g <= 40; g += 2) v.push_back({true, 32, g});
        for (uint32_t g = 34; g <= 62; g += 2) v.push_back({true, 40, g});
        return v;
    }();
    return e;
}
}  // namespace

/// Ganancia automática: lleva el pico del ADC (de 8 bits: 0–128) a unos 90, moviéndose por la escalera. Si satura (pico
/// en 127 o muestras recortadas), baja 8 dB de golpe; si no, corrige lo que falte, de −12 a +6 dB por paso, y deja de
/// tocar cuando el pico queda a menos de 2 dB de 90 (entre 71 y 113: al menos 1 dB de margen hasta el fondo de escala).
void Receptor::autoGanancia(float picoADC, double fraccionRecorte) {
    uint32_t vga, lna;
    bool amp;
    {
        std::lock_guard<std::mutex> l(m_);
        vga = vga_; lna = lna_; amp = amp_;
    }
    if (picoADC <= 0) return;   // sin muestras todavía (justo al arrancar): no hay nada que medir
    int deseo;
    if (fraccionRecorte > 2e-5 || picoADC >= 127) {
        deseo = -8;
    } else {
        double d = 20 * std::log10(90.0 / std::max(1.0f, picoADC));
        if (std::fabs(d) < 2) return;
        deseo = static_cast<int>(std::lround(std::clamp(d, -12.0, 6.0)));
    }
    const auto& e = escaleraGanancias();
    const int total = (amp ? 11 : 0) + static_cast<int>(lna + vga);
    size_t nuevo = 0;
    for (size_t k = 1; k < e.size(); k++)
        if (std::abs(e[k].total() - (total + deseo)) < std::abs(e[nuevo].total() - (total + deseo))) nuevo = k;
    const Peldano& p = e[nuevo];
    if (p.amp == amp && p.lna == lna && p.vga == vga) return;
    bitacora::escribir("autoganancia: LNA " + std::to_string(lna) + " VGA " + std::to_string(vga) + " amp " + (amp ? "sí" : "no") +
                       " → LNA " + std::to_string(p.lna) + " VGA " + std::to_string(p.vga) + " amp " + (p.amp ? "sí" : "no") +
                       " (pico ADC " + std::to_string(static_cast<int>(picoADC)) + ", recorte " + num(fraccionRecorte, 6) + ")");
    {
        std::lock_guard<std::mutex> l(m_);
        lna_ = p.lna; vga_ = p.vga; amp_ = p.amp;
    }
    try { if (dispositivo_) dispositivo_->ganancias(p.lna, p.vga, p.amp); } catch (const ErrorRadio&) {}
}

void Receptor::bucleA() {
    std::vector<int8_t> raw(bloque);
    BufF chR(1 << 16), chI(1 << 16), mixBuf(1 << 16);
    std::vector<float> rf(8192, -120.f), rfSuave(8192, -120.f);
    const double fs = fsActual_;
    const bool am = cadenaAM_ != nullptr, nfm = cadenaNFM_ != nullptr, adsb = cadenaADSB_ != nullptr;
    double t = 0, proxInstantanea = 0, proxEstado = 0, proxGanancia = 0, proxParte = 1, proxLatido = 60, proxHito = 1,
           proxCadena = 0;
    double carga = 0;
    long latUSB = 0, latPerdidas = anilloA_.perdidos();
    float cmin = -100, cmax = -40;
    std::deque<long> historialUSB;
    long antUSB = 0, antPerdidas = anilloA_.perdidos(), antNoFinitas = 0, antCMA = 0;
    bool antEnganchado = false, antSincronizado = false;
    while (seguir_) {
        ejecutarOrdenes(true);
        if (anilloA_.disponibles() < static_cast<long>(bloque)) { avisoA_.esperar(); continue; }
        size_t bytes = anilloA_.leer(raw.data(), bloque);
        int n = static_cast<int>(bytes / 2);
        if (grabacion_) {
            std::fwrite(raw.data(), 1, bytes, grabacion_);
            bytesGrabados_ += static_cast<long>(bytes);
        }
        double t0 = ahora();
        banda_->procesar(raw.data(), n);
        Espectrometro& esp = banda_->espectro();
        if (esp.tramas() >= 16) {
            if (static_cast<int>(rf.size()) != esp.n()) { rf.assign(esp.n(), -120.f); rfSuave = rf; }
            esp.volcar(rf.data());
            for (size_t k = 0; k < rf.size(); k++) rfSuave[k] += 0.3f * (rf[k] - rfSuave[k]);
            if (pub_->clientes() > 0) publicarEspectro(rf, rfSuave);
            if (canalFino_) escanear(rf, t);
        }
        if (adsb) {
            cadenaADSB_->procesar(banda_->i(), banda_->q(), n);
        } else if (nfm) {
            int c = canalFino_->procesar(banda_->i(), banda_->q(), n, chR.p, chI.p);
            if (demas_) c = demas_->procesar(chR.p, chI.p, c, chR.p, chI.p);
            cadenaNFM_->procesar(chR.p, chI.p, c);
            if (multiNFMActivo_ && mezcladorNFM_) {
                if (mezcladorNFM_->vacio()) {
                    mixBuf.asegurar(static_cast<size_t>(c));
                    mixBuf.ceros(static_cast<size_t>(c));
                    alAudio(mixBuf.p, mixBuf.p, c, cadenaNFM_->fs);
                } else {
                    int m = mezcladorNFM_->procesar(banda_->i(), banda_->q(), n, mixBuf.p);
                    if (m > 0) alAudio(mixBuf.p, mixBuf.p, m, mezcladorNFM_->fsAudio());
                }
            }
        } else if (am) {
            int c = canalFino_->procesar(banda_->i(), banda_->q(), n, chR.p, chI.p);
            if (demas_) c = demas_->procesar(chR.p, chI.p, c, chR.p, chI.p);
            cadenaAM_->procesar(chR.p, chI.p, c);
        } else {
            int c = canal_->procesar(banda_->i(), banda_->q(), n, chR.p, chI.p);
            if (demas_) c = demas_->procesar(chR.p, chI.p, c, chR.p, chI.p);
            cadena_->procesar(chR.p, chI.p, c);
        }
        double dur = n / fs;
        carga += 0.05 * ((ahora() - t0) / dur - carga);
        t += dur;
        // Para la pantalla: las primeras muestras, los primeros enganches de cada arranque y un parte por minuto
        if (!avisoMuestras_) {
            avisoMuestras_ = true;
            bitacora::avisar("primeras muestras procesadas, a los " + num(ahora() - tArranque_, 2) + " s de arrancar");
        }
        if (adsb && t >= proxHito && !avisoPosicion_) {
            proxHito = t + 1;
            const CadenaADSB& cad = *cadenaADSB_;
            if (!avisoADSB_ && !cad.recientes.empty()) {
                avisoADSB_ = true;
                const MensajeModoS& m = cad.recientes.back().second;
                bitacora::avisar("ADS-B: primer mensaje válido (DF" + std::to_string(m.df) + " de " + hex6(m.icao) + ") a los " +
                                 num(ahora() - tArranque_, 1) + " s");
            }
            for (const auto& [k, a] : cad.trafico.aviones) {
                if (!std::isfinite(a.lat)) continue;
                avisoPosicion_ = true;
                bitacora::avisar("ADS-B: primer avión con posición, " + (a.vuelo.empty() ? hex6(a.icao) : a.vuelo) + " (" +
                                 std::to_string(cad.trafico.aviones.size()) + " aviones a la vista)");
                break;
            }
        }
        if (t >= proxLatido) {
            proxLatido = t + 60;
            long usb = 0, usbMax = 0;
            if (dispositivo_) dispositivo_->desbordamientos(usb, usbMax);
            long per = anilloA_.perdidos();
            bitacora::avisar(latido(carga, usb - latUSB, per - latPerdidas));
            latUSB = usb;
            latPerdidas = per;
        }
        if (t >= proxCadena) {
            proxCadena = t + 1;
            if (pub_->clientes() > 0 && pub_->quiereModulo("cadena")) publicarCadena();
        }
        if (t >= proxInstantanea) {
            proxInstantanea = t + 1.0 / 30;
            if (adsb) {
                if (pub_->clientes() > 0) publicarADSB();
            } else if (nfm) {
                if (pub_->clientes() > 0) publicarNFM();
                else cadenaNFM_->decaer();
            } else if (am) {
                if (pub_->clientes() > 0) publicarAM();
                else cadenaAM_->decaer();
            } else {
                if (pub_->clientes() > 0) publicarEmisora();
                else cadena_->decaer();
            }
        }
        if (t >= proxEstado) {
            proxEstado = t + 0.25;
            // escala de la cascada: del suelo (percentil 20) al pico (percentil 99,75)
            std::vector<float> ord = rfSuave;
            std::sort(ord.begin(), ord.end());
            float suelo = ord[ord.size() / 5], pico = ord[ord.size() - 1 - ord.size() / 400];
            cmin += 0.3f * ((suelo - 4) - cmin);
            cmax += 0.3f * (std::max(pico + 2, suelo + 30) - cmax);
            long usb = 0, usbMax = 0;
            bool hayUSB = dispositivo_ && dispositivo_->desbordamientos(usb, usbMax);
            if (hayUSB) { historialUSB.push_back(usb); if (historialUSB.size() > 20) historialUSB.pop_front(); }
            {
                std::lock_guard<std::mutex> l(m_);
                Frontal& f = frontal_;
                f.irrAntes = banda_->irrAntes; f.irrDespues = banda_->irrDespues;
                f.nuR = banda_->nuR; f.nuI = banda_->nuI;
                f.picoADC = banda_->picoADC; f.recorte = banda_->fraccionRecorte; f.rmsADC = banda_->rmsADC;
                f.dcI = banda_->dcI; f.dcQ = banda_->dcQ;
                f.perdidas = anilloA_.perdidos();
                f.cargaA = carga;
                f.tiempoSenal = t;
                f.cascadaMin = cmin; f.cascadaMax = cmax;
                if (hayUSB) {
                    f.usb = usb; f.usbMax = usbMax;
                    f.usbRecientes = historialUSB.back() - historialUSB.front();
                }
            }
            publicarEstado();
        }
        if (t >= proxParte && am) {
            proxParte = t + 1;
            CadenaAM& cad = *cadenaAM_;
            long usb = 0, usbMax = 0;
            if (dispositivo_) dispositivo_->desbordamientos(usb, usbMax);
            long per = anilloA_.perdidos();
            if (cad.pll.enganchado != antEnganchado)
                bitacora::escribir(std::string("AM: portadora ") + (cad.pll.enganchado ? "enganchada" : "DESENGANCHADA"));
            if (cad.pll.enganchado && !avisoPortadora_) {
                avisoPortadora_ = true;
                bitacora::avisar("AM: portadora enganchada en " + bitacora::mhz(cad.frecuencia));
            }
            {
                std::lock_guard<std::mutex> l(m_);
                ppmReloj_ = cad.ppmReloj;
            }
            bitacora::escribir(
                "parte AM t=" + num(t, 0) + " s · " + bitacora::mhz(cad.frecuencia) + " · canal " + num(cad.nivelDB, 1) +
                " dBFS · portadora " + (cad.pll.enganchado ? num(cad.desvioHz(), 1) + " Hz" : std::string("no")) +
                " · C/N " + num(cad.cnrDB, 1) + " dB · m pico " + num(100 * cad.indicePico, 0) + " % · " +
                (cad.usandoSincrono ? "síncrono" : "envolvente") + (cad.silenciador.abierto ? "" : " (silenciado)") +
                " · reloj " + num(cad.ppmReloj, 2) + " ppm · audio pico " + num(picoBloque_, 2) + " no finitas +" +
                std::to_string(noFinitas_ - antNoFinitas) + " · USB +" + std::to_string(usb - antUSB) +
                " perdidas A +" + std::to_string(per - antPerdidas) + " · carga A " + num(100 * carga, 0) +
                " % · clientes " + std::to_string(pub_->clientes()) + (pub_->quiereAudio() ? " (con audio)" : ""));
            picoBloque_ = 0;
            antUSB = usb; antPerdidas = per; antNoFinitas = noFinitas_;
            antEnganchado = cad.pll.enganchado;
        }
        if (t >= proxParte && nfm) {
            proxParte = t + 1;
            CadenaNFM& cad = *cadenaNFM_;
            long usb = 0, usbMax = 0;
            if (dispositivo_) dispositivo_->desbordamientos(usb, usbMax);
            long per = anilloA_.perdidos();
            if (cad.silenciador.abierto != antEnganchado)
                bitacora::escribir(std::string("NFM: silenciador ") + (cad.silenciador.abierto ? "abierto" : "cerrado") +
                                   " en " + bitacora::mhz(cad.frecuencia));
            {
                std::lock_guard<std::mutex> l(m_);
                ppmReloj_ = cad.ppmReloj;
            }
            bitacora::escribir(
                "parte NFM t=" + num(t, 0) + " s · " + bitacora::mhz(cad.frecuencia) + " · canal " + num(cad.nivelDB, 1) +
                " dBFS · quieting " + num(cad.ruidoRefDB - cad.ruidoDB, 1) + " dB · Δf " + num(cad.desvioHz(), 0) +
                " Hz · desv. pico " + num(cad.desvPicoHz, 0) + " Hz · subtono " +
                (cad.subtono > 0 ? num(cad.subtono, 1) + " Hz" : std::string("no")) +
                (cad.ysf && cad.ysf->activo
                     ? (" · C4FM " + std::string(DecodificadorYSF::nombreDT(cad.ysf->dt)) +
                        (cad.ysf->origen.empty() ? "" : " " + cad.ysf->origen))
                     : std::string("")) +
                (cad.silenciador.abierto ? "" : " (silenciado)") + " · reloj " + num(cad.ppmReloj, 2) +
                " ppm · audio pico " + num(picoBloque_, 2) + " no finitas +" + std::to_string(noFinitas_ - antNoFinitas) +
                " · USB +" + std::to_string(usb - antUSB) + " perdidas A +" + std::to_string(per - antPerdidas) +
                " · carga A " + num(100 * carga, 0) + " % · escáner " + (escaner_.activo ? "sí" : "no") + " · clientes " +
                std::to_string(pub_->clientes()));
            picoBloque_ = 0;
            antUSB = usb; antPerdidas = per; antNoFinitas = noFinitas_;
            antEnganchado = cad.silenciador.abierto;
        }
        if (t >= proxParte && adsb) {
            proxParte = t + 10;
            const CadenaADSB& cad = *cadenaADSB_;
            const Trafico& tr = cad.trafico;
            long usb = 0, usbMax = 0;
            if (dispositivo_) dispositivo_->desbordamientos(usb, usbMax);
            long per = anilloA_.perdidos();
            int conPos = 0;
            for (const auto& [k, a] : tr.aviones) conPos += std::isfinite(a.lat);
            const auto& u = cad.ultimoSegundo;
            bitacora::escribir(
                "parte ADS-B t=" + num(t, 0) + " s · ruido " + num(cad.sueloDB, 1) + " dBFS · último segundo: " +
                std::to_string(u.candidatos) + " candidatos, " + std::to_string(u.preambulos) + " preámbulos, DF17 " +
                std::to_string(u.df17) + ", DF11 " + std::to_string(u.df11) + ", DF0/4/5 " + std::to_string(u.vigilancia) +
                ", DF20/21 " + std::to_string(u.commB) + ", malos " + std::to_string(u.malos) + " · total " +
                std::to_string(cad.numMensaje) + " (corregidos " + std::to_string(tr.corregidos) + ") · aviones " +
                std::to_string(tr.aviones.size()) + " (" + std::to_string(conPos) + " con posición) · USB +" +
                std::to_string(usb - antUSB) + " perdidas A +" + std::to_string(per - antPerdidas) + " · carga A " +
                num(100 * carga, 0) + " % · clientes " + std::to_string(pub_->clientes()));
            antUSB = usb; antPerdidas = per;
        }
        if (t >= proxParte && !am && !nfm && !adsb) {
            proxParte = t + 1;
            CadenaEmisora& cad = *cadena_;
            long usb = 0, usbMax = 0;
            if (dispositivo_) dispositivo_->desbordamientos(usb, usbMax);
            long per = anilloA_.perdidos();
            long rc = cad.cma.reinicios;
            if (rc != antCMA) bitacora::escribir("CMA: " + std::to_string(rc - antCMA) + " reinicios por divergencia");
            if (cad.pll.enganchado != antEnganchado)
                bitacora::escribir(std::string("piloto ") + (cad.pll.enganchado ? "enganchado" : "DESENGANCHADO"));
            if (cad.datos.sincronizado != antSincronizado)
                bitacora::escribir(std::string("RDS ") + (cad.datos.sincronizado ? "sincronizado" : "sin sincronismo"));
            double frec, fc;
            {
                std::lock_guard<std::mutex> l(m_);
                frec = frecuencia_; fc = fc_;
            }
            if (cad.pll.enganchado && !avisoPiloto_) {
                avisoPiloto_ = true;
                bitacora::avisar("FM: piloto enganchado en " + bitacora::mhz(frec) + " (estéreo)");
            }
            if (cad.datos.sincronizado && !avisoRDS_) {
                avisoRDS_ = true;
                bitacora::avisar("FM: RDS sincronizado en " + bitacora::mhz(frec));
            }
            bitacora::escribir(
                "parte t=" + num(t, 0) + " s · " + bitacora::mhz(frec) + " (centro " + bitacora::mhz(fc) + ") · canal " +
                num(cad.nivelCanal, 1) + " dB · piloto " +
                (cad.pll.enganchado ? num(cad.pll.frecuenciaMedia(), 2) + " Hz" : std::string("no")) + " · RDS " +
                (cad.datos.sincronizado ? "sí" : "no") + " BLER " + num(100 * cad.datos.bler(), 0) + " % MER " +
                num(cad.rds.mer, 1) + " dB · audio L/R " + num(cad.nivelL, 1) + "/" + num(cad.nivelR, 1) + " dB pico " +
                num(picoBloque_, 2) + " no finitas +" + std::to_string(noFinitas_ - antNoFinitas) + " · USB +" +
                std::to_string(usb - antUSB) + " perdidas A +" + std::to_string(per - antPerdidas) + " · carga A " +
                num(100 * carga, 0) + " % · clientes " + std::to_string(pub_->clientes()) +
                (pub_->quiereAudio() ? " (con audio)" : ""));
            picoBloque_ = 0;
            antUSB = usb; antPerdidas = per; antNoFinitas = noFinitas_; antCMA = rc;
            antEnganchado = cad.pll.enganchado;
            antSincronizado = cad.datos.sincronizado;
        }
        if (gananciaAuto_ && dispositivo_ && t >= proxGanancia) {
            proxGanancia = t + 0.6;
            autoGanancia(banda_->picoADC, banda_->fraccionRecorte);
        }
    }
}

/// Los datos del diagrama de la pestaña «Cadena» (en el hilo A, una vez por segundo si alguien la mira): por cada bloque
/// con números, sus tasas, su diezmado, sus coeficientes y, en los filtros diezmadores, su respuesta de 0 a fs/2 (con lo
/// roto, tal como está) y lo que atenúa como mínimo a partir de fs_sal − paso: lo que se pliega sobre la banda útil
/// (±paso) al diezmar. Lo que cae entre fs_sal/2 y fs_sal − paso se pliega sobre la transición, que no se usa.
/// Los textos, la disposición y a qué panel lleva cada bloque están en web/cadena.js.
void Receptor::publicarCadena() {
    EscritorJSON j;
    j.abrirObjeto().t("modo", nombreModo(modo_)).clave("b").abrirObjeto();
    auto filtro = [&](const char* id, const std::vector<float>& h, double fe, double fsal, int d, double paso, bool sinFiltro) {
        j.clave(id).abrirObjeto().n("fe", fe, 0).n("fsal", fsal, 0).i("d", d).n("paso", paso, 0)
            .i("taps", sinFiltro ? 0 : static_cast<long>(h.size())).b("sinFiltro", sinFiltro);
        if (d > 1 || h.size() > 1) {
            const int puntos = 240;
            auto r = diseno::respuesta(h, fe, fe / 2, puntos);
            float peor = -400;
            for (int k = 0; k < puntos; k++)
                if (k * fe / 2 / (puntos - 1) >= fsal - paso) peor = std::max(peor, r[k]);
            j.n("rechazo", -peor, 1).clave("resp").abrirLista();
            for (float v : r) j.numero(std::max(-140.f, v), 1);
            j.cerrarLista();
        }
        j.cerrarObjeto();
    };
    const double fs = fsActual_;
    j.clave("adc").abrirObjeto().n("fs", modo_ == Modo::BARRIDO ? CadenaBarrido::FS : fs, 0).i("bits", rotura_.bits).cerrarObjeto();
    if (canal_) {
        j.clave("mezcla").abrirObjeto().n("fs", fs, 0).n("rejilla", 1000, 0).n("desplazamiento", canal_->desplazamientoHz(), 0).cerrarObjeto();
        filtro("dec1", canal_->coeficientes(1), fs, canal_->fs1, canal_->d1, canal_->paso(1), rotura_.sinAntialias[1]);
        filtro("canal", canal_->coeficientes(2), canal_->fs1, canal_->fs2, 5, canal_->paso(2), rotura_.sinAntialias[2]);
        j.clave("demas").abrirObjeto().n("fs", canal_->fs2, 0).i("k", demas_ ? demas_->k : 1).cerrarObjeto();
        if (cadena_) j.clave("estereo").abrirObjeto().n("fsAudio", cadena_->estereo.fsAudio, 0).cerrarObjeto();
    } else if (canalFino_) {
        j.clave("mezcla").abrirObjeto().n("fs", fs, 0).n("rejilla", 100, 0).n("desplazamiento", canalFino_->desplazamientoHz(), 0).cerrarObjeto();
        filtro("dec1", canalFino_->coeficientes(1), fs, canalFino_->fs1, canalFino_->d1, canalFino_->paso(1), rotura_.sinAntialias[1]);
        filtro("dec2", canalFino_->coeficientes(2), canalFino_->fs1, canalFino_->fs2, canalFino_->d2, canalFino_->paso(2), rotura_.sinAntialias[2]);
        j.clave("demas").abrirObjeto().n("fs", canalFino_->fs2, 0).i("k", demas_ ? demas_->k : 1).cerrarObjeto();
        if (cadenaAM_) j.clave("filtro").abrirObjeto().n("ancho", cadenaAM_->ancho, 0).n("fs", cadenaAM_->fs, 0).cerrarObjeto();
        if (cadenaNFM_) {
            j.clave("filtro").abrirObjeto().n("ancho", cadenaNFM_->ancho, 0).n("fs", cadenaNFM_->fs, 0).cerrarObjeto();
            const DecodificadorYSF& y = *cadenaNFM_->ysf;
            filtro("ysf_rrc", y.coeficientesRRC(), y.fs, y.fs, 1, 2'400.0, false);
            j.clave("ysf_sinc").abrirObjeto().b("bloqueado", y.bloqueado).b("activo", y.activo)
                .n("corr", y.corrSinc, 3).n("baud", y.tasaMedida, 2).n("sps", y.spsNominal, 2)
                .n("desvioHz", y.desvioEstimHz, 1).n("pasoHz", y.pasoEstimHz, 1).n("mer", y.merDB, 1).cerrarObjeto();
            j.clave("ysf_fich").abrirObjeto().i("vitMet", y.ultimaMetVit).i("golayErr", y.ultimosErrGolay)
                .i("ok", y.tramasOK).i("mal", y.tramasCRCmal).t("fi", DecodificadorYSF::nombreFI(y.fi))
                .t("modo", DecodificadorYSF::nombreDT(y.dt)).i("dgId", y.dgId).b("voip", y.voip).cerrarObjeto();
            j.clave("ysf_dch").abrirObjeto().i("ok", y.dchOK).i("mal", y.dchMal)
                .t("origen", y.origen).t("repetidor", !y.downlink.empty() ? y.downlink : y.uplink)
                .t("destino", y.destino).t("radioId", y.radioId).cerrarObjeto();
            j.clave("ysf_mbe").abrirObjeto().t("modo", DecodificadorYSF::nombreDT(y.dt))
                .n("f0", y.f0Hz, 1).i("L", y.numArmonicos).n("sonora", y.fraccionSonora, 3)
                .i("bloques", y.bloquesVoz).i("errores", y.erroresFECVoz)
                .n("fsVoz", 8'000, 0).n("fsOut", y.fs, 0).cerrarObjeto();
        }
    } else if (cadenaADSB_) {
        const CadenaADSB& c = *cadenaADSB_;
        filtro("filtro", c.coeficientes(), c.fsEntrada, c.fs, c.d, c.paso(), rotura_.sinAntialias[1]);
        j.clave("demas").abrirObjeto().n("fs", c.fs, 0).i("k", c.demas()).cerrarObjeto();
        j.clave("energia").abrirObjeto().n("fs", c.fs, 0).n("spc", c.spc, 2).cerrarObjeto();
    } else if (cadenaBarrido_) {
        const CadenaBarrido& c = *cadenaBarrido_;
        j.clave("fft").abrirObjeto().i("n", c.n).n("bin", c.binHz, 1)
            .i("tramas", std::max(1, (CadenaBarrido::MUESTRAS_BLOQUE - CadenaBarrido::DESCARTE) / c.n)).cerrarObjeto();
        j.clave("salto").abrirObjeto().i("desde", c.desdeMHz).i("hasta", c.hastaMHz).i("sintonias", c.sintonias).cerrarObjeto();
    }
    j.cerrarObjeto().cerrarObjeto();
    pub_->publicar(ConstructorModulo("cadena", j.s).mensaje("cadena"));
}

/// El mapa del espectro entero (módulo barrido.panorama): la pasada de 1 a 6001 MHz, en dBFS, en el bloque 70.
void Receptor::publicarPanorama() {
    std::vector<float> p;
    double edad;
    {
        std::lock_guard<std::mutex> l(m_);
        if (panorama_.empty()) return;
        p = panorama_;
        edad = ahora() - tPanorama_;
    }
    EscritorJSON j;
    j.abrirObjeto().i("desde", 1).i("hasta", 6001).i("bins", static_cast<long>(p.size())).n("edad", edad, 1).cerrarObjeto();
    ConstructorModulo m("barrido.panorama", j.s);
    m.serie(70, p);
    pub_->publicar(m.mensaje("barrido.panorama"));
}

/// Manda lo barrido desde el envío anterior como un espectro (tipo 2): fc el centro del rango y fs su ancho, así que el
/// navegador lo dibuja como cualquier otro espectro. En el sitio de la serie cruda va la media en potencia de esas pasadas
/// y en el de la suavizada, su máximo (las trazas de media larga y máximo retenido las hace cada navegador).
void Receptor::publicarBarrido(const CadenaBarrido& c, const std::vector<float>& media, const std::vector<float>& maximo,
                               int pasadas, float cmin, float cmax) {
    const int nb = c.bins;
    EscritorBinario w;
    w.u8(Mensaje::ESPECTRO); w.u8(0); w.u16(0);
    w.u32(static_cast<uint32_t>(nb));
    w.f64((c.desdeMHz + c.hastaMHz) * 0.5e6); w.f64(nb * c.binHz);
    w.f32(cmin); w.f32(cmax);
    std::vector<int16_t> a(nb);
    auto q = [](float v) { return static_cast<int16_t>(std::lrint(std::min(300.f, std::max(-300.f, v)) * 100)); };
    for (int k = 0; k < nb; k++) a[k] = q(media[k]);
    w.bytes(a.data(), nb * 2);
    for (int k = 0; k < nb; k++) a[k] = q(maximo[k]);
    w.bytes(a.data(), nb * 2);
    pub_->publicar({Mensaje::ESPECTRO, std::make_shared<std::string>(std::move(w.b)), false});
    if (pub_->quiereModulo("barrido.resumen")) {
        EscritorJSON j;
        j.abrirObjeto().i("desde", c.desdeMHz).i("hasta", c.hastaMHz).i("n", c.n).n("binHz", c.binHz, 1).i("bins", nb)
            .i("pasadas", c.pasadas).i("enEnvio", pasadas).i("descartadas", c.descartadas).n("duracion", c.duracion, 5).i("sintonias", c.sintonias).i("malos", c.malos)
            .n("picoADC", c.picoADC, 0).n("recorte", c.fraccionRecorte, 8).cerrarObjeto();
        pub_->publicar(ConstructorModulo("barrido.resumen", j.s).mensaje("barrido.resumen"));
    }
}

/// El hilo A en el modo barrido: bloques de 16384 bytes del firmware, cada uno con su frecuencia delante (las
/// transferencias de libhackrf son múltiplos de 16384 y el anillo descarta transferencias enteras, así que nunca se
/// desalinean). Lo barrido se publica como mucho cada 0,1 s (con un rango estrecho, una pasada dura milisegundos), y la
/// ganancia automática se mueve cada 0,6 s con el pico del ADC de todo ese tiempo.
void Receptor::bucleBarrido() {
    std::vector<uint8_t> raw(CadenaBarrido::BYTES_BLOQUE);
    const long tam = CadenaBarrido::BYTES_BLOQUE;
    double proxEstado = 0, proxLatido = ahora() + 60, proxParte = ahora() + 10, ocupado = 0, tCarga = ahora(), carga = 0;
    double proxEnvio = 0, proxGanancia = ahora() + 0.6, proxCadena = 0, proxPanorama = ahora() + 5;
    uint32_t gLna = lna_, gVga = vga_;
    bool gAmp = amp_;
    float picoG = 0;
    double recorteG = 0;
    std::vector<float> media, maximo;
    long latUSB = 0, latPerdidas = anilloA_.perdidos(), antUSB = 0, antPerdidas = anilloA_.perdidos();
    float cmin = -100, cmax = -40;
    std::deque<long> historialUSB;
    while (seguir_) {
        ejecutarOrdenes(true);
        if (anilloA_.disponibles() < tam) { avisoA_.esperar(); continue; }
        anilloA_.leer(reinterpret_cast<int8_t*>(raw.data()), tam);
        CadenaBarrido& c = *cadenaBarrido_;
        const double t0 = ahora();
        // si cambió la ganancia (a mano o la automática), lo que se llevaba no es comparable con lo que viene
        if (lna_ != gLna || vga_ != gVga || amp_ != gAmp) {
            gLna = lna_; gVga = vga_; gAmp = amp_;
            c.gananciaCambiada();
        }
        c.descartarSaturadas = gananciaAuto_ && !enPanorama_;   // el mapa se queda con su pasada, sature o no
        const bool nueva = c.procesar(raw.data());
        if (!avisoMuestras_) {
            avisoMuestras_ = true;
            bitacora::avisar("primeros bloques del barrido, a los " + num(ahora() - tArranque_, 2) + " s de arrancar");
        }
        if (nueva) {
            picoG = std::max(picoG, c.picoADC);
            recorteG = std::max(recorteG, c.fraccionRecorte);
        }
        const double t = ahora();
        if (enPanorama_) {
            // el panorama: con la primera pasada completa, se guarda, se manda y se va a la ventana (lo rearranca el
            // hilo de la web: éste no puede pararse a sí mismo)
            if (nueva && c.pasadas >= 1 && panoramaPendiente_.exchange(false)) {
                {
                    std::lock_guard<std::mutex> l(m_);
                    panorama_ = c.pasada;
                    tPanorama_ = t;
                }
                bitacora::avisar("barrido: mapa del espectro entero hecho en " + num(c.duracion, 2) + " s; a la ventana de " +
                                 std::to_string(labBarrido_.desde) + " a " + std::to_string(labBarrido_.hasta) + " MHz");
                if (pub_->clientes() > 0) publicarPanorama();
                pub_->enHiloWeb([this] { if (modo_ == Modo::BARRIDO && funcionando_ && enPanorama_) arrancarHackRF(); });
            }
            continue;
        }
        if (t >= proxPanorama) {
            proxPanorama = t + 5;   // para los navegadores que llegan después o acaban de abrir la vista
            if (pub_->clientes() > 0 && pub_->quiereModulo("barrido.panorama")) publicarPanorama();
        }
        if (nueva && t >= proxEnvio) {
            proxEnvio = t + 0.1;
            const int pasadas = c.tomar(media, maximo);
            if (pasadas > 0) {   // si todas se tiraron (ganancia nueva o saturadas), nada que mandar
                // escala de la cascada: del suelo (percentil 20) al pico, como en los demás modos
                std::vector<float> ord = media;
                std::sort(ord.begin(), ord.end());
                float suelo = ord[ord.size() / 5], pico = ord.back();
                if (c.pasadas == 1) { cmin = suelo - 4; cmax = std::max(pico + 2, suelo + 30); }
                cmin += 0.3f * ((suelo - 4) - cmin);
                cmax += 0.3f * (std::max(pico + 2, suelo + 30) - cmax);
                if (pub_->clientes() > 0) publicarBarrido(c, media, maximo, pasadas, cmin, cmax);
                if (!avisoBarrido_ && c.pasadas >= 3) {   // la primera pasada empieza a medias: se cuenta a partir de la tercera
                    avisoBarrido_ = true;
                    bitacora::avisar("barrido en marcha: " + std::to_string(c.sintonias) + " sintonías por pasada, " +
                                     num(1e3 * c.duracion, 1) + " ms cada una (" +
                                     num((c.hastaMHz - c.desdeMHz) / 1e3 / c.duracion, 1) + " GHz/s)");
                }
                std::lock_guard<std::mutex> l(m_);
                frontal_.picoADC = c.picoADC;
                frontal_.recorte = c.fraccionRecorte;
                frontal_.cascadaMin = cmin;
                frontal_.cascadaMax = cmax;
            }
        }
        if (t >= proxGanancia && picoG > 0) {
            proxGanancia = t + 0.6;
            if (gananciaAuto_ && dispositivo_) autoGanancia(picoG, recorteG);
            picoG = 0;
            recorteG = 0;
        }
        ocupado += ahora() - t0;
        if (t >= proxEstado) {
            proxEstado = t + 0.25;
            carga += 0.3 * (ocupado / std::max(1e-3, t - tCarga) - carga);
            ocupado = 0;
            tCarga = t;
            long usb = 0, usbMax = 0;
            bool hayUSB = dispositivo_ && dispositivo_->desbordamientos(usb, usbMax);
            if (hayUSB) { historialUSB.push_back(usb); if (historialUSB.size() > 20) historialUSB.pop_front(); }
            {
                std::lock_guard<std::mutex> l(m_);
                Frontal& f = frontal_;
                f.perdidas = anilloA_.perdidos();
                f.cargaA = carga;
                f.tiempoSenal = t - tArranque_;
                if (hayUSB) {
                    f.usb = usb; f.usbMax = usbMax;
                    f.usbRecientes = historialUSB.back() - historialUSB.front();
                }
            }
            publicarEstado();
        }
        if (t >= proxCadena) {
            proxCadena = t + 1;
            if (pub_->clientes() > 0 && pub_->quiereModulo("cadena")) publicarCadena();
        }
        if (t >= proxParte) {
            proxParte = t + 10;
            long usb = 0, usbMax = 0;
            if (dispositivo_) dispositivo_->desbordamientos(usb, usbMax);
            long per = anilloA_.perdidos();
            bitacora::escribir("parte barrido · " + std::to_string(c.desdeMHz) + "–" + std::to_string(c.hastaMHz) + " MHz · bin " +
                               num(c.binHz / 1e3, 1) + " kHz · pasadas " + std::to_string(c.pasadas) + ", la última " +
                               num(c.duracion, 2) + " s con " + std::to_string(c.sintonias) + " sintonías · bloques malos " +
                               std::to_string(c.malos) + " · pico ADC " + num(c.picoADC, 0) + " · LNA " + std::to_string(lna_) +
                               " VGA " + std::to_string(vga_) + " amp " + (amp_ ? "sí" : "no") + " · USB +" +
                               std::to_string(usb - antUSB) + " perdidas A +" + std::to_string(per - antPerdidas) +
                               " · carga A " + num(100 * carga, 0) + " % · clientes " + std::to_string(pub_->clientes()));
            antUSB = usb; antPerdidas = per;
        }
        if (t >= proxLatido) {
            proxLatido = t + 60;
            long usb = 0, usbMax = 0;
            if (dispositivo_) dispositivo_->desbordamientos(usb, usbMax);
            long per = anilloA_.perdidos();
            bitacora::avisar(latido(carga, usb - latUSB, per - latPerdidas));
            latUSB = usb;
            latPerdidas = per;
        }
    }
}

std::string Receptor::latido(double carga, long usb, long perdidas) {
    std::string s = "en marcha · ";
    if (cadenaBarrido_) {
        const CadenaBarrido& c = *cadenaBarrido_;
        s += "barrido de " + std::to_string(c.desdeMHz) + " a " + std::to_string(c.hastaMHz) + " MHz · " +
             std::to_string(c.pasadas) + " pasadas, la última en " + num(c.duracion, 2) + " s";
    } else if (cadenaADSB_) {
        const CadenaADSB& c = *cadenaADSB_;
        int conPos = 0;
        for (const auto& [k, a] : c.trafico.aviones) conPos += std::isfinite(a.lat);
        const auto& u = c.ultimoSegundo;
        s += "ADS-B · " + std::to_string(c.trafico.aviones.size()) + " aviones (" + std::to_string(conPos) +
             " con posición) · " + std::to_string(u.df17 + u.df11 + u.vigilancia + u.commB) + " mensajes/s";
    } else if (cadenaNFM_) {
        const CadenaNFM& c = *cadenaNFM_;
        s += "NFM " + bitacora::mhz(c.frecuencia) + (c.silenciador.abierto ? " · abierto" : " · cerrado") +
             (escaner_.activo ? " · escaneando" : "");
    } else if (cadenaAM_) {
        const CadenaAM& c = *cadenaAM_;
        s += "AM " + bitacora::mhz(c.frecuencia) + (c.pll.enganchado ? " · portadora enganchada" : " · sin portadora") +
             (escaner_.activo ? " · escaneando" : "");
    } else if (cadena_) {
        const CadenaEmisora& c = *cadena_;
        s += "FM " + bitacora::mhz(c.frecuencia);
        if (!c.datos.psEstable.empty()) s += " «" + c.datos.psEstable + "»";
        s += c.pll.enganchado ? " · estéreo" : " · mono";
        if (c.datos.sincronizado) s += " · RDS";
    }
    int n = pub_ ? pub_->clientes() : 0;
    s += " · " + std::to_string(n) + (n == 1 ? " navegador" : " navegadores") + " · hilo A " + num(100 * carga, 0) + " %";
    if (cadena_) {
        std::lock_guard<std::mutex> g(m_);
        s += " · hilo B " + num(100 * frontal_.cargaB, 0) + " %";
    }
    if (usb || perdidas)
        s += " · ⚠ desbordamientos USB +" + std::to_string(usb) + ", muestras perdidas +" + std::to_string(perdidas / 2);
    return s;
}

// ---------------------------------------------------------------------------------------------
// Hilo B: banda

void Receptor::bucleB() {
    std::vector<int8_t> raw(bloque);
    const double fs = fsActual_;
    double t = 0, proxDescubrir = 1, proxTabla = 0, carga = 0;
    while (seguir_) {
        ejecutarOrdenes(false);
        if (anilloB_.disponibles() < static_cast<long>(bloque)) { avisoB_.esperar(); continue; }
        int n = static_cast<int>(anilloB_.leer(raw.data(), bloque) / 2);
        bool activa;
        {
            std::lock_guard<std::mutex> l(m_);
            activa = lab_.bandaActiva;
        }
        if (!activa || !pfb_) continue;
        double t0 = ahora();
        bandaB_->procesar(raw.data(), n);
        if (pfb_) {
            pfb_->procesar(bandaB_->i(), bandaB_->q(), n);
            if (!monitores_.empty() && pfb_->cuenta > 0) {
                const int cuenta = pfb_->cuenta;
                reparto_->paraCada(static_cast<int>(monitores_.size()), [&](int j) {
                    BufC& s = pfb_->salida(j);
                    monitores_[j]->procesar(s.re.p, s.im.p, cuenta);
                });
            }
        }
        double dur = n / fs;
        carga += 0.05 * ((ahora() - t0) / dur - carga);
        t += dur;
        if (t >= proxDescubrir && pfb_) {
            proxDescubrir = t + 2;
            descubrir(*pfb_);
        }
        if (t >= proxTabla) {
            proxTabla = t + 0.5;
            publicarTabla(carga);
        }
    }
}

void Receptor::descubrir(BancoPolifasico& pfb) {
    double suelo;
    auto lista = descubrirEmisoras(pfb.potencias, pfb.ventanasPotencia, suelo, 8, 3, static_cast<int>(pfb.m * 0.42));
    pfb.vaciarPotencias();
    sueloB_ = suelo;
    double fc;
    {
        std::lock_guard<std::mutex> l(m_);
        fc = fc_;
    }
    double ya = ahora();
    std::vector<int> viejos;
    for (auto& m : monitores_) viejos.push_back(m->canal);
    std::vector<std::unique_ptr<MonitorEmisora>> nuevos;
    for (const Candidata& cand : lista) {
        nivelesCanal_[cand.indice] = cand.nivelDB;
        auto it = std::find_if(monitores_.begin(), monitores_.end(),
                               [&](const auto& m) { return m && m->canal == cand.indice; });
        if (it != monitores_.end()) {
            (*it)->ultimaVez = ya;
            nuevos.push_back(std::move(*it));
        } else {
            auto m = std::make_unique<MonitorEmisora>(fc + cand.k * pfb.espaciado, cand.indice, pfb.fsCanal,
                                                      pfb.maxSalidas);
            m->ultimaVez = ya;
            nuevos.push_back(std::move(m));
        }
    }
    // los que dejan de verse se quedan 10 s
    for (auto& m : monitores_)
        if (m && ya - m->ultimaVez < 10) nuevos.push_back(std::move(m));
    std::sort(nuevos.begin(), nuevos.end(), [](const auto& a, const auto& b) { return a->frecuencia < b->frecuencia; });
    std::vector<int> canales;
    for (auto& m : nuevos) canales.push_back(m->canal);
    monitores_ = std::move(nuevos);
    if (canales != viejos) pfb.fijarCanales(canales);
}

void Receptor::publicarTabla(double carga) {
    std::vector<InfoEmisoraBanda> lista;
    for (auto& mp : monitores_) {
        MonitorEmisora& m = *mp;
        const DecodificadorRDS& d = m.datos;
        InfoEmisoraBanda e;
        e.frecuencia = m.frecuencia;
        auto it = nivelesCanal_.find(m.canal);
        e.nivelDB = it != nivelesCanal_.end() ? it->second : m.nivelDB;
        e.sobreSuelo = e.nivelDB - sueloB_;
        e.nombre = d.psEstable;
        e.hayPI = d.hayPI;
        e.pi = d.pi;
        e.pty = d.pty;
        e.rt = d.rtCompleto.empty() ? DecodificadorRDS::textoRT(d.rt, d.rtRecibido, 64) : d.rtCompleto;
        e.estereo = m.pll.enganchado;
        e.rds = d.sincronizado;
        e.bler = d.bler();
        e.mer = m.rds.mer;
        e.desvioHz = m.desvio.valor;
        e.ppm = -m.desvio.valor / m.frecuencia * 1e6;
        e.pilotoHz = m.pll.enganchado ? m.pll.frecuenciaMedia() : NAN;
        e.fasePiloto = m.rds.relacionFasePiloto;
        e.grupos = d.grupos;
        lista.push_back(e);
    }
    // Error del reloj por consenso: mediana de las portadoras con RDS (señal limpia)
    std::vector<double> fiables;
    for (auto& e : lista) if (e.rds && e.bler < 0.2) fiables.push_back(e.ppm);
    std::sort(fiables.begin(), fiables.end());
    double consenso = NAN, dispersion = NAN;
    if (fiables.size() >= 3) {
        consenso = fiables[fiables.size() / 2];
        std::vector<double> desv;
        for (double v : fiables) desv.push_back(std::fabs(v - consenso));
        std::sort(desv.begin(), desv.end());
        dispersion = 1.4826 * desv[desv.size() / 2];
    }
    std::lock_guard<std::mutex> l(m_);
    // el consenso de la banda FM es la mejor medida del error del reloj: de él parten la AM y la FM estrecha
    if (std::isfinite(consenso) && dispersion < 3) {
        if (!std::isfinite(ppmConsensoAnt_) || std::fabs(consenso - ppmReloj_) > 0.5) {
            bitacora::escribir("reloj: " + num(ppmReloj_, 2) + " → " + num(consenso, 2) + " ppm (consenso de la FM, ±" +
                               num(dispersion, 2) + ")");
            ppmReloj_ = consenso;
        }
        ppmConsensoAnt_ = consenso;
    }
    emisoras_ = std::move(lista);
    sueloBanda_ = sueloB_;
    frontal_.cargaB = carga;
    ppmConsenso_ = consenso;
    ppmDispersion_ = dispersion;
}

}  // namespace sintonia
