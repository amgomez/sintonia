// Imagen de una densidad (visual.h).
#include "visual.h"

#include <cmath>

namespace sintonia {

void Densidad::imagen(std::vector<uint8_t>& px, float compresion) const {
    px.assign(a_.size(), 0);
    float mx = 0;
    for (float v : a_) mx = std::max(mx, v);
    if (!(mx > 0)) return;
    float inv = compresion / mx;
    float den = 1 / std::log1p(compresion);
    for (size_t k = 0; k < a_.size(); k++) {
        if (a_[k] > 0) {
            float t = std::log1p(a_[k] * inv) * den;
            px[k] = static_cast<uint8_t>(std::min(255, std::max(1, static_cast<int>(t * 255))));
        }
    }
}

}  // namespace sintonia
