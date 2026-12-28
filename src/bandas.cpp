#include "bandas.h"

namespace sintonia {

const std::vector<Banda>& bandas() {
    // Asignaciones de España (región 1 de la UIT). Los canales de entrada: en aviación, una VOR que se recibe aquí con el
    // dipolo (113,4 MHz, medida el 13/12/2026), que emite siempre; en 2 m, el canal nacional de llamada FM (145,500 MHz);
    // en PMR446, el canal 1 (446,00625 MHz); en FM, el de siempre.
    static const std::vector<Banda> b = {
        {"Onda media", 531e3, 1602e3, "am", 999e3},
        {"FM comercial", 87.5e6, 108e6, "fm", 92e6},
        {"Aviación", 108e6, 137e6, "am", 113.4e6},   // VOR e ILS hasta 118 MHz; comunicaciones de 118 a 137
        {"Satélites meteorológicos", 137e6, 138e6, "", 0},
        {"Radioaficionados 2 m", 144e6, 146e6, "nfm", 145.5e6,
         "2m", "2 m", "144–146 MHz",
         "Llamada FM (145,500), repetidores R0–R7 y APRS · activa varios canales para escucharlos a la vez"},
        {"Marina VHF", 156e6, 162.025e6, "nfm", 156.8e6,
         "marina", "Marina VHF", "156–162 MHz",
         "Canales marítimos UIT (canal 16 socorro y llamada) · lejos de la costa suele estar callada"},
        {"Banda III (DAB)", 174e6, 240e6, "", 0},
        {"Aviación militar UHF", 225e6, 400e6, "am", 243e6},   // 243 MHz: la frecuencia de emergencia militar
        {"TETRA (emergencias)", 380e6, 400e6, "", 0},
        {"Radiosondas", 400e6, 406e6, "", 0},
        {"Radioaficionados 70 cm", 430e6, 440e6, "nfm", 433.5e6,
         "70cm", "70 cm", "430–440 MHz",
         "Llamada FM (433,500) y salidas de repetidores (438,6–439,4 MHz) · activa varios canales a la vez"},
        {"ISM 433", 433.05e6, 434.79e6, "", 0},
        {"PMR446", 446e6, 446.2e6, "nfm", 446.00625e6,
         "pmr446", "Walkies PMR446", "446 MHz",
         "16 canales fijos de 12,5 kHz (200 kHz en total) · caben todos a la vez y se pueden mezclar en paralelo"},
        {"TDT", 470e6, 694e6, "", 0},
        {"LTE y 5G 700 (subida)", 703e6, 733e6, "", 0},
        {"LTE y 5G 700 (bajada)", 758e6, 788e6, "", 0},
        {"LTE 800 (bajada)", 791e6, 821e6, "", 0},
        {"LTE 800 (subida)", 832e6, 862e6, "", 0},
        {"ISM 868", 863e6, 870e6, "", 0},
        {"GSM y LTE 900 (subida)", 880e6, 915e6, "", 0},
        {"GSM y LTE 900 (bajada)", 925e6, 960e6, "", 0},
        {"Radar secundario (1030)", 1029e6, 1031e6, "", 0},
        {"ADS-B y Mode S", 1089e6, 1091e6, "adsb", 1090e6},
        {"LTE 1800 (subida)", 1710e6, 1785e6, "", 0},
        {"GPS y Galileo L1", 1574.4e6, 1576.4e6, "", 0},
        {"LTE 1800 (bajada)", 1805e6, 1880e6, "", 0},
        {"DECT", 1880e6, 1900e6, "", 0},
        {"UMTS y LTE 2100 (subida)", 1920e6, 1980e6, "", 0},
        {"UMTS y LTE 2100 (bajada)", 2110e6, 2170e6, "", 0},
        {"WiFi 2,4 GHz y Bluetooth", 2400e6, 2483.5e6, "", 0},
        {"LTE 2600 (bajada)", 2620e6, 2690e6, "", 0},
        {"5G 3,5 GHz", 3400e6, 3800e6, "", 0},
        {"WiFi 5 GHz (36–64)", 5150e6, 5350e6, "", 0},
        {"WiFi 5 GHz (100–144)", 5470e6, 5725e6, "", 0},
        {"ISM 5,8 GHz", 5725e6, 5875e6, "", 0},
        {"WiFi 6 GHz", 5945e6, 6425e6, "", 0},
    };
    return b;
}

const Banda* bandaDelModo(double f, const std::string& modo) {
    for (const auto& b : bandas())
        if (modo == b.modo && f >= b.desde && f <= b.hasta) return &b;
    return nullptr;
}

const Banda* bandaPorId(const std::string& id, const std::string& modo) {
    if (id.empty()) return nullptr;
    for (const auto& b : bandas())
        if (modo == b.modo && id == b.id) return &b;
    return nullptr;
}

std::vector<const Banda*> bandasDelModo(const std::string& modo) {
    std::vector<const Banda*> out;
    if (modo == "nfm") {
        // Orden de uso en tierra: primero 2 m y walkies PMR446, después 70 cm y marina.
        for (const char* id : {"2m", "pmr446", "70cm", "marina"})
            if (const Banda* b = bandaPorId(id, modo)) out.push_back(b);
        return out;
    }
    for (const auto& b : bandas())
        if (modo == b.modo && b.id && b.id[0]) out.push_back(&b);
    return out;
}

const std::vector<CanalBanda>& canalesDeBanda(const std::string& id) {
    static const std::vector<CanalBanda> vacio;
    static const std::vector<CanalBanda> pmr = {
        {446.00625e6, "PMR 1", "clásico"},  {446.01875e6, "PMR 2", "clásico"},
        {446.03125e6, "PMR 3", "clásico"},  {446.04375e6, "PMR 4", "clásico"},
        {446.05625e6, "PMR 5", "clásico"},  {446.06875e6, "PMR 6", "clásico"},
        {446.08125e6, "PMR 7", "clásico"},  {446.09375e6, "PMR 8", "clásico"},
        {446.10625e6, "PMR 9", "ampliado"}, {446.11875e6, "PMR 10", "ampliado"},
        {446.13125e6, "PMR 11", "ampliado"},{446.14375e6, "PMR 12", "ampliado"},
        {446.15625e6, "PMR 13", "ampliado"},{446.16875e6, "PMR 14", "ampliado"},
        {446.18125e6, "PMR 15", "ampliado"},{446.19375e6, "PMR 16", "ampliado"},
    };
    static const std::vector<CanalBanda> dosM = {
        {145.500e6, "Llamada FM", "símplex nacional"},
        {145.525e6, "Símplex 1", "voz directa"},
        {145.550e6, "Símplex 2", "voz directa"},
        {144.800e6, "APRS", "datos 1200 bps"},
        {145.600e6, "Rep. R0", "salida (−600 kHz)"},
        {145.625e6, "Rep. R1", "salida (−600 kHz)"},
        {145.650e6, "Rep. R2", "salida (−600 kHz)"},
        {145.675e6, "Rep. R3", "salida (−600 kHz)"},
        {145.700e6, "Rep. R4", "salida (−600 kHz)"},
        {145.725e6, "Rep. R5", "salida (−600 kHz)"},
        {145.750e6, "Rep. R6", "salida (−600 kHz)"},
        {145.775e6, "Rep. R7", "salida (−600 kHz)"},
    };
    static const std::vector<CanalBanda> setentaCm = {
        {433.500e6, "Llamada FM", "símplex nacional"},
        {433.450e6, "Símplex 1", "voz directa"},
        {433.550e6, "Símplex 2", "voz directa"},
        {438.650e6, "Rep. RU692", "salida (−7,6 MHz)"},
        {438.700e6, "Rep. RU696", "salida (−7,6 MHz)"},
        {438.750e6, "Rep. RU700", "salida (−7,6 MHz)"},
        {438.800e6, "Rep. RU704", "salida (−7,6 MHz)"},
        {438.850e6, "Rep. RU708", "salida (−7,6 MHz)"},
        {438.900e6, "Rep. RU712", "salida (−7,6 MHz)"},
        {438.950e6, "Rep. RU716", "salida (−7,6 MHz)"},
        {439.000e6, "Rep. RU720", "salida (−7,6 MHz)"},
        {439.050e6, "Rep. RU724", "salida (−7,6 MHz)"},
        {439.100e6, "Rep. RU728", "salida (−7,6 MHz)"},
        {439.150e6, "Rep. RU732", "salida (−7,6 MHz)"},
        {439.200e6, "Rep. RU736", "salida (−7,6 MHz)"},
        {439.250e6, "Rep. RU740", "salida (−7,6 MHz)"},
        {439.300e6, "Rep. RU744", "salida (−7,6 MHz)"},
        {439.350e6, "Rep. RU748", "salida (−7,6 MHz)"},
        {439.400e6, "Rep. RU752", "salida (−7,6 MHz)"},
    };
    static const std::vector<CanalBanda> marina = {
        {156.800e6, "Canal 16", "llamada y socorro"},
        {156.300e6, "Canal 06", "seguridad barco–barco"},
        {156.400e6, "Canal 08", "barco–barco"},
        {156.450e6, "Canal 09", "puertos y recreo"},
        {156.600e6, "Canal 12", "tráfico portuario"},
        {156.650e6, "Canal 13", "seguridad navegación"},
        {156.700e6, "Canal 14", "tráfico portuario"},
        {156.525e6, "Canal 70", "DSC (datos)"},
        {156.625e6, "Canal 72", "recreo barco–barco"},
        {161.975e6, "AIS 1", "posición barcos"},
        {162.025e6, "AIS 2", "posición barcos"},
    };
    if (id == "pmr446") return pmr;
    if (id == "2m") return dosM;
    if (id == "70cm") return setentaCm;
    if (id == "marina") return marina;
    return vacio;
}

const Banda& bandaDeSerie(const std::string& modo) {
    const char* nombre = modo == "am" ? "Aviación" : modo == "nfm" ? "Radioaficionados 2 m"
                       : modo == "adsb" ? "ADS-B y Mode S" : "FM comercial";
    for (const auto& b : bandas())
        if (std::string(b.nombre) == nombre) return b;
    return bandas().front();
}

const Banda* bandaEn(double f) {
    const Banda* mejor = nullptr;
    for (const auto& b : bandas())
        if (f >= b.desde && f <= b.hasta && (!mejor || b.hasta - b.desde < mejor->hasta - mejor->desde)) mejor = &b;
    return mejor;
}

}  // namespace sintonia
