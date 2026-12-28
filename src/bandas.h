// Bandas conocidas, para cuatro cosas: que cada modo entre en una de las suyas (si la frecuencia que recordaba no cae
// en ninguna, va a la de serie: 14/12/2026), centrar el waterfall en la banda de la emisora,
// rotularlas en el espectro y ofrecer sus canales de referencia en NFM (decidido el 27/12/2026). Las de modo "" sólo se
// rotulan.
#pragma once
#include <string>
#include <vector>

namespace sintonia {

struct Banda {
    const char* nombre;
    double desde, hasta;   // Hz
    const char* modo;      // "fm", "am", "nfm", "adsb" o "" (sólo para rotular)
    double canal;          // dónde se sintoniza al entrar en ella por defecto (0 si no es de ningún modo)
    const char* id = "";
    const char* corto = "";
    const char* rango = "";
    const char* resumen = "";
};

struct CanalBanda {
    double f;              // Hz
    const char* nombre;
    const char* detalle;
};

const std::vector<Banda>& bandas();
/// La banda del modo que contiene `f`, o nullptr.
const Banda* bandaDelModo(double f, const std::string& modo);
/// La banda del modo con ese identificador (`2m`, `pmr446`, `70cm`, `marina`), o nullptr.
const Banda* bandaPorId(const std::string& id, const std::string& modo);
/// Las bandas seleccionables del modo (las que llevan `id`), en orden de uso.
std::vector<const Banda*> bandasDelModo(const std::string& modo);
/// Canales fijos o de referencia de la banda `id` (vacío si no tiene).
const std::vector<CanalBanda>& canalesDeBanda(const std::string& id);
/// La banda de serie del modo: FM comercial, Aviación, Radioaficionados 2 m, ADS-B.
const Banda& bandaDeSerie(const std::string& modo);
/// La banda más estrecha (de cualquier modo) que contiene `f`, o nullptr.
const Banda* bandaEn(double f);

}  // namespace sintonia
