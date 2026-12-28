// Mode S y ADS-B: comprobar la paridad de cada mensaje, decodificarlo y llevar la tabla de aviones.
//
// Formatos (DF, los 5 primeros bits) que se aceptan y cómo se comprueba su paridad (los 24 últimos bits):
//   DF17/18  ADS-B (squitter extendido): la paridad es el CRC tal cual. Síndrome 0, bueno; si no, el síndrome dice qué
//            bit falló (un error de un bit en 112 da 112 síndromes distintos) y se corrige, salvo en el propio DF.
//   DF11     respuesta a la llamada general: CRC ⊕ el identificador del interrogador (7 bits). Con síndrome 0 da de alta
//            al avión; con otro menor de 128, sólo si ya se le conoce.
//   DF0/4/5/16/20/21  respuestas a un radar o a otro avión: CRC ⊕ la dirección del avión, que no va en otro sitio. El
//            síndrome ES la dirección candidata, y el mensaje se acepta si es la de un avión ya visto con paridad limpia
//            (DF11/17/18). Un error da una dirección al azar entre 2²⁴, que casi nunca está en la tabla.
// Comm-B (DF20/21): 56 bits de un registro (BDS) que pidió el radar, sin decir cuál. Se adivina por plausibilidad: cada
// registro tiene bits de estado que deben anular su campo, bits reservados a 0 y rangos físicos; si encajan varios, se
// desempata con lo que ya dice el ADS-B del mismo avión (velocidad, rumbo, altitud). Si sigue habiendo duda, se descarta.
//
// CPR (Compact Position Reporting): la latitud y la longitud van en 17 bits cada una, como fracción de una zona.
// En vuelo hay 60 zonas de latitud en los mensajes «pares» y 59 en los «impares» (de 6° y 6,1°); en tierra, cuatro
// veces más pequeñas (90° en vez de 360°). Un mensaje solo deja la posición ambigua módulo la zona; un par y un impar
// recibidos en menos de 10 s la fijan sin ambigüedad (decodificación global, como un nonio), y después basta un mensaje
// y una referencia a menos de media zona (decodificación local: la posición anterior del avión o la del receptor).
#pragma once
#include <climits>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "crc.h"
#include "json.h"

namespace sintonia {

/// Un mensaje Mode S tal como sale del demodulador, y lo que dice su paridad.
struct MensajeModoS {
    enum class Paridad { LIMPIA, CORREGIDA, DIRECCION, INTERROGADOR, MALA };
    uint8_t bits[112] = {};
    int largo = 0;                 // 56 o 112
    int df = -1;
    uint32_t icao = 0;
    Paridad paridad = Paridad::MALA;
    uint32_t crc = 0, recibida = 0, sindrome = 0;   // resto de los datos, paridad recibida y su ⊕
    int bitCorregido = -1;
    double t = 0;                  // s de señal
    float nivelDB = -200, snrDB = 0;
    int dudosos = 0;               // bits con las dos mitades parecidas
    std::string tipo;              // breve: «ADS-B posición», «DF5 squawk», «Comm-B 5,0»…
    std::string descripcion;       // lo decodificado, en una línea

    uint32_t campo(int desde, int n) const {
        uint32_t v = 0;
        for (int i = 0; i < n; i++) v = (v << 1) | bits[desde + i];
        return v;
    }
    std::string hex() const;
    static const char* nombreParidad(Paridad p);
};

/// Lo que se sabe de un avión.
struct Avion {
    uint32_t icao = 0;
    std::string vuelo, categoria;
    double tPrimero = 0, tUltimo = 0;
    long mensajes = 0;
    float nivelDB = -200;
    bool adsb = false;             // se le ha oído un DF17/18
    bool limpio = false;           // algún mensaje suyo con la paridad limpia: se aceptan sus respuestas a radar
    int altitud = INT_MIN, altGNSS = INT_MIN;   // pies
    bool enTierra = false;
    int squawk = -1, emergencia = 0;
    double gs = NAN, rumbo = NAN, vr = NAN, tVel = -1e9;   // ADS-B: velocidad sobre el suelo (kt), derrota, ft/min
    double rumboMag = NAN, ias = NAN, tas = NAN, mach = NAN;
    double alabeo = NAN, tasaGiro = NAN, vrBaro = NAN, vrIns = NAN, gsB = NAN, derrotaB = NAN;   // Comm-B
    double altSel = NAN, qnh = NAN, rumboSel = NAN;
    double tCommB = -1e9;
    std::string bds;               // registros Comm-B oídos («2,0 5,0 6,0»)
    double lat = NAN, lon = NAN, tPos = -1e9;
    std::string tipoPos;           // cómo se resolvió la última: global, local (avión), local (receptor)
    struct CPR { int lat = 0, lon = 0; double t = -1e9; bool sup = false; } par, impar;
    int versionADSB = -1;
};

namespace modos {
/// Altitud del campo AC de 13 bits (DF0/4/16/20), en pies; INT_MIN si no la hay o es métrica.
int altitudAC13(uint32_t ac);
/// Altitud del campo de 12 bits del ADS-B (el AC sin el bit M).
int altitudAC12(uint32_t ac);
/// El código Gillham (modo C, de 100 en 100 pies) del AC de 13 bits.
int gillham(uint32_t ac13);
/// El código de identidad (squawk) del campo ID de 13 bits: los cuatro dígitos octales como número (7421), o −1.
int squawk(uint32_t id13);
/// NL(lat): cuántas zonas de longitud hay a esa latitud (de 59 en el ecuador a 1 en los polos).
int NL(double lat);
/// Decodificación global: un par y un impar; se da la posición del más reciente (`impar`).
bool cprGlobal(int latP, int lonP, int latI, int lonI, bool impar, double& lat, double& lon);
/// Lo mismo en tierra: con zonas de 90°, necesita una referencia para elegir el cuadrante.
bool cprGlobalTierra(int latP, int lonP, int latI, int lonI, bool impar, double refLat, double refLon, double& lat, double& lon);
/// Decodificación local: un mensaje y una referencia a menos de media zona.
bool cprLocal(bool tierra, bool impar, int latC, int lonC, double refLat, double refLon, double& lat, double& lon);
double distanciaKm(double lat1, double lon1, double lat2, double lon2);
/// Mach que corresponde a una velocidad calibrada (kt) a una altitud de presión (ft), en la atmósfera tipo.
double machDesdeCAS(double cas, double altFt);
}  // namespace modos

class Trafico {
public:
    Trafico();
    /// Comprueba la paridad (corrige un bit en ADS-B, busca la dirección en las respuestas a radar), decodifica y
    /// pone al día la tabla. Devuelve si se acepta; en `m` deja la paridad, el tipo y la descripción.
    bool procesar(MensajeModoS& m);
    /// Olvida los aviones que llevan `segundos` callados.
    void caducar(double t, double segundos = 60);
    /// Referencia del receptor para la CPR (NaN: sin ella). Se guarda sólo en memoria.
    void fijarReceptor(double lat, double lon) { refLat_ = lat; refLon_ = lon; }
    bool hayReceptor() const { return std::isfinite(refLat_) && std::isfinite(refLon_); }
    /// Lista de aviones para la web.
    void json(EscritorJSON& j, double t) const;

    std::map<uint32_t, Avion> aviones;
    // Contadores (desde el arranque)
    long limpios = 0, corregidos = 0, porDireccion = 0, porInterrogador = 0, malos = 0, desconocidos = 0;
    long commB = 0, commBAmbiguos = 0, posicionesGlobales = 0, posicionesLocales = 0, posicionesRechazadas = 0;
    std::function<void(const std::string&)> aviso;   // a la bitácora
    bool aceptarTodo = false;   // pruebas (--modos): acepta respuestas a radar de aviones desconocidos

private:
    bool validar(MensajeModoS& m);
    void decodificar(MensajeModoS& m, Avion& a);
    void decodificarME(MensajeModoS& m, Avion& a, int me);
    void decodificarCommB(MensajeModoS& m, Avion& a);
    void posicion(MensajeModoS& m, Avion& a, bool tierra, bool impar, int latC, int lonC);

    CRC crc_{0xFFF409, 24};
    double refLat_ = NAN, refLon_ = NAN;
};

}  // namespace sintonia
