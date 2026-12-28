#include "escaner.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace sintonia {

namespace {
constexpr double SEMI = 0.33;        // media ventana útil, en fracciones de fs (zona plana del filtro analógico)
constexpr double CONTINUA = 25'000;  // lo que se deja libre alrededor del centro (la continua del HackRF)

std::string recortar(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool numero(const std::string& s, double& v) {
    if (s.empty()) return false;
    char* fin = nullptr;
    std::string t = s;
    std::replace(t.begin(), t.end(), ',', '.');
    v = std::strtod(t.c_str(), &fin);
    return fin && *fin == 0 && std::isfinite(v);
}
}  // namespace

const std::vector<std::pair<std::string, std::string>>& planesDeSerie() {
    static const std::vector<std::pair<std::string, std::string>> planes = {
        {"PMR446 (FM estrecha)", "# 16 canales de 12,5 kHz\n446.00625-446.19375/12.5 PMR\n"},
        {"Aviación (AM)", "# banda aeronáutica, rejilla de 25 kHz\n118.000-136.975/25\n"},
        {"Aviación militar UHF (AM)", "# aviación militar en UHF, rejilla de 25 kHz; sin 380-400 MHz, que es TETRA\n225.000-379.975/25\n"},
        {"Radioaficionados 2 m (FM estrecha)", "# la banda de 2 m entera, rejilla de 12,5 kHz\n144.000-146.000/12.5\n"},
        {"Radioaficionados 70 cm (FM estrecha)", "# repetidores y símplex, rejilla de 12,5 kHz\n430.000-440.000/12.5\n"},
    };
    return planes;
}

ListaCanales interpretarLista(const std::string& nombre, const std::string& texto) {
    ListaCanales l;
    l.nombre = nombre;
    l.texto = texto;
    std::istringstream entrada(texto);
    std::string linea;
    int num = 0;
    while (std::getline(entrada, linea)) {
        num++;
        if (size_t h = linea.find('#'); h != std::string::npos) linea = linea.substr(0, h);
        linea = recortar(linea);
        if (linea.empty()) continue;
        size_t esp = linea.find_first_of(" \t");
        std::string primero = linea.substr(0, esp), resto = esp == std::string::npos ? "" : recortar(linea.substr(esp));
        size_t guion = primero.find('-');
        if (guion != std::string::npos) {
            size_t barra = primero.find('/');
            double a, b, paso;
            if (barra == std::string::npos || !numero(primero.substr(0, guion), a) ||
                !numero(primero.substr(guion + 1, barra - guion - 1), b) || !numero(primero.substr(barra + 1), paso) ||
                paso <= 0 || b < a || (b - a) * 1000 / paso > 20'000) {
                l.error = "línea " + std::to_string(num) + ": un rango es «desde-hasta/paso», en MHz y kHz";
                continue;
            }
            long n = std::lround((b - a) * 1000 / paso);
            for (long k = 0; k <= n; k++) {
                double f = std::round((a * 1e6 + k * paso * 1e3) * 10) / 10;
                l.canales.push_back({f, resto.empty() ? std::string() : resto + " " + std::to_string(k + 1)});
            }
        } else {
            double f;
            if (!numero(primero, f) || f < 0.1 || f > 6000) {
                l.error = "línea " + std::to_string(num) + ": se esperaba una frecuencia en MHz";
                continue;
            }
            l.canales.push_back({std::round(f * 1e7) / 10, resto});
        }
    }
    std::sort(l.canales.begin(), l.canales.end(), [](auto& x, auto& y) { return x.f < y.f; });
    l.canales.erase(std::unique(l.canales.begin(), l.canales.end(), [](auto& x, auto& y) { return std::fabs(x.f - y.f) < 1; }),
                    l.canales.end());
    if (l.canales.size() > 20'000) { l.canales.resize(20'000); l.error = "más de 20 000 canales: se usan los primeros"; }
    return l;
}

void Escaner::fijar(std::vector<CanalEscaner> c, double fs) {
    canales = std::move(c);
    excluidos.clear();
    activos.clear();
    enVentana.clear();
    niveles.assign(canales.size(), NAN);
    desde_.clear();
    abiertos_.clear();
    racha_.clear();
    centros.clear();
    fsVentanas_ = fs;
    // ventanas de 2·SEMI·fs; el centro, lejos de cualquier canal (la continua)
    size_t i = 0;
    while (i < canales.size()) {
        double centro = std::max(1e6, std::round((canales[i].f + SEMI * fs) / 100'000) * 100'000);
        for (int intento = 0; intento < 20; intento++) {
            bool choca = false;
            for (auto& x : canales) if (std::fabs(x.f - centro) < CONTINUA) { choca = true; break; }
            if (!choca) break;
            centro += 50'000;
        }
        centros.push_back(centro);
        size_t j = i;
        while (j < canales.size() && canales[j].f <= centro + SEMI * fs) j++;
        if (j == i) j = i + 1;   // por si un canal no cupiera nunca (no debería)
        i = j;
    }
    ventana = 0;
    actual = -1;
}

Escaner::Decision Escaner::paso(const float* rf, int n, double fc, double fs, double ancho, double ppm, double t) {
    Decision d;
    enVentana.clear();
    activos.clear();
    niveles.assign(canales.size(), NAN);
    if (canales.empty() || n < 16) return d;
    // canales de la ventana que está viendo el HackRF ahora
    for (int k = 0; k < static_cast<int>(canales.size()); k++) {
        double off = canales[k].f - fc;
        if (std::fabs(off) <= (sondas ? fs / 2 - ancho / 2 : SEMI * fs + 1) &&
            std::fabs(off) >= CONTINUA) enVentana.push_back(k);
    }
    std::vector<float> ord(rf, rf + n);
    std::nth_element(ord.begin(), ord.begin() + n / 2, ord.end());
    float mediana = ord[n / 2];
    const double bin = fs / n;
    int medio = std::max(0, static_cast<int>(ancho / 2 / bin));
    for (int k : enVentana) {
        double fo = canales[k].f * (1 - ppm * 1e-6);   // donde la ve el HackRF con su error de reloj
        int c = static_cast<int>(std::floor((fo - (fc - fs / 2)) / bin));
        float mx = -1e9f;
        for (int b = std::max(0, c - medio); b <= std::min(n - 1, c + medio); b++) mx = std::max(mx, rf[b]);
        float sobre = mx - mediana;
        niveles[k] = sobre;
        // histéresis: abre en el umbral y no cierra hasta 3 dB por debajo
        bool abierto = sobre >= (abiertos_.count(k) ? umbral - 3 : umbral);
        if (abierto) { abiertos_.insert(k); racha_[k]++; }
        else { abiertos_.erase(k); racha_.erase(k); }
        if (abierto && !excluidos.count(k)) activos.push_back({k, sobre});
        if (k == actual) nivelActual = sobre;
    }
    // portadoras fijas: activas más de `fijo` segundos sin pausas de más de 1 s (las que rozan el umbral parpadean)
    for (auto& a : activos) {
        auto it = desde_.find(a.canal);
        if (it == desde_.end()) desde_[a.canal] = {t, t};
        else it->second.second = t;
    }
    for (auto it = desde_.begin(); it != desde_.end();) {
        auto [t0, visto] = it->second;
        if (t - visto > 1) { it = desde_.erase(it); continue; }
        if (!sondas && visto - t0 > fijo) { excluidos.insert(it->first); if (it->first == actual) actual = -1; }
        ++it;
    }
    activos.erase(std::remove_if(activos.begin(), activos.end(), [&](auto& a) { return excluidos.count(a.canal) > 0; }),
                  activos.end());
    std::sort(activos.begin(), activos.end(), [](auto& a, auto& b) { return a.nivel > b.nivel; });
    if (!activo) return d;
    if (!sondas && t < desdeVentana_ + 0.25) return d;   // lo que llega justo tras resintonizar aún es de la ventana anterior
    if (actual >= 0) {
        bool sigue = std::any_of(activos.begin(), activos.end(), [&](auto& a) { return a.canal == actual; });
        if (sigue) { ultimaActividad_ = t; return d; }
        // callado: se espera por si le responden, salvo que, tras 1 s de silencio, hable otro canal
        bool otro = std::any_of(activos.begin(), activos.end(), [&](auto& a) { return a.canal != actual && confirmado(a.canal); });
        double callado = t - ultimaActividad_;
        if (callado < espera && !(otro && callado >= (sondas ? 0.10 : 1))) return d;
        actual = -1;
        desdeVentana_ = t - 0.25;   // la permanencia en la ventana cuenta desde que se suelta el canal
    }
    auto elegido = std::find_if(activos.begin(), activos.end(), [&](auto& a) { return confirmado(a.canal); });
    if (elegido != activos.end()) {
        actual = elegido->canal;
        nivelActual = elegido->nivel;
        ultimaActividad_ = t;
        d.tipo = Decision::SINTONIZAR;
        d.f = canales[actual].f;
        return d;
    }
    if (!sondas && centros.size() > 1 && t - desdeVentana_ > permanencia) {
        ventana = (ventana + 1) % centros.size();
        desdeVentana_ = t;
        abiertos_.clear();
        racha_.clear();
        d.tipo = Decision::VENTANA;
        d.centro = centros[ventana];
        // la cadena se queda en el primer canal de la nueva ventana, callada hasta que abra uno
        for (auto& c : canales) if (std::fabs(c.f - d.centro) <= SEMI * fs && std::fabs(c.f - d.centro) >= CONTINUA) { d.f = c.f; break; }
        if (d.f == 0) d.f = d.centro - SEMI * fs / 2;
    }
    return d;
}

}  // namespace sintonia
