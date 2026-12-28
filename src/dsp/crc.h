// Códigos de redundancia cíclica bit a bit (el primero, el más significativo) y corrección de un bit por síndrome.
//
// Un mensaje de k bits de datos D y r de paridad P se ve como un polinomio en GF(2). La paridad es el resto
//   P(x) = D(x)·x^r mod G(x),
// con G(x) el polinomio generador, de grado r. Al recibir, el síndrome
//   s = resto(datos recibidos) ⊕ paridad recibida
// es 0 si no hay error. Como el código es lineal, s sólo depende del error e: s = resto(e). Con un único bit erróneo
// hay tantos síndromes posibles como posiciones; si son todos distintos, el síndrome dice qué bit cambiar.
//
// Mode S: r = 24 y G(x) = x^24 + x^23 + … + x^13 + x^12 + x^10 + x^3 + 1 (0x1FFF409). En las respuestas a un radar
// la paridad se transmite mezclada con la dirección del avión (P ⊕ A): allí el síndrome no es 0 sino A.
#pragma once
#include <cstdint>
#include <map>
#include <vector>

namespace sintonia {

class CRC {
public:
    /// `generador` sin el bit de x^grado (0xFFF409 para Mode S, con grado 24).
    CRC(uint32_t generador, int grado);
    /// Resto de D(x)·x^r entre G(x), con D los `n` primeros bits de `bits` (un bit por byte, 0 o 1).
    uint32_t resto(const uint8_t* bits, int n) const;
    /// Los r bits de `bits` como número (la paridad recibida).
    uint32_t leer(const uint8_t* bits) const;
    /// Síndrome de un mensaje de `total` bits (los r últimos, la paridad).
    uint32_t sindrome(const uint8_t* bits, int total) const { return resto(bits, total - r) ^ leer(bits + total - r); }
    /// Posición del único bit erróneo que da el síndrome `s` en un mensaje de `total` bits, o −1.
    int bitErroneo(uint32_t s, int total);

    const int r;

private:
    uint32_t g_, mascara_;
    std::map<int, std::map<uint32_t, int>> tablas_;   // por largo del mensaje: síndrome → posición
};

}  // namespace sintonia
