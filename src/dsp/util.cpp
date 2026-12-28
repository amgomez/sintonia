// Tabla del seno, cerrojo de FFTW y formato de números (util.h).
#include "util.h"

#include <cmath>
#include <cstdio>

namespace sintonia {

float SENO[4097];
namespace {
struct IniciaSeno {
    IniciaSeno() {
        for (int k = 0; k <= 4096; k++) SENO[k] = static_cast<float>(std::sin(2 * PI * k / 4096.0));
    }
} iniciaSeno;
}  // namespace

std::mutex& cerrojoFFTW() {
    static std::mutex m;
    return m;
}

std::string num(double v, int dec, bool signo, int ancho) {
    std::string t;
    if (!std::isfinite(v)) {
        t = "nan";
    } else {
        char b[64];
        std::snprintf(b, sizeof b, signo ? "%+.*f" : "%.*f", dec, v);
        t = b;
    }
    if (static_cast<int>(t.size()) < ancho) t = std::string(ancho - t.size(), ' ') + t;
    return t;
}

}  // namespace sintonia
