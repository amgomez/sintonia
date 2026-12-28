// Análisis sin interfaz de una grabación (int8 IQ, como hackrf_transfer), con la misma salida que el de la app
// de Mac (Analisis.swift), para comparar las dos implementaciones línea a línea:
//   sintonia --analiza f.cs8 --fs 9600000 --fc 94000000 --f 92000000 [--segundos N] [--wav s.wav]
//            [--banda] [--sin-cma] [--sin-costas] [--sin-gardner] [--sin-adaptado] [--nco-libre] [--snr dB]
// Y la prueba de robustez de la cadena (Escalon.swift):
//   sintonia --escalon [dB ...] [--sin-cma] [--rafaga N] [--nan]
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "banda.h"
#include "cadenas.h"
#include "descubrimiento.h"
#include "polifasico.h"

namespace sintonia {

namespace {
const char* valor(const std::vector<std::string>& a, const char* nombre) {
    for (size_t i = 0; i + 1 < a.size(); i++) if (a[i] == nombre) return a[i + 1].c_str();
    return nullptr;
}
bool tiene(const std::vector<std::string>& a, const char* nombre) {
    for (auto& s : a) if (s == nombre) return true;
    return false;
}
double ahora() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::string hex4(bool hay, uint16_t v) {
    if (!hay) return "----";
    char b[8];
    std::snprintf(b, sizeof b, "%04X", v);
    return b;
}

void linea(double t, CadenaEmisora& c, EtapaBanda& b) {
    PLLPiloto& p = c.pll;
    DemoduladorRDS& r = c.rds;
    DecodificadorRDS& d = c.datos;
    double ppm = c.frecuencia > 0 ? -c.desvioPortadora.valor / c.frecuencia * 1e6 : NAN;
    std::string ps = DecodificadorRDS::texto(d.ps, 8);
    std::printf("t=%4.1f ADC %3.0f/128 IRR %4.1f→%4.1f dB · CMA J %.3f→%.3f · piloto %s %4.1f%% %9.3f Hz coh %.2f jit %4.1f° "
                "· Δf %+6.0f Hz (%+5.1f ppm) · RDS %s BLER %3.0f%% MER %4.1f dB Costas %.2f bif %.2f %8.3f Hz fase/3θ %+5.1f° "
                "· PS «%s» PI %s\n",
                t, b.picoADC, b.irrAntes, b.irrDespues, c.cma.costeEntrada, c.cma.costeSalida, p.enganchado ? "●" : "○",
                100 * p.amplitud, p.frecuenciaMedia(), p.coherencia, p.jitter(), c.desvioPortadora.valor, ppm,
                d.sincronizado ? "✓" : "✗", 100 * d.bler(), r.mer, r.bloqueoCostas, r.confianzaBifase, r.tasaMedida(),
                std::isnan(r.relacionFasePiloto) ? 0.0 : r.relacionFasePiloto, ps.c_str(), hex4(d.hayPI, d.pi).c_str());
}

void escribirWAV(const std::string& ruta, const std::vector<float>& l, const std::vector<float>& r, double fs) {
    size_t n = std::min(l.size(), r.size());
    float pico = 1e-6f;
    for (size_t k = 0; k < n; k++) pico = std::max({pico, std::fabs(l[k]), std::fabs(r[k])});
    float g = 0.9f / pico;
    FILE* f = std::fopen(ruta.c_str(), "wb");
    if (!f) { std::printf("No se puede escribir %s\n", ruta.c_str()); return; }
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(static_cast<uint32_t>(36 + n * 4)); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); u32(16); u16(1); u16(2); u32(static_cast<uint32_t>(fs));
    u32(static_cast<uint32_t>(fs) * 4); u16(4); u16(16);
    std::fwrite("data", 1, 4, f); u32(static_cast<uint32_t>(n * 4));
    for (size_t k = 0; k < n; k++) {
        int16_t a = static_cast<int16_t>(std::max(-32767.f, std::min(32767.f, l[k] * g * 32767)));
        int16_t b = static_cast<int16_t>(std::max(-32767.f, std::min(32767.f, r[k] * g * 32767)));
        u16(static_cast<uint16_t>(a)); u16(static_cast<uint16_t>(b));
    }
    std::fclose(f);
    std::printf("WAV: %s (%zu muestras a %d Hz)\n", ruta.c_str(), n, static_cast<int>(fs));
}
}  // namespace

int analizar(const std::vector<std::string>& a) {
    const char* ruta = valor(a, "--analiza");
    if (!ruta) { std::printf("Falta el fichero\n"); return 1; }
    double fs = valor(a, "--fs") ? std::atof(valor(a, "--fs")) : 9'600'000;
    double fc = valor(a, "--fc") ? std::atof(valor(a, "--fc")) : 94'000'000;
    double f = valor(a, "--f") ? std::atof(valor(a, "--f")) : 92'000'000;
    double segundos = valor(a, "--segundos") ? std::atof(valor(a, "--segundos")) : 1e9;
    const char* wav = valor(a, "--wav");
    bool conBanda = tiene(a, "--banda");

    FILE* h = std::fopen(ruta, "rb");
    if (!h) { std::printf("No se puede abrir %s\n", ruta); return 1; }
    EtapaBanda banda(fs);
    Canalizador canal(fs);
    canal.sintonizar(f - fc);
    CadenaEmisora cadena(canal.fs2);
    cadena.frecuencia = f;
    cadena.cma.activo = !tiene(a, "--sin-cma");
    cadena.rds.usarCostas = !tiene(a, "--sin-costas");
    cadena.rds.usarSincronismo = !tiene(a, "--sin-gardner");
    cadena.rds.usarFiltroAdaptado = !tiene(a, "--sin-adaptado");
    cadena.rds.usarPiloto = !tiene(a, "--nco-libre");
    if (const char* s = valor(a, "--snr")) { cadena.hayRuido = true; cadena.snrRuido = std::atof(s); }
    std::printf("fs %.3f Msps · centro %.3f MHz · emisora %.3f MHz (desplazamiento %+.0f kHz) · canal %.1f kHz · D1 %d\n",
                fs / 1e6, fc / 1e6, f / 1e6, canal.desplazamientoHz() / 1e3, canal.fs2 / 1e3, canal.d1);

    std::vector<float> audioL, audioR;
    if (wav) {
        cadena.alAudio = [&](const float* l, const float* r, int n) {
            audioL.insert(audioL.end(), l, l + n);
            audioR.insert(audioR.end(), r, r + n);
        };
    }
    Reparto reparto(3);
    std::unique_ptr<BancoPolifasico> pfb;
    if (conBanda && BancoPolifasico::admite(fs)) {
        pfb = std::make_unique<BancoPolifasico>(fs, &reparto);
        std::printf("Banco polifásico: M=%d canales, D=%d, K=%d (L=%d), canal a %.0f kHz, prototipo %.0f/%.0f kHz, %.0f dB\n",
                    pfb->m, pfb->d, pfb->k, pfb->l, pfb->fsCanal / 1e3, pfb->bordePaso / 1e3, pfb->bordeEliminada / 1e3,
                    pfb->atenuacion);
    } else if (conBanda) {
        std::printf("El banco polifásico no admite fs = %.0f\n", fs);
    }
    std::vector<std::unique_ptr<MonitorEmisora>> monitores;

    const size_t bloque = 1 << 18;
    std::vector<int8_t> datos(bloque);
    BufF chR(bloque), chI(bloque);
    std::vector<float> volcado(8192);
    double t = 0, informe = 1, tA = 0, tB = 0, tPFB = 0;
    double inicio = ahora();
    while (t < segundos) {
        size_t leidos = std::fread(datos.data(), 1, bloque, h);
        if (leidos == 0) break;
        int n = static_cast<int>(leidos / 2);
        double t0 = ahora();
        banda.procesar(datos.data(), n);
        if (banda.espectro().tramas() > 64) banda.espectro().volcar(volcado.data());
        int c = canal.procesar(banda.i(), banda.q(), n, chR.p, chI.p);
        cadena.procesar(chR.p, chI.p, c);
        tA += ahora() - t0;
        if (pfb) {
            double t1 = ahora();
            pfb->procesar(banda.i(), banda.q(), n);
            tPFB += ahora() - t1;
            if (!monitores.empty() && pfb->cuenta > 0) {
                int cuenta = pfb->cuenta;
                reparto.paraCada(static_cast<int>(monitores.size()), [&](int j) {
                    BufC& s = pfb->salida(j);
                    monitores[j]->procesar(s.re.p, s.im.p, cuenta);
                });
            }
            tB += ahora() - t1;
            if (monitores.empty() && t > 0.5) {
                double suelo;
                auto lista = descubrirEmisoras(pfb->potencias, pfb->ventanasPotencia, suelo, 8, 3,
                                               static_cast<int>(pfb->m * 0.4));
                std::printf("Suelo %.1f dB; %zu emisoras:", suelo, lista.size());
                for (auto& e : lista) std::printf(" %.1f", (fc + e.k * pfb->espaciado) / 1e6);
                std::printf("\n");
                std::vector<int> canales;
                for (auto& e : lista) {
                    monitores.push_back(std::make_unique<MonitorEmisora>(fc + e.k * pfb->espaciado, e.indice,
                                                                         pfb->fsCanal, pfb->maxSalidas));
                    canales.push_back(e.indice);
                }
                pfb->fijarCanales(canales);
            }
        }
        t += n / fs;
        if (t >= informe) {
            informe += 1;
            linea(t, cadena, banda);
        }
    }
    std::fclose(h);
    double real = ahora() - inicio;
    std::printf("\n%.1f s de señal en %.1f s (×%.1f).  Cadena de la emisora: %.0f %% del tiempo real; banco: %.0f %%; "
                "monitores (%zu, en paralelo): %.0f %%\n",
                t, real, t / real, 100 * tA / t, 100 * tPFB / t, monitores.size(), 100 * (tB - tPFB) / t);
    if (pfb)
        std::printf("Banco: trasposición %.1f %%, ramas %.1f %%, trasposición 2 %.1f %%, DFT %.1f %%\n",
                    100 * pfb->tiempos[0] / t, 100 * pfb->tiempos[1] / t, 100 * pfb->tiempos[2] / t, 100 * pfb->tiempos[3] / t);
    DecodificadorRDS& d = cadena.datos;
    std::vector<std::pair<std::string, int>> rec(d.recuentoGrupos.begin(), d.recuentoGrupos.end());
    std::stable_sort(rec.begin(), rec.end(), [](auto& x, auto& y) { return x.second > y.second; });
    std::printf("Grupos:");
    for (auto& [k, v] : rec) std::printf(" %s×%d", k.c_str(), v);
    std::printf("\nBloques: %ld, buenos %ld, corregidos %ld (%ld bits)\n", d.bloques, d.bloquesBuenos,
                d.bloquesCorregidos, d.bitsCorregidos);
    std::printf("RT completo: «%s»\n", d.rtCompleto.c_str());
    if (d.hora.valida) std::printf("CT: %s\n", d.horaISO().c_str());
    if (!d.afs.empty()) {
        std::printf("AF:");
        for (int af : d.afs) std::printf(" %.1f", af / 1000.0);
        std::printf("\n");
    }
    if (!monitores.empty()) {
        std::printf("\nEmisoras de la banda (banco polifásico):\n");
        for (auto& mp : monitores) {
            MonitorEmisora& m = *mp;
            DecodificadorRDS& dm = m.datos;
            std::string fase = std::isnan(m.rds.relacionFasePiloto) ? "   —  " : num(m.rds.relacionFasePiloto, 1, true, 6) + "°";
            std::printf("  %s MHz %s dB  %s %s  PI %s BLER %s%% MER %s dB Δf %s Hz (%s ppm) piloto %s Hz fase/3θ %s  «%s» %s\n",
                        num(m.frecuencia / 1e6, 1, false, 6).c_str(), num(m.nivelDB, 1, false, 6).c_str(),
                        m.pll.enganchado ? "estéreo" : "mono   ", dm.sincronizado ? "RDS" : "   ",
                        hex4(dm.hayPI, dm.pi).c_str(), num(100 * dm.bler(), 0, false, 3).c_str(),
                        num(m.rds.mer, 1, false, 5).c_str(), num(m.desvio.valor, 0, true, 5).c_str(),
                        num(-m.desvio.valor / m.frecuencia * 1e6, 1, true, 5).c_str(),
                        num(m.pll.frecuenciaMedia(), 3, false, 9).c_str(), fase.c_str(), dm.psEstable.c_str(),
                        dm.rtCompleto.empty() ? "" : ("· " + dm.rtCompleto).c_str());
        }
    }
    if (wav) escribirWAV(wav, audioL, audioR, cadena.estereo.fsAudio);
    return 0;
}

int escalon(const std::vector<std::string>& args) {
    std::vector<double> saltos;
    int rafaga = -1;
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i] == "--rafaga" && i + 1 < args.size()) { rafaga = std::atoi(args[++i].c_str()); continue; }
        char* fin;
        double v = std::strtod(args[i].c_str(), &fin);
        if (fin != args[i].c_str() && *fin == 0) saltos.push_back(v);
    }
    if (saltos.empty()) saltos = {10, 20, 30, 40, 60};
    bool conCMA = !tiene(args, "--sin-cma"), nan = tiene(args, "--nan");
    for (double salto : saltos) {
        const double fs = 240'000;
        CadenaEmisora cadena(fs);
        cadena.cma.activo = conCMA;
        long noFinitas[3] = {0, 0, 0};
        int tramo = 0;
        cadena.alAudio = [&](const float* l, const float* r, int n) {
            for (int k = 0; k < n; k++) if (!std::isfinite(l[k]) || !std::isfinite(r[k])) noFinitas[tramo]++;
        };
        const int bloque = 3277;   // 131072 muestras a 9,6 Msps diezmadas por 40
        BufF re(bloque), im(bloque);
        double fase = 0, t = 0;
        uint64_t rng = 0x9E3779B97F4A7C15ULL;
        auto gauss = [&] {
            rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
            double u = static_cast<double>((rng * 2685821657736338717ULL) >> 11) / static_cast<double>(1ULL << 53);
            rng ^= rng >> 12; rng ^= rng << 25; rng ^= rng >> 27;
            double v = static_cast<double>((rng * 2685821657736338717ULL) >> 11) / static_cast<double>(1ULL << 53);
            return static_cast<float>(std::sqrt(-2 * std::log(std::max(u, 1e-300))) * std::cos(2 * PI * v));
        };
        const double amp0 = 0.003;   // ~ −50 dB, como la emisora débil de la bitácora de la app de Mac
        long i = 0;
        const long inicioRafaga = static_cast<long>(fs);
        while (t < 4) {
            tramo = t < 1 ? 0 : (t < 2 ? 1 : 2);
            for (int k = 0; k < bloque; k++) {
                bool alto = rafaga >= 0 ? (i >= inicioRafaga && i < inicioRafaga + rafaga) : t >= 1;
                double amp = alto ? amp0 * std::pow(10, salto / 20) : amp0;
                i++;
                fase += 2 * PI * 50'000 * std::sin(2 * PI * 1000 * t) / fs;
                re[k] = static_cast<float>(amp * std::cos(fase)) + static_cast<float>(amp) * 0.3f * gauss();
                im[k] = static_cast<float>(amp * std::sin(fase)) + static_cast<float>(amp) * 0.3f * gauss();
                if (nan && i == inicioRafaga + 1) re[k] = NAN;
                t += 1 / fs;
            }
            cadena.procesar(re.p, im.p, bloque);
        }
        std::string que = nan ? "NaN" : rafaga >= 0 ? "ráfaga de " + std::to_string(rafaga) + " muestras" : "escalón";
        std::printf("%s %d dB%s: audio no finito antes %ld, segundo del escalón %ld, dos siguientes %ld; al final piloto %s, "
                    "MER %g, L %g dB\n",
                    que.c_str(), static_cast<int>(salto), conCMA ? "" : " (sin CMA)", noFinitas[0], noFinitas[1],
                    noFinitas[2], cadena.pll.enganchado ? "enganchado" : "no", cadena.rds.mer, cadena.nivelL);
    }
    return 0;
}

}  // namespace sintonia
