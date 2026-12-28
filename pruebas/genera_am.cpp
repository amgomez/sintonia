// Grabación AM sintética para probar el modo AM sin antena: 8 Msps, centro 121 MHz, una emisora en 123 MHz + 1,7 kHz
// (como un error de reloj) modulada al 60 % con 1 kHz, otra en 122,5 MHz y ruido. g++ -O2 -o /tmp/genera genera_am.cpp
// y lanzarlo donde se quiera el am-8M-121.cs8 (96 MB) y su .json; luego: sintonia --fichero am-8M-121.cs8.
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <random>
#include <vector>
int main() {
  const double fs = 8e6, fc = 121e6, f1 = 123e6 + 1700, f2 = 122.5e6, dur = 6;
  std::mt19937 r(1); std::normal_distribution<double> g(0, 1);
  FILE* o = std::fopen("am-8M-121.cs8", "wb");
  std::vector<int8_t> b(2 * 1000000);
  double p1 = 0, p2 = 0, pm = 0, pm2 = 0;
  long n = (long)(fs * dur);
  for (long k = 0; k < n;) {
    int m = 0;
    for (; m < 1000000 && k < n; m++, k++) {
      double a1 = 20 * (1 + 0.6 * std::sin(pm)), a2 = 6 * (1 + 0.5 * std::sin(pm2));
      double i = a1 * std::cos(p1) + a2 * std::cos(p2) + 3 * g(r), q = a1 * std::sin(p1) + a2 * std::sin(p2) + 3 * g(r);
      p1 += 2 * M_PI * (f1 - fc) / fs; p2 += 2 * M_PI * (f2 - fc) / fs;
      pm += 2 * M_PI * 1000 / fs; pm2 += 2 * M_PI * 400 / fs;
      b[2 * m] = (int8_t)std::lround(std::fmax(-127, std::fmin(127, i)));
      b[2 * m + 1] = (int8_t)std::lround(std::fmax(-127, std::fmin(127, q)));
    }
    std::fwrite(b.data(), 1, 2 * m, o);
  }
  std::fclose(o);
  std::FILE* j = std::fopen("am-8M-121.json", "w");
  std::fprintf(j, "{\"fs\":8000000,\"fc\":121000000}\n");
  std::fclose(j);
}
