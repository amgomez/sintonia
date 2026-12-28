// Espectro de una grabación cs8: media, máximo retenido y ocupación en el tiempo por bin, y las señales que destacan.
// uso: espectro fichero.cs8 fc_Hz fs_Hz
#include <fftw3.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>
int main(int argc, char** argv) {
    const char* nom = argv[1];
    double fc = atof(argv[2]), fs = atof(argv[3]);
    const int N = 8192;
    FILE* f = fopen(nom, "rb");
    std::vector<int8_t> buf(2 * N);
    fftwf_complex* in = fftwf_alloc_complex(N);
    fftwf_complex* out = fftwf_alloc_complex(N);
    fftwf_plan p = fftwf_plan_dft_1d(N, in, out, FFTW_FORWARD, FFTW_ESTIMATE);
    std::vector<float> w(N);
    for (int i = 0; i < N; i++) w[i] = 0.35875 - 0.48829 * cos(2 * M_PI * i / N) + 0.14128 * cos(4 * M_PI * i / N) - 0.01168 * cos(6 * M_PI * i / N);
    // bloques de 20 ms (≈19 FFT a 8 Msps), para la ocupación en el tiempo
    const int porBloque = std::max(1, (int)(0.02 * fs / N));
    std::vector<double> media(N, 0), acc(N, 0);
    std::vector<std::vector<float>> bloques;
    int nf = 0, enBloque = 0;
    while (fread(buf.data(), 1, 2 * N, f) == (size_t)(2 * N)) {
        for (int i = 0; i < N; i++) { in[i][0] = buf[2 * i] * w[i]; in[i][1] = buf[2 * i + 1] * w[i]; }
        fftwf_execute(p);
        for (int k = 0; k < N; k++) {
            int j = (k + N / 2) % N;
            double pw = out[k][0] * out[k][0] + out[k][1] * out[k][1];
            media[j] += pw; acc[j] += pw;
        }
        nf++;
        if (++enBloque == porBloque) {
            std::vector<float> b(N);
            for (int j = 0; j < N; j++) b[j] = 10 * log10(acc[j] / porBloque + 1e-12);
            bloques.push_back(b);
            std::fill(acc.begin(), acc.end(), 0); enBloque = 0;
        }
    }
    std::vector<float> mdb(N), mx(N, -1e9), ocup(N, 0);
    for (int j = 0; j < N; j++) mdb[j] = 10 * log10(media[j] / nf + 1e-12);
    std::vector<float> o = mdb; std::nth_element(o.begin(), o.begin() + N / 2, o.end());
    float suelo = o[N / 2];
    for (auto& b : bloques) for (int j = 0; j < N; j++) { mx[j] = std::max(mx[j], b[j]); if (b[j] > suelo + 6) ocup[j] += 1; }
    for (auto& v : ocup) v /= bloques.size();
    printf("%d FFT de %d, %zu bloques de 20 ms, suelo (mediana de la media) %.1f dB\n", nf, N, bloques.size(), suelo);
    // señales: tramos contiguos con el máximo retenido 8 dB sobre el suelo, ignorando ±40 kHz de la continua
    double df = fs / N;
    printf("%10s %8s %8s %8s %7s %7s\n", "MHz", "ancho_kHz", "media_dB", "max_dB", "ocup_%", "pico_kHz");
    for (int j = 0; j < N;) {
        if (mx[j] - suelo < 8 || std::fabs((j - N / 2) * df) < 40e3) { j++; continue; }
        int a = j; while (j < N && mx[j] - suelo >= 8) j++;
        int b = j - 1, kp = a;
        float om = 0, mm = -1e9;
        for (int k = a; k <= b; k++) { if (mx[k] > mx[kp]) kp = k; om = std::max(om, ocup[k]); mm = std::max(mm, mdb[k]); }
        printf("%10.4f %8.1f %8.1f %8.1f %7.1f\n", (fc + (kp - N / 2) * df) / 1e6, (b - a + 1) * df / 1e3, mm - suelo, mx[kp] - suelo, 100 * om);
    }
}
