// Capa de enlace y de aplicación del RDS (IEC 62106 / EN 50067), de RDSDatos.swift.
// Bloque de 26 bits = 16 de información + 10 de comprobación: el resto de m(x)·x¹⁰ módulo
// g(x) = x¹⁰+x⁸+x⁷+x⁵+x⁴+x³+1, sumado (XOR) a la palabra de desplazamiento del bloque (A, B, C, C', D).
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "util.h"

namespace sintonia {

class DecodificadorRDS {
public:
    static const uint32_t desplazamientos[5];   // A B C C' D
    static const char* const nombres[5];
    static const int posicion[5];
    static const char* const nombresPTY[32];
    static uint32_t crc10(uint32_t info);
    static uint32_t sindrome(uint32_t b) { return crc10(b >> 10) ^ (b & 0x3FF); }
    static std::string caracter(uint8_t v);
    static std::string texto(const uint8_t* bytes, int n);
    static std::string textoRT(const uint8_t* bytes, const bool* recibido, int n);

    explicit DecodificadorRDS(bool guardarBits = false) : guardarBits_(guardarBits) { reiniciar(); }
    void reiniciar();
    void recibir(uint8_t bit);
    double bler() const { return ventanaBLER_.llenos > 0 ? ventanaBLER_.media() : 1; }

    struct Marca { std::string nombre; int estado; };   // estado: 0 bueno, 1 corregido, 2 malo
    struct Hora { bool valida = false; int anio = 0, mes = 0, dia = 0, h = 0, mi = 0; int desfase = 0; };  // desfase en s
    /// Hora local con el desfase de la emisora, como la enseña la app: «13 dic 2026 · 14:05 (UTC+1)».
    std::string horaTexto() const;
    /// Para --analiza: «2026-12-13 14:05 (UTC+1.0)».
    std::string horaISO() const;

    bool sincronizado = false;
    long bloques = 0, bloquesBuenos = 0, bloquesCorregidos = 0, bitsCorregidos = 0, grupos = 0;
    std::map<std::string, int> recuentoGrupos;
    bool hayPI = false;
    uint16_t pi = 0;
    int pty = -1;
    bool tp = false, ta = false, musica = true;
    uint8_t ps[8];
    bool psRecibido[8];
    std::string psEstable;
    uint8_t rt[64];
    bool rtRecibido[64];
    std::string rtCompleto;
    Hora hora;
    std::set<int> afs;   // kHz
    // Bits recientes (sólo la emisora sintonizada): anillo de 512 e índice global del último
    std::vector<uint8_t> bitsRecientes() const;
    std::map<long, Marca> marcas;   // índice global del primer bit del bloque
    long indiceBit = 0;

private:
    void aceptarBloque(uint32_t b, int desp, int estado);
    void cerrarGrupo();
    void limpiarMarcas();
    void poner(int i, uint8_t v) { if (i < 64) { rt[i] = v; rtRecibido[i] = true; } }

    bool guardarBits_;
    uint32_t registro_ = 0;
    long bitsTotales_ = 0;
    bool hayCandidato_ = false;
    long candPos_ = 0;
    int candDesp_ = 0;
    int bitsEnBloque_ = 0, posEsperada_ = 0;
    bool historial_[50];
    int posHistorial_ = 0;
    bool hayGrupo_[4];
    uint16_t grupo_[4];
    int tipoBloqueC_ = 2;
    Ventana ventanaBLER_{200};
    std::set<int> psSegmentos_;
    std::string psCandidato_;
    int rtAB_ = -1;
    uint8_t anillo_[512];
    long escritos_ = 0;
};

}  // namespace sintonia
