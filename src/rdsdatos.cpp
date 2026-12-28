#include "rdsdatos.h"

#include <ctime>
#include <unordered_map>
#include <unordered_set>

namespace sintonia {

const uint32_t DecodificadorRDS::desplazamientos[5] = {0x0FC, 0x198, 0x168, 0x350, 0x1B4};
const char* const DecodificadorRDS::nombres[5] = {"A", "B", "C", "C'", "D"};
const int DecodificadorRDS::posicion[5] = {0, 1, 2, 2, 3};
const char* const DecodificadorRDS::nombresPTY[32] = {
    "Ninguno", "Noticias", "Actualidad", "Información", "Deportes", "Educación", "Teatro", "Cultura",
    "Ciencia", "Variedades", "Música pop", "Rock", "Música ligera", "Clásica ligera", "Clásica",
    "Otra música", "Meteorología", "Economía", "Infantil", "Sociedad", "Religión", "Participación",
    "Viajes", "Ocio", "Jazz", "Country", "Música nacional", "Éxitos de siempre", "Folk",
    "Documental", "Prueba de alarma", "Alarma",
};

uint32_t DecodificadorRDS::crc10(uint32_t info) {
    uint32_t r = 0;
    for (int i = 15; i >= 0; i--) {
        uint32_t bit = (info >> i) & 1;
        uint32_t fb = ((r >> 9) & 1) ^ bit;
        r = (r << 1) & 0x3FF;
        if (fb) r ^= 0x1B9;
    }
    return r;
}

namespace {
/// Tabla síndrome → patrón de error, para ráfagas de hasta 5 bits (sin los síndromes ambiguos).
const std::unordered_map<uint32_t, uint32_t>& tablaCorreccion() {
    static const std::unordered_map<uint32_t, uint32_t> t = [] {
        std::unordered_map<uint32_t, uint32_t> m;
        std::unordered_set<uint32_t> ambiguos;
        for (uint32_t patron = 1; patron <= 31; patron++) {
            if (!(patron & 1)) continue;   // sólo ráfagas: el bit más bajo del patrón también a 1
            int largo = 32 - __builtin_clz(patron);
            for (int desp = 0; desp <= 26 - largo; desp++) {
                uint32_t e = patron << desp;
                uint32_t s = DecodificadorRDS::sindrome(e);
                auto it = m.find(s);
                if (it != m.end() && it->second != e) ambiguos.insert(s);
                else m[s] = e;
            }
        }
        for (uint32_t s : ambiguos) m.erase(s);
        return m;
    }();
    return t;
}

// Juego de caracteres del RDS (EN 50067, anexo E): ASCII y la tabla G0 de 0x80 a 0xFF.
const char* const tablaAlta[128] = {
    "á", "à", "é", "è", "í", "ì", "ó", "ò", "ú", "ù", "Ñ", "Ç", "Ş", "β", "¡", "Ĳ",
    "â", "ä", "ê", "ë", "î", "ï", "ô", "ö", "û", "ü", "ñ", "ç", "ş", "ǧ", "ı", "ĳ",
    "ª", "α", "©", "‰", "Ǧ", "ě", "ň", "ő", "π", "€", "£", "$", "←", "↑", "→", "↓",
    "º", "¹", "²", "³", "±", "İ", "ń", "ű", "µ", "¿", "÷", "°", "¼", "½", "¾", "§",
    "Á", "À", "É", "È", "Í", "Ì", "Ó", "Ò", "Ú", "Ù", "Ř", "Č", "Š", "Ž", "Ð", "Ŀ",
    "Â", "Ä", "Ê", "Ë", "Î", "Ï", "Ô", "Ö", "Û", "Ü", "ř", "č", "š", "ž", "đ", "ŀ",
    "Ã", "Å", "Æ", "Œ", "ŷ", "Ý", "Õ", "Ø", "Þ", "Ŋ", "Ŕ", "Ć", "Ś", "Ź", "Ŧ", "ð",
    "ã", "å", "æ", "œ", "ŵ", "ý", "õ", "ø", "þ", "ŋ", "ŕ", "ć", "ś", "ź", "ŧ", " ",
};

std::string recortar(const std::string& s) {
    size_t a = s.find_first_not_of(' ');
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(' ');
    return s.substr(a, b - a + 1);
}

bool fecha(int mjd, int& anio, int& mes, int& dia) {
    if (mjd <= 15079) return false;
    double m = mjd;
    int y1 = static_cast<int>((m - 15078.2) / 365.25);
    int m1 = static_cast<int>((m - 14956.1 - static_cast<int>(y1 * 365.25)) / 30.6001);
    dia = mjd - 14956 - static_cast<int>(y1 * 365.25) - static_cast<int>(m1 * 30.6001);
    int k = (m1 == 14 || m1 == 15) ? 1 : 0;
    anio = y1 + k + 1900;
    mes = m1 - 1 - k * 12;
    return true;
}
}  // namespace

std::string DecodificadorRDS::caracter(uint8_t v) {
    if (v >= 0x20 && v <= 0x7E) return std::string(1, static_cast<char>(v));
    if (v >= 0x80) return tablaAlta[v - 0x80];
    return " ";
}

std::string DecodificadorRDS::texto(const uint8_t* bytes, int n) {
    std::string s;
    for (int i = 0; i < n; i++) s += caracter(bytes[i]);
    return s;
}

std::string DecodificadorRDS::textoRT(const uint8_t* bytes, const bool* recibido, int n) {
    std::string s;
    for (int i = 0; i < n; i++) {
        if (bytes[i] == 0x0D) break;
        s += recibido[i] ? caracter(bytes[i]) : " ";
    }
    return recortar(s);
}

void DecodificadorRDS::reiniciar() {
    registro_ = 0; bitsTotales_ = 0; sincronizado = false; hayCandidato_ = false;
    bitsEnBloque_ = 0; posEsperada_ = 0;
    for (int k = 0; k < 4; k++) hayGrupo_[k] = false;
    for (bool& h : historial_) h = true;
    posHistorial_ = 0;
    bloques = bloquesBuenos = bloquesCorregidos = bitsCorregidos = grupos = 0;
    recuentoGrupos.clear();
    ventanaBLER_.vaciar();
    hayPI = false; pi = 0; pty = -1; tp = false; ta = false; musica = true;
    for (int k = 0; k < 8; k++) { ps[k] = 0x20; psRecibido[k] = false; }
    psEstable.clear(); psSegmentos_.clear(); psCandidato_.clear();
    for (int k = 0; k < 64; k++) { rt[k] = 0x20; rtRecibido[k] = false; }
    rtCompleto.clear(); rtAB_ = -1;
    hora = Hora();
    afs.clear();
    marcas.clear();
    indiceBit = 0;
    escritos_ = 0;
}

std::vector<uint8_t> DecodificadorRDS::bitsRecientes() const {
    long n = std::min<long>(escritos_, 512);
    std::vector<uint8_t> v(n);
    for (long k = 0; k < n; k++) v[k] = anillo_[(escritos_ - n + k) & 511];
    return v;
}

void DecodificadorRDS::recibir(uint8_t bit) {
    registro_ = ((registro_ << 1) | (bit & 1)) & 0x3FFFFFF;
    bitsTotales_++;
    indiceBit++;
    if (guardarBits_) anillo_[(escritos_++) & 511] = bit;

    if (!sincronizado) {
        uint32_t s = sindrome(registro_);
        int idx = -1;
        for (int k = 0; k < 5; k++) if (desplazamientos[k] == s) { idx = k; break; }
        if (idx < 0) return;
        int pos = posicion[idx];
        if (hayCandidato_) {
            long dist = bitsTotales_ - candPos_;
            if (dist % 26 == 0 && dist <= 26 * 8) {
                long saltos = dist / 26;
                if ((posicion[candDesp_] + saltos) % 4 == pos) {
                    sincronizado = true;
                    for (bool& h : historial_) h = true;
                    for (int k = 0; k < 4; k++) hayGrupo_[k] = false;
                    bitsEnBloque_ = 0;
                    aceptarBloque(registro_, idx, 0);
                    posEsperada_ = (pos + 1) % 4;
                    return;
                }
            }
        }
        hayCandidato_ = true;
        candPos_ = bitsTotales_;
        candDesp_ = idx;
        return;
    }

    if (++bitsEnBloque_ != 26) return;
    bitsEnBloque_ = 0;
    int esperada = posEsperada_;
    posEsperada_ = (posEsperada_ + 1) % 4;
    bloques++;
    uint32_t s = sindrome(registro_);
    // desplazamientos válidos en esta posición
    int candidatos[2];
    int nc = 1;
    if (esperada == 2) { candidatos[0] = 2; candidatos[1] = 3; nc = 2; }
    else candidatos[0] = esperada == 3 ? 4 : esperada;
    bool aceptado = false;
    for (int c = 0; c < nc && !aceptado; c++) {
        if (s == desplazamientos[candidatos[c]]) {
            aceptarBloque(registro_, candidatos[c], 0);
            bloquesBuenos++;
            aceptado = true;
        }
    }
    if (!aceptado) {
        const auto& tabla = tablaCorreccion();
        for (int c = 0; c < nc && !aceptado; c++) {
            uint32_t err = s ^ desplazamientos[candidatos[c]];
            auto it = tabla.find(err);
            if (it != tabla.end() && __builtin_popcount(it->second) <= 2) {
                aceptarBloque(registro_ ^ it->second, candidatos[c], 1);
                bloquesCorregidos++;
                bitsCorregidos += __builtin_popcount(it->second);
                aceptado = true;
            }
        }
    }
    if (!aceptado) {
        if (guardarBits_) marcas[indiceBit - 25] = Marca{nombres[candidatos[0]], 2};
        if (esperada == 3) cerrarGrupo();
        hayGrupo_[esperada] = false;
    }
    ventanaBLER_.meter(aceptado ? 0 : 1);
    historial_[posHistorial_] = aceptado;
    posHistorial_ = (posHistorial_ + 1) % 50;
    int malos = 0;
    for (bool h : historial_) malos += !h;
    if (malos > 25) {
        sincronizado = false;
        hayCandidato_ = false;
    }
    limpiarMarcas();
}

void DecodificadorRDS::limpiarMarcas() {
    if (marcas.size() <= 40) return;
    long limite = indiceBit - 600;
    for (auto it = marcas.begin(); it != marcas.end();) {
        if (it->first > limite) ++it;
        else it = marcas.erase(it);
    }
}

void DecodificadorRDS::aceptarBloque(uint32_t b, int desp, int estado) {
    uint16_t info = static_cast<uint16_t>(b >> 10);
    int pos = posicion[desp];
    if (guardarBits_) marcas[indiceBit - 25] = Marca{nombres[desp], estado};
    if (pos == 0) for (int k = 0; k < 4; k++) hayGrupo_[k] = false;
    grupo_[pos] = info;
    hayGrupo_[pos] = true;
    if (pos == 2) tipoBloqueC_ = desp;
    if (pos == 3) cerrarGrupo();
}

void DecodificadorRDS::cerrarGrupo() {
    struct Vaciar {
        DecodificadorRDS* d;
        ~Vaciar() { for (int k = 0; k < 4; k++) d->hayGrupo_[k] = false; }
    } vaciar{this};
    if (hayGrupo_[0]) { pi = grupo_[0]; hayPI = true; }
    if (!hayGrupo_[1]) return;
    uint16_t b = grupo_[1];
    grupos++;
    int tipo = b >> 12;
    bool versionB = (b >> 11) & 1;
    tp = (b >> 10) & 1;
    pty = (b >> 5) & 0x1F;
    if (versionB && tipoBloqueC_ == 3 && hayGrupo_[2]) { pi = grupo_[2]; hayPI = true; }
    recuentoGrupos[std::to_string(tipo) + (versionB ? "B" : "A")]++;
    bool hayC = hayGrupo_[2], hayD = hayGrupo_[3];
    uint16_t c = grupo_[2], d = grupo_[3];
    switch (tipo) {
    case 0: {
        ta = (b >> 4) & 1;
        musica = (b >> 3) & 1;
        int seg = b & 3;
        if (hayD) {
            ps[2 * seg] = static_cast<uint8_t>(d >> 8);
            ps[2 * seg + 1] = static_cast<uint8_t>(d & 0xFF);
            psRecibido[2 * seg] = psRecibido[2 * seg + 1] = true;
            if (seg == 0) psSegmentos_ = {0};
            else psSegmentos_.insert(seg);
            if (psSegmentos_.size() == 4 && seg == 3) {
                // un PS sólo se da por bueno si dos ciclos completos seguidos coinciden
                std::string t = texto(ps, 8);
                if (t == psCandidato_) psEstable = recortar(t);
                psCandidato_ = t;
                psSegmentos_.clear();
            }
        }
        if (!versionB && hayC) {
            for (int codigo : {c >> 8, c & 0xFF})
                if (codigo >= 1 && codigo <= 204) afs.insert(87'500 + codigo * 100);
        }
        break;
    }
    case 2: {
        int ab = (b >> 4) & 1;
        if (ab != rtAB_) {
            if (rtAB_ != -1) rtCompleto = textoRT(rt, rtRecibido, 64);
            rtAB_ = ab;
            for (int k = 0; k < 64; k++) { rt[k] = 0x20; rtRecibido[k] = false; }
        }
        int seg = b & 0xF;
        if (!versionB) {
            if (hayC) { poner(4 * seg, c >> 8); poner(4 * seg + 1, c & 0xFF); }
            if (hayD) { poner(4 * seg + 2, d >> 8); poner(4 * seg + 3, d & 0xFF); }
        } else if (hayD) {
            poner(2 * seg, d >> 8);
            poner(2 * seg + 1, d & 0xFF);
        }
        int limite = versionB ? 32 : 64;
        int fin = limite;
        for (int k = 0; k < limite; k++) if (rt[k] == 0x0D) { fin = k; break; }
        bool completo = fin > 0;
        for (int k = 0; k < fin && completo; k++) completo = rtRecibido[k];
        if (completo) rtCompleto = textoRT(rt, rtRecibido, 64);
        break;
    }
    case 4:
        if (!versionB && hayC && hayD) {
            int mjd = ((b & 3) << 15) | (c >> 1);
            int h = ((c & 1) << 4) | (d >> 12);
            int mi = (d >> 6) & 0x3F;
            int signo = ((d >> 5) & 1) ? -1 : 1;
            int desfase = d & 0x1F;
            int anio, mes, dia;
            if (fecha(mjd, anio, mes, dia) && h < 24 && mi < 60) {
                hora.valida = true;
                hora.anio = anio; hora.mes = mes; hora.dia = dia; hora.h = h; hora.mi = mi;
                hora.desfase = signo * desfase * 1800;
            }
        }
        break;
    default:
        break;
    }
}

namespace {
bool horaLocal(const DecodificadorRDS::Hora& h, std::tm& out) {
    if (!h.valida) return false;
    std::tm t{};
    t.tm_year = h.anio - 1900;
    t.tm_mon = h.mes - 1;
    t.tm_mday = h.dia;
    t.tm_hour = h.h;
    t.tm_min = h.mi;
    std::time_t u = timegm(&t) + h.desfase;
    return gmtime_r(&u, &out) != nullptr;
}
}  // namespace

std::string DecodificadorRDS::horaTexto() const {
    std::tm t;
    if (!horaLocal(hora, t)) return "";
    static const char* meses[12] = {"ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sept", "oct", "nov", "dic"};
    char b[96];
    double dh = hora.desfase / 3600.0;
    std::snprintf(b, sizeof b, "%d %s %d · %02d:%02d (UTC%s%.*f)", t.tm_mday, meses[t.tm_mon], t.tm_year + 1900,
                  t.tm_hour, t.tm_min, dh >= 0 ? "+" : "", dh == std::round(dh) ? 0 : 1, dh);
    return b;
}

std::string DecodificadorRDS::horaISO() const {
    std::tm t;
    if (!horaLocal(hora, t)) return "";
    char b[64];
    std::snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d (UTC%s%.1f)", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                  t.tm_hour, t.tm_min, hora.desfase >= 0 ? "+" : "", hora.desfase / 3600.0);
    return b;
}

}  // namespace sintonia
