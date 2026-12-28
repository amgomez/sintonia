#include "polifasico.h"

#include <chrono>
#include <cmath>

#include "filtros.h"

namespace sintonia {

namespace {
double ahora() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// Trasposición por teselas: entrada [filas][cols] → salida [cols][filas].
void trasponer(const float* __restrict a, float* __restrict b, int filas, int cols) {
    const int T = 32;
    for (int r0 = 0; r0 < filas; r0 += T) {
        int r1 = std::min(filas, r0 + T);
        for (int c0 = 0; c0 < cols; c0 += T) {
            int c1 = std::min(cols, c0 + T);
            for (int r = r0; r < r1; r++)
                for (int c = c0; c < c1; c++) b[static_cast<size_t>(c) * filas + r] = a[static_cast<size_t>(r) * cols + c];
        }
    }
}

/// Correlación: y[w] = Σ_r h[r]·x[w + r], w = 0..u−1 (vDSP_conv con paso de filtro positivo).
void correlar(const float* __restrict x, const float* __restrict h, float* __restrict y, int u, int k) {
    for (int w = 0; w < u; w++) y[w] = 0;
    for (int r = 0; r < k; r++) {
        const float c = h[r];
        const float* __restrict xr = x + r;
        for (int w = 0; w < u; w++) y[w] += c * xr[w];
    }
}
}  // namespace

bool BancoPolifasico::admite(double fs, double espaciado) {
    double mm = fs / espaciado;
    if (std::fabs(mm - std::round(mm)) > 1e-6) return false;
    int n = static_cast<int>(std::round(mm));
    return n >= 8 && n % 2 == 0;
}

BancoPolifasico::BancoPolifasico(double fs_, Reparto* reparto, double espaciado_, int ramasPorCanal, size_t maxBloque)
    : fs(fs_), espaciado(espaciado_), reparto_(reparto), xr_(1), xi_(1), tr_(1), ti_(1), sr_(1), si_(1),
      eR_(1), eI_(1), oR_(1), oI_(1) {
    m = static_cast<int>(std::round(fs / espaciado));
    d = m / 2;
    k = ramasPorCanal;
    l = k * m;
    fsCanal = fs / d;
    bordePaso = 0.8 * espaciado;
    bordeEliminada = 1.2 * espaciado;
    double df = (bordeEliminada - bordePaso) / fs;
    atenuacion = 2.285 * 2 * PI * df * (l - 1) + 8;
    double beta = atenuacion > 50 ? 0.1102 * (atenuacion - 8.7)
                                  : 0.5842 * std::pow(atenuacion - 21, 0.4) + 0.07886 * (atenuacion - 21);
    prototipo = diseno::sincKaiser(l, espaciado / fs, beta);
    ramas_.assign(m, std::vector<float>(k));
    for (int i = 0; i < m; i++)
        for (int r = 0; r < k; r++) ramas_[i][r] = prototipo[static_cast<size_t>(r) * m + i];
    size_t cap = l + maxBloque + m;
    xr_.asegurar(cap); xi_.asegurar(cap); tr_.asegurar(cap); ti_.asegurar(cap);
    maxSalidas = static_cast<int>((maxBloque / d + 4) & ~static_cast<size_t>(1));
    sr_.asegurar(static_cast<size_t>(maxSalidas) * m);
    si_.asegurar(static_cast<size_t>(maxSalidas) * m);
    tramos_ = std::max(1, std::min(8, reparto ? reparto->hilos() + 1 : 1));
    potencias.assign(m, 0.0);
    std::lock_guard<std::mutex> g(cerrojoFFTW());
    tramosDFT_.resize(tramos_);
    // Cada tramo, un bloque para la entrada y otro para la salida, con la parte imaginaria a una distancia fija de la
    // real (mp, múltiplo de 16 floats para conservar la alineación). El manual de FFTW lo exige para ejecutar un plan
    // de arrays partidos con otros arrays: ii − ri e io − ro iguales que al planificar. Con cada parte pedida por
    // separado, esa distancia dependía de cómo estuviera el heap, y con FFTW_MEASURE el planificador podía elegir un
    // algoritmo que dependiera de ella: el plan reventaba al ejecutarse con los arrays de otro tramo (pasaba con
    // M = 100, tras usar la AM).
    const int mp = (m + 15) / 16 * 16;
    for (auto& t : tramosDFT_) {
        t.inR = fftwf_alloc_real(2 * static_cast<size_t>(mp)); t.inI = t.inR + mp;
        t.outR = fftwf_alloc_real(2 * static_cast<size_t>(mp)); t.outI = t.outR + mp;
        t.pot.assign(m, 0.0);
    }
    fftwf_iodim dim{m, 1, 1};
    auto& t0 = tramosDFT_[0];
    // DFT directa en formato partido (FFTW la da siempre con e^{−j…}); se ejecuta con los buffers de cada tramo,
    // con la misma alineación y la misma distancia entre real e imaginaria que los del plan.
    plan_ = fftwf_plan_guru_split_dft(1, &dim, 0, nullptr, t0.inR, t0.inI, t0.outR, t0.outI, FFTW_MEASURE);
}

BancoPolifasico::~BancoPolifasico() {
    std::lock_guard<std::mutex> g(cerrojoFFTW());
    fftwf_destroy_plan(plan_);
    for (auto& t : tramosDFT_) { fftwf_free(t.inR); fftwf_free(t.outR); }
}

int BancoPolifasico::canal(double hz) const {
    int c = static_cast<int>(std::round(hz / espaciado));
    c %= m;
    if (c < 0) c += m;
    return c;
}

void BancoPolifasico::fijarCanales(const std::vector<int>& cs) {
    canales_ = cs;
    salidas_.clear();
    for (size_t j = 0; j < cs.size(); j++) salidas_.push_back(std::make_unique<BufC>(maxSalidas));
}

void BancoPolifasico::vaciarPotencias() {
    std::fill(potencias.begin(), potencias.end(), 0.0);
    ventanasPotencia = 0;
}

void BancoPolifasico::procesar(const float* ir, const float* iq, int n) {
    xr_.asegurar(guardadas_ + n + m);
    xi_.asegurar(guardadas_ + n + m);
    std::memcpy(xr_.p + guardadas_, ir, n * sizeof(float));
    std::memcpy(xi_.p + guardadas_, iq, n * sizeof(float));
    size_t total = guardadas_ + n;
    cuenta = 0;
    // nº par de ventanas tal que (nv/2 + K)·M = nv·D + L muestras estén disponibles
    if (total < static_cast<size_t>(l + 2 * d)) { guardadas_ = total; return; }
    int nv = static_cast<int>((total - l) / d);
    nv = std::min(nv & ~1, maxSalidas);
    if (nv < 2) { guardadas_ = total; return; }
    const int u = nv / 2;          // ventanas pares (= impares)
    const int filas = u + k;       // filas de M muestras que se usan
    tr_.asegurar(static_cast<size_t>(filas) * m);
    ti_.asegurar(static_cast<size_t>(filas) * m);
    double t0 = ahora();
    trasponer(xr_.p, tr_.p, filas, m);
    trasponer(xi_.p, ti_.p, filas, m);
    double t1 = ahora();
    tiempos[0] += t1 - t0;

    size_t mu = static_cast<size_t>(m) * u;
    eR_.asegurar(mu); eI_.asegurar(mu); oR_.asegurar(mu); oI_.asegurar(mu);
    // 1) Sumas por ramas, contiguas: e*[rama][u] (ventanas pares) y o*[rama][u] (impares)
    const int tramosRamas = 4;
    const float *TR = tr_.p, *TI = ti_.p;
    float *ER = eR_.p, *EI = eI_.p, *OR = oR_.p, *OI = oI_.p;
    auto ramasTramo = [&](int t) {
        int i0 = m * t / tramosRamas, i1 = m * (t + 1) / tramosRamas;
        for (int i = i0; i < i1; i++) {
            const float* h = ramas_[i].data();
            size_t col = static_cast<size_t>(i) * filas;
            correlar(TR + col, h, ER + static_cast<size_t>(i) * u, u, k);
            correlar(TI + col, h, EI + static_cast<size_t>(i) * u, u, k);
            int j = i + d;
            size_t desp = j < m ? static_cast<size_t>(j) * filas : static_cast<size_t>(j - m) * filas + 1;
            correlar(TR + desp, h, OR + static_cast<size_t>(i) * u, u, k);
            correlar(TI + desp, h, OI + static_cast<size_t>(i) * u, u, k);
        }
    };
    if (reparto_) reparto_->paraCada(std::min(m, tramosRamas), ramasTramo);
    else for (int t = 0; t < std::min(m, tramosRamas); t++) ramasTramo(t);
    double t2 = ahora();
    tiempos[1] += t2 - t1;

    // 2) Trasposición a [ventana][rama]: pares en la primera mitad, impares en la segunda
    sr_.asegurar(2 * mu);
    si_.asegurar(2 * mu);
    trasponer(ER, sr_.p, m, u);
    trasponer(EI, si_.p, m, u);
    trasponer(OR, sr_.p + mu, m, u);
    trasponer(OI, si_.p + mu, m, u);
    double t3 = ahora();
    tiempos[2] += t3 - t2;

    // 3) Una DFT por ventana. La ventana 2w está en la fila w de la mitad par; la 2w+1, en la impar.
    const int ncan = static_cast<int>(canales_.size());
    std::vector<float*> destR(ncan), destI(ncan);
    for (int j = 0; j < ncan; j++) { destR[j] = salidas_[j]->re.p; destI[j] = salidas_[j]->im.p; }
    const int* cans = canales_.data();
    const long base = indice_;
    const int tramos = std::min(tramos_, std::max(1, u / 64));
    const float *SR = sr_.p, *SI = si_.p;
    const int M = m;
    auto dftTramo = [&](int t) {
        Tramo& tr = tramosDFT_[t];
        int a = u * t / tramos, b = u * (t + 1) / tramos;
        for (int w = a; w < b; w++) {
            for (int paridad = 0; paridad < 2; paridad++) {
                int v = 2 * w + paridad;
                size_t fila = static_cast<size_t>(paridad) * u + w;
                std::memcpy(tr.inR, SR + fila * M, M * sizeof(float));
                std::memcpy(tr.inI, SI + fila * M, M * sizeof(float));
                fftwf_execute_split_dft(plan_, tr.inR, tr.inI, tr.outR, tr.outI);
                long global = base + v;
                if ((global & 15) == 0) {
                    for (int c = 0; c < M; c++)
                        tr.pot[c] += static_cast<double>(tr.outR[c] * tr.outR[c] + tr.outI[c] * tr.outI[c]);
                    tr.ventanas++;
                }
                bool impar = (global & 1) == 1;
                for (int j = 0; j < ncan; j++) {
                    int c = cans[j];
                    float signo = (impar && (c & 1) == 1) ? -1.f : 1.f;
                    destR[j][v] = signo * tr.outR[c];
                    destI[j][v] = signo * tr.outI[c];
                }
            }
        }
    };
    if (reparto_ && tramos > 1) reparto_->paraCada(tramos, dftTramo);
    else for (int t = 0; t < tramos; t++) dftTramo(t);
    tiempos[3] += ahora() - t3;
    indice_ += nv;
    for (int t = 0; t < tramos; t++) {
        Tramo& tr = tramosDFT_[t];
        for (int c = 0; c < m; c++) { potencias[c] += tr.pot[c]; tr.pot[c] = 0; }
        ventanasPotencia += tr.ventanas;
        tr.ventanas = 0;
    }
    cuenta = nv;
    size_t consumidas = static_cast<size_t>(nv) * d;
    size_t quedan = total - consumidas;
    std::memmove(xr_.p, xr_.p + consumidas, quedan * sizeof(float));
    std::memmove(xi_.p, xi_.p + consumidas, quedan * sizeof(float));
    guardadas_ = quedan;
}

}  // namespace sintonia
