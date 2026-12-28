#include "crc.h"

namespace sintonia {

CRC::CRC(uint32_t generador, int grado)
    : r(grado), g_(generador), mascara_(grado >= 32 ? 0xFFFFFFFFu : (1u << grado) - 1) {}

uint32_t CRC::resto(const uint8_t* bits, int n) const {
    // División larga: el registro guarda el resto parcial; cada bit de datos entra por arriba y, si sale un 1 por
    // el grado r, se resta (⊕) el generador. Equivale a dividir D(x)·x^r, sin tener que añadir los r ceros.
    uint32_t reg = 0;
    for (int i = 0; i < n; i++) {
        uint32_t sale = (reg >> (r - 1)) & 1u;
        reg = (reg << 1) & mascara_;
        if (sale ^ (bits[i] & 1u)) reg ^= g_;
    }
    return reg;
}

uint32_t CRC::leer(const uint8_t* bits) const {
    uint32_t v = 0;
    for (int i = 0; i < r; i++) v = (v << 1) | (bits[i] & 1u);
    return v;
}

int CRC::bitErroneo(uint32_t s, int total) {
    auto it = tablas_.find(total);
    if (it == tablas_.end()) {
        // El síndrome de cada error de un bit: el resto del error si cae en los datos, el propio bit si cae en la
        // paridad. Si dos posiciones dieran el mismo, no se podría decidir: se quitan las dos.
        std::map<uint32_t, int> t;
        std::vector<int> repetidos;
        std::vector<uint8_t> e(static_cast<size_t>(total), 0);
        for (int i = 0; i < total; i++) {
            e[static_cast<size_t>(i)] = 1;
            uint32_t si = sindrome(e.data(), total);
            e[static_cast<size_t>(i)] = 0;
            if (!t.emplace(si, i).second) repetidos.push_back(static_cast<int>(si));
        }
        for (int si : repetidos) t.erase(static_cast<uint32_t>(si));
        it = tablas_.emplace(total, std::move(t)).first;
    }
    auto p = it->second.find(s);
    return p == it->second.end() ? -1 : p->second;
}

}  // namespace sintonia
