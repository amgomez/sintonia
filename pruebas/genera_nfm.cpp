// Grabación de FM estrecha sintética para probar la FM estrecha y el escáner sin antena: 8 Msps, centro 444 MHz,
// 8 s en bucle. PMR 3 (446,03125 MHz) habla de 0,5 a 2,5 s (1 kHz, subtono 88,5 Hz) y PMR 8 (446,09375 MHz) de
// 3,5 a 5,5 s (600 Hz, subtono 123,0 Hz); las dos llegan 1,5 kHz por encima (un error de reloj) y con ruido.
// g++ -O2 -o /tmp/genera genera_nfm.cpp y lanzarlo donde se quiera el nfm-8M-444.cs8 (128 MB) y su .json.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>
int main() {
  const double fs = 8e6, fc = 444e6, dur = 8, error = 1500;
  struct Emisora { double f, tono, subtono, desde, hasta, fase = 0, pt = 0, ps = 0; };
  std::vector<Emisora> e = {{446.03125e6, 1000, 88.5, 0.5, 2.5}, {446.09375e6, 600, 123.0, 3.5, 5.5}};
  std::mt19937 r(2); std::normal_distribution<double> g(0, 1);
  FILE* o = std::fopen("nfm-8M-444.cs8", "wb");
  std::vector<int8_t> b(2 * 1000000);
  long n = static_cast<long>(fs * dur);
  for (long k = 0; k < n;) {
    int m = 0;
    for (; m < 1000000 && k < n; m++, k++) {
      double t = k / fs, i = 3 * g(r), q = 3 * g(r);
      for (auto& x : e) {
        // la desviación: tono a 1,5 kHz y subtono a 0,35 kHz de pico
        double dev = 1500 * std::sin(x.pt) + 350 * std::sin(x.ps);
        x.pt += 2 * M_PI * x.tono / fs; x.ps += 2 * M_PI * x.subtono / fs;
        x.fase += 2 * M_PI * (x.f + error - fc + dev) / fs;
        if (t >= x.desde && t < x.hasta) { i += 25 * std::cos(x.fase); q += 25 * std::sin(x.fase); }
      }
      b[2 * m] = static_cast<int8_t>(std::lround(std::fmax(-127, std::fmin(127, i))));
      b[2 * m + 1] = static_cast<int8_t>(std::lround(std::fmax(-127, std::fmin(127, q))));
    }
    std::fwrite(b.data(), 1, 2 * m, o);
  }
  std::fclose(o);
  FILE* j = std::fopen("nfm-8M-444.json", "w");
  std::fprintf(j, "{\"fs\":8000000,\"fc\":444000000}\n");
  std::fclose(j);
}
