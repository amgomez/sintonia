#include "nfm.h"

#include "canalizador.h"
#include "pll.h"
#include "polifasico.h"
#include "pool.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace sintonia {

const std::vector<double> CadenaNFM::anchos = {6'000, 8'500, 11'000, 16'000};
const std::vector<double> CadenaNFM::subtonos = {
    67.0,  69.3,  71.9,  74.4,  77.0,  79.7,  82.5,  85.4,  88.5,  91.5,  94.8,  97.4,  100.0, 103.5,
    107.2, 110.9, 114.8, 118.8, 123.0, 127.3, 131.8, 136.5, 141.3, 146.2, 151.4, 156.7, 159.8, 162.2,
    165.5, 167.9, 171.3, 173.8, 177.3, 179.9, 183.5, 186.2, 189.9, 192.8, 196.6, 199.5, 203.5, 206.5,
    210.7, 213.8, 218.1, 221.3, 225.7, 229.1, 233.6, 241.8, 250.3, 254.1};

namespace {
constexpr int D_CT = 40;   // ↓40 para el CTCSS: ~1,2 kHz
}

CadenaNFM::CadenaNFM(double fs_, bool ligero_)
    : fs(fs_), ligero(ligero_), silenciador(fs_), mejora(fs_, true),
      ysf(std::make_unique<DecodificadorYSF>(fs_, ligero_)),
      ct1_(Biquad::pasoBajo(300, fs_)), ct2_(Biquad::pasoBajo(300, fs_)),
      banco_(subtonos, fs_ / D_CT, static_cast<int>(std::lround(fs_ / D_CT))) {
    // Butterworth de 6.º orden en tres secciones: Q = 0,518, 0,707 y 1,932
    voz_[0] = Biquad::pasoAlto(300, fs, 0.5176);
    voz_[1] = Biquad::pasoAlto(300, fs, 0.7071);
    voz_[2] = Biquad::pasoAlto(300, fs, 1.9319);
    lp3k_ = std::make_unique<DecimadorReal>(1, diseno::pasoBajo(3'000, 4'000, fs, 60), 1 << 16);
    // desénfasis de 6 dB/octava desde 300 Hz, con la ganancia de 1 kHz devuelta a 1
    alfaDesenf_ = static_cast<float>(1 - std::exp(-2 * PI * 300 / fs));
    gananciaDesenf_ = static_cast<float>(std::sqrt(1 + (1000.0 / 300) * (1000.0 / 300)));
    pasoMezclaYsf_ = static_cast<float>(1.0 / (0.005 * fs));   // fundido de 5 ms al conmutar FM ↔ C4FM
    ctcss.assign(subtonos.size(), -120.f);
    fijarAncho(11'000);
}

void CadenaNFM::fijarAncho(double bw) {
    ancho = bw;
    desviacion = bw <= 11'000 ? 2'500 : 5'000;   // canales de 12,5 kHz o de 25 kHz
    double paso = bw / 2, eliminada = paso + std::max(1'000.0, 0.25 * paso);
    auto h = diseno::pasoBajo(paso, eliminada, fs, 70);
    if (filtro_) filtro_->cambiar(std::move(h));
    else filtro_ = std::make_unique<DecimadorComplejo>(1, std::move(h), 1 << 16);
    disc_ = std::make_unique<Discriminador>(fs, desviacion);
    double fr = std::min(std::max(6'000.0, paso + 500), 0.4 * fs);
    ruido1_ = Biquad::pasoAlto(fr, fs);
    ruido2_ = Biquad::pasoAlto(fr, fs);
}

void CadenaNFM::sintonizada(double f, double res) {
    frecuencia = f;
    residuo = res;
    centro_ = -ppmReloj * 1e-6 * f + res;
    nco_.fase = 0;
    filtro_->reiniciar();
    disc_->reiniciar();
    banco_.reiniciar();
    if (ysf) ysf->reiniciar();
    mejora.reiniciar();
    mezclaYsf_ = 0;
    deciAbierto_ = 0;
    subtono = 0;
    desvioHist.vaciar();
    ruidoHist.vaciar();
}

void CadenaNFM::alinear() {
    if (filtro_ && filtro_->p() > 1) filtro_->prellenar(static_cast<size_t>(filtro_->p() - 1));
    if (lp3k_ && lp3k_->p() > 1) lp3k_->prellenar(static_cast<size_t>(lp3k_->p() - 1));
}

void CadenaNFM::procesar(const float* re, const float* im, int n) {
    while (n > 0) {
        int t = std::min(n, 1 << 15);
        if (!ligero) espCanal.meter(re, im, t);
        nco_.fijar(centro_, fs);
        for (int k = 0; k < t; k++) {
            float s, c;
            nco_.siguiente(s, c);
            y_.re[k] = re[k] * c + im[k] * s;
            y_.im[k] = im[k] * c - re[k] * s;
        }
        int m = filtro_->procesar(y_.re.p, y_.im.p, t, yf_.re.p, yf_.im.p);
        for (int k = 0; k < m; k++) potencia_ += yf_.re[k] * yf_.re[k] + yf_.im[k] * yf_.im[k];
        float* d = d_.p;
        disc_->procesar(yf_.re.p, yf_.im.p, m, d);
        for (int k = 0; k < m; k++) {
            sumaD_ += d[k];
            pico_ = std::max(pico_, std::fabs(d[k]));
        }
        if (!ligero) espDisc.meter(d, nullptr, m);
        // Decodificador C4FM / YSF: en la cadena principal siempre decodifica (aunque el audio C4FM esté desactivado,
        // para inspeccionar ojo e indicativos mientras se oye el zumbido 4-FSK); en canales ligeros sólo si c4fm=true.
        bool ysfAct = false;
        if (ysf && (!ligero || c4fm)) {
            const float escHz = static_cast<float>(desviacion);
            for (int k = 0; k < m; k++) dHz_[k] = d[k] * escHz;
            ysfAct = ysf->procesar(dHz_.p, m, ysfAu_.p);
        }
        // ruido por encima de la voz
        ruido1_.procesar(d, m, t_.p);
        ruido2_.procesar(t_.p, m, t_.p);
        double pr = 0;
        for (int k = 0; k < m; k++) pr += t_[k] * t_[k];
        potRuido_ += pr;
        // el silenciador decide cada 20 ms: la cola de ruido al acabar una transmisión dura eso, no 100 ms
        potRapida_ += pr;
        muestrasRapidas_ += m;
        if (muestrasRapidas_ >= fs / 50) {
            float r = static_cast<float>(10 * std::log10(potRapida_ / muestrasRapidas_ + 1e-20));
            silenciador.actualizar(ruidoRefDB - r);
            potRapida_ = 0;
            muestrasRapidas_ = 0;
        }
        if (c4fm && ysfAct) silenciador.abierto = true;
        // subtono: paso bajo y ↓40 (omitido en los canales ligeros del mezclador)
        if (!ligero) {
            ct1_.procesar(d, m, t_.p);
            ct2_.procesar(t_.p, m, t_.p);
            int nct = 0;
            for (int k = 0; k < m; k++) {
                if (++faseCT_ == D_CT) { faseCT_ = 0; ct_[nct++] = t_[k]; }
            }
            banco_.meter(ct_.p, nct);
            if (banco_.listo()) {
                const auto& p = banco_.potencias();
                int mejor = 0;
                for (size_t k = 0; k < p.size(); k++) {
                    ctcss[k] = static_cast<float>(10 * std::log10(4 * p[k] + 1e-12));   // a²: 0 dB = la desviación nominal
                    if (p[k] > p[mejor]) mejor = static_cast<int>(k);
                }
                // un tono es el subtono si se lleva al menos el 30 % de la potencia de la banda baja
                bool hay = silenciador.abierto && !(c4fm && ysfAct) && 2 * p[mejor] > 0.3f * banco_.potenciaTotal();
                subtono = hay ? subtonos[mejor] : 0;
                desvSubtonoHz = hay ? static_cast<float>(2 * std::sqrt(p[mejor]) * desviacion) : 0;
            }
        }
        // voz analógica + conmutación suave AMS a voz sintetizada C4FM
        voz_[0].procesar(d, m, v_.p);
        voz_[1].procesar(v_.p, m, v_.p);
        voz_[2].procesar(v_.p, m, v_.p);
        int a = lp3k_->procesar(v_.p, m, t_.p);
        float* au = t_.p;
        if (desenfasis) {
            for (int k = 0; k < a; k++) {
                desenf_ += alfaDesenf_ * (au[k] - desenf_);
                au[k] = desenf_ * gananciaDesenf_;
            }
        }
        silenciador.aplicar(au, a);
        const bool usarYsf = c4fm && ysfAct;
        mejora.procesar(au, a, silenciador.abierto && !usarYsf);
        const float obj = usarYsf ? 1.0f : 0.0f;
        if (usarYsf || mezclaYsf_ > 0.f) {
            const float* ya = ysfAu_.p + std::max(0, m - a);
            for (int k = 0; k < a; k++) {
                mezclaYsf_ += std::clamp(obj - mezclaYsf_, -pasoMezclaYsf_, pasoMezclaYsf_);
                au[k] = au[k] * (1.0f - mezclaYsf_) + ya[k] * mezclaYsf_;
            }
        }
        for (int k = 0; k < a; k++) potAudio_ += au[k] * au[k];
        if (alAudio) alAudio(au, au, a);
        muestras_ += m;
        if (muestras_ >= fs / 10) cadaDecima();
        re += t; im += t; n -= t;
    }
}

void CadenaNFM::cadaDecima() {
    double cuenta = std::max(1, muestras_);
    nivelDB = static_cast<float>(10 * std::log10(potencia_ / cuenta + 1e-20));
    ruidoDB = static_cast<float>(10 * std::log10(potRuido_ / cuenta + 1e-20));
    // referencia sin señal: el máximo reciente, que baja 0,5 dB por segundo
    ruidoRefDB = std::max(ruidoDB, ruidoRefDB - 0.05f);
    desvPicoHz = std::max(static_cast<float>(pico_ * desviacion), desvPicoHz * 0.7f);
    nivelAudioDB = static_cast<float>(10 * std::log10(potAudio_ / cuenta + 1e-20));
    double media = sumaD_ / cuenta * desviacion;   // Hz de error de frecuencia
    bool abierto = !std::isnan(silenciador.umbralDB) ? silenciador.abierto : ruidoRefDB - ruidoDB > 10;
    if (abierto) {
        centro_ += 0.3 * media;
        centro_ = std::clamp(centro_, residuo - 6'000, residuo + 6'000);
        if (!ligero && ++deciAbierto_ > 10 && frecuencia > 0 && desvioCreible(desvioHz(), frecuencia, ppmReloj))
            ppmReloj += 0.05 * (-desvioHz() / frecuencia * 1e6 - ppmReloj);
    } else {
        deciAbierto_ = 0;
    }
    potencia_ = potRuido_ = sumaD_ = potAudio_ = 0;
    pico_ = 0;
    muestras_ = 0;
    if (!ligero) {
        espCanal.volcar();
        espDisc.volcar();
        desvioHist.meter(static_cast<float>(desvioHz()));
        ruidoHist.meter(ruidoRefDB - ruidoDB);
    }
}

// ---------------------------------------------------------------------------------------------

MezcladorNFM::MezcladorNFM(double fs, Reparto* reparto, size_t maxBloque)
    : fs_(fs), reparto_(reparto), maxBloque_(maxBloque) {
    if (BancoPolifasico::admite(fs, 100'000)) {
        pfb_ = std::make_unique<BancoPolifasico>(fs, reparto, 100'000, 10, maxBloque);
        fsAudio_ = pfb_->fsCanal / 4.0;   // 200 kHz / 4 = 50 kHz
        h4_ = diseno::pasoBajo(16'000, fsAudio_ - 16'000, pfb_->fsCanal, 70);
    } else {
        CanalizadorFino prueba(fs);
        fsAudio_ = prueba.fs2;
    }
    pasoGan_ = static_cast<float>(1.0 / (0.01 * fsAudio_));   // rampa de 10 ms al entrar/salir una segunda voz
}

MezcladorNFM::~MezcladorNFM() = default;

void MezcladorNFM::configurar(double fc, const std::vector<Entrada>& entradas, double ancho, double silenciadorDB,
                              bool desenfasis, bool c4fm, double ppmReloj, float ruidoRefDB, const AjustesMejora& mejora) {
    const bool cambioFc = !std::isfinite(fc_) || std::fabs(fc - fc_) > 0.5;
    fc_ = fc;
    std::unordered_map<int, std::unique_ptr<Canal>> viejos;
    if (!cambioFc) {
        for (auto& ch : canales_) viejos[ch->indice] = std::move(ch);
    }
    canales_.clear();
    abiertos_.clear();
    c4fm_.clear();
    const double limite = 0.5 * fs_ - 16'000;
    std::vector<int> binsUnicos;
    std::unordered_map<int, int> binASlot;
    for (const auto& e : entradas) {
        const double off = e.f - fc;
        if (std::fabs(off) > limite) continue;
        std::unique_ptr<Canal> ch;
        auto it = viejos.find(e.indice);
        if (it != viejos.end() && std::fabs(it->second->f - e.f) < 0.5) {
            ch = std::move(it->second);
            viejos.erase(it);
        } else {
            ch = std::make_unique<Canal>();
            ch->indice = e.indice;
            ch->f = e.f;
            if (pfb_) {
                const long cs = std::lround(off / pfb_->espaciado);
                int bin = static_cast<int>(cs % pfb_->m);
                if (bin < 0) bin += pfb_->m;
                ch->bin = bin;
                ch->df = off - cs * pfb_->espaciado;
                ch->dec4 = std::make_unique<DecimadorComplejo>(4, h4_, static_cast<size_t>(pfb_->maxSalidas));
                const size_t base = static_cast<size_t>(std::max(0, ch->dec4->p() - 4)) + static_cast<size_t>(rem4_);
                ch->dec4->prellenar(base);
                ch->cadena = std::make_unique<CadenaNFM>(fsAudio_, true);
                ch->cadena->ppmReloj = ppmReloj;
                ch->cadena->desenfasis = desenfasis;
                ch->cadena->c4fm = c4fm;
                ch->cadena->mejora.configurar(mejora);
                ch->cadena->fijarAncho(ancho);
                ch->cadena->silenciador.umbralDB = silenciadorDB;
                if (!std::isnan(silenciadorDB)) ch->cadena->silenciador.cerrar();
                if (std::isfinite(ruidoRefDB) && ruidoRefDB > -60.f && ruidoRefDB < 60.f) ch->cadena->ruidoRefDB = ruidoRefDB;
                ch->cadena->sintonizada(e.f, 0);
                ch->cadena->alinear();
            } else {
                ch->canFino = std::make_unique<CanalizadorFino>(fs_, maxBloque_);
                ch->canFino->sintonizar(e.f - fc);
                ch->cadena = std::make_unique<CadenaNFM>(ch->canFino->fs2, true);
                ch->cadena->ppmReloj = ppmReloj;
                ch->cadena->desenfasis = desenfasis;
                ch->cadena->c4fm = c4fm;
                ch->cadena->mejora.configurar(mejora);
                ch->cadena->fijarAncho(ancho);
                ch->cadena->silenciador.umbralDB = silenciadorDB;
                if (!std::isnan(silenciadorDB)) ch->cadena->silenciador.cerrar();
                if (std::isfinite(ruidoRefDB) && ruidoRefDB > -60.f && ruidoRefDB < 60.f) ch->cadena->ruidoRefDB = ruidoRefDB;
                ch->cadena->sintonizada(e.f, ch->canFino->residuoHz());
                ch->cadena->alinear();
            }
            Canal* ptr = ch.get();
            ch->cadena->alAudio = [ptr](const float* l, const float*, int n) {
                ptr->audio.asegurar(static_cast<size_t>(ptr->nAudio + n));
                std::memcpy(ptr->audio.p + ptr->nAudio, l, static_cast<size_t>(n) * sizeof(float));
                ptr->nAudio += n;
            };
        }
        if (pfb_) {
            auto [bit, nuevo] = binASlot.emplace(ch->bin, static_cast<int>(binsUnicos.size()));
            if (nuevo) binsUnicos.push_back(ch->bin);
            ch->slot = bit->second;
        }
        canales_.push_back(std::move(ch));
    }
    if (pfb_ && binsUnicos != pfb_->canales()) pfb_->fijarCanales(binsUnicos);
    for (const auto& ch : canales_) {
        if (ch->cadena->silenciador.abierto) abiertos_.insert(ch->indice);
        if (ch->cadena->c4fmActivo()) c4fm_[ch->indice] = ch->cadena->ysf->origen;
    }
}

void MezcladorNFM::aplicarAjustes(double ancho, double silenciadorDB, bool desenfasis, bool c4fm, double ppmReloj,
                                  const AjustesMejora& mejora) {
    for (auto& ch : canales_) {
        CadenaNFM& c = *ch->cadena;
        if (c.ancho != ancho) { c.fijarAncho(ancho); c.alinear(); }
        c.silenciador.umbralDB = silenciadorDB;
        if (std::isnan(silenciadorDB)) c.silenciador.abierto = true;
        c.desenfasis = desenfasis;
        c.c4fm = c4fm;
        c.ppmReloj = ppmReloj;
        c.mejora.configurar(mejora);
    }
}

int MezcladorNFM::procesar(const float* re, const float* im, int n, float* salida) {
    if (canales_.empty()) { abiertos_.clear(); c4fm_.clear(); return 0; }
    int mEsp = 0;
    if (pfb_) {
        pfb_->procesar(re, im, n);
        const int cuenta = pfb_->cuenta;
        if (cuenta <= 0) return 0;
        mEsp = (rem4_ + cuenta) / 4;
        rem4_ = (rem4_ + cuenta) % 4;
        auto trabajo = [&](int j) {
            Canal& ch = *canales_[static_cast<size_t>(j)];
            BufC& sub = pfb_->salida(static_cast<size_t>(ch.slot));
            ch.mez.asegurar(static_cast<size_t>(cuenta));
            ch.nco.fijar(ch.df, pfb_->fsCanal);
            for (int k = 0; k < cuenta; k++) {
                float s, c;
                ch.nco.siguiente(s, c);
                ch.mez.re[k] = sub.re[k] * c + sub.im[k] * s;
                ch.mez.im[k] = sub.im[k] * c - sub.re[k] * s;
            }
            ch.ch.asegurar(static_cast<size_t>(mEsp + 8));
            int m = ch.dec4->procesar(ch.mez.re.p, ch.mez.im.p, cuenta, ch.ch.re.p, ch.ch.im.p);
            ch.nAudio = 0;
            if (m > 0) {
                ch.audio.asegurar(static_cast<size_t>(m + 8));
                ch.cadena->procesar(ch.ch.re.p, ch.ch.im.p, m);
            }
        };
        if (reparto_ && canales_.size() >= 2) reparto_->paraCada(static_cast<int>(canales_.size()), trabajo);
        else for (int j = 0; j < static_cast<int>(canales_.size()); j++) trabajo(j);
        if (mEsp <= 0) return 0;
    } else {
        auto trabajo = [&](int j) {
            Canal& ch = *canales_[static_cast<size_t>(j)];
            ch.ch.asegurar(static_cast<size_t>(n / std::max(1, ch.canFino->d1 * ch.canFino->d2) + 32));
            int m = ch.canFino->procesar(re, im, n, ch.ch.re.p, ch.ch.im.p);
            ch.nAudio = 0;
            if (m > 0) {
                ch.audio.asegurar(static_cast<size_t>(m + 8));
                ch.cadena->procesar(ch.ch.re.p, ch.ch.im.p, m);
            }
        };
        if (reparto_ && canales_.size() >= 2) reparto_->paraCada(static_cast<int>(canales_.size()), trabajo);
        else for (int j = 0; j < static_cast<int>(canales_.size()); j++) trabajo(j);
        mEsp = canales_[0]->nAudio;
    }
    abiertos_.clear();
    c4fm_.clear();
    int nAbiertos = 0;
    int mOut = mEsp;
    for (const auto& ch : canales_) {
        if (ch->cadena->silenciador.abierto) { abiertos_.insert(ch->indice); nAbiertos++; }
        if (ch->cadena->c4fmActivo()) c4fm_[ch->indice] = ch->cadena->ysf->origen;
        mOut = std::min(mOut, ch->nAudio);
    }
    if (mOut <= 0) return 0;
    std::memset(salida, 0, static_cast<size_t>(mOut) * sizeof(float));
    for (const auto& ch : canales_) {
        const float* a = ch->audio.p;
        for (int k = 0; k < mOut; k++) salida[k] += a[k];
    }
    // Normalización suave a potencia constante (1/√N) según cuántos canales abren silenciador a la vez
    const float objetivo = 1.0f / std::sqrt(static_cast<float>(std::max(1, nAbiertos)));
    for (int k = 0; k < mOut; k++) {
        ganancia_ += std::fmax(-pasoGan_, std::fmin(pasoGan_, objetivo - ganancia_));
        salida[k] *= ganancia_;
    }
    return mOut;
}

}  // namespace sintonia
