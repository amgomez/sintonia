// El HackRF One a través de libhackrf, y una grabación reproducida a su ritmo (HackRF.swift).
#pragma once
#include <hackrf.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "anillo.h"

namespace sintonia {

using AnilloBytes = Anillo<int8_t>;

struct ErrorRadio : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// Destino de las muestras crudas (int8 IQ entrelazadas): dos anillos, cada uno con su aviso.
struct Destinos {
    AnilloBytes* anillos[2];
    Aviso* avisos[2];
    void entregar(const int8_t* p, size_t n) {
        for (int k = 0; k < 2; k++) {
            anillos[k]->escribir(p, n);
            avisos[k]->avisar();
        }
    }
};

class DispositivoHackRF {
public:
    ~DispositivoHackRF() { cerrar(); }
    void abrir();
    void configurar(double fs, uint64_t fc, uint32_t lna, uint32_t vga, bool amp);
    void sintonizar(uint64_t fc);
    void ganancias(uint32_t lna, uint32_t vga, bool amp);
    /// Modo barrido del firmware (hackrf_init_sweep): de desde a hasta MHz en pasos de `paso` Hz, `bytes` por sintonía,
    /// con el oscilador `desplazamiento` Hz por encima de cada frecuencia y en modo intercalado. Tras esto, arrancar()
    /// recibe con hackrf_start_rx_sweep: cada bloque lleva delante su frecuencia.
    void prepararBarrido(uint16_t desdeMHz, uint16_t hastaMHz, uint32_t bytes, uint32_t paso, uint32_t desplazamiento);
    void arrancar(Destinos* destinos);
    void parar();
    void cerrar();
    /// Desbordamientos del firmware (el USB no dio abasto): número y el más largo, en bytes.
    bool desbordamientos(long& numero, long& maximo);

    std::string serie, version;

private:
    static int alRecibir(hackrf_transfer* t);
    hackrf_device* dev_ = nullptr;
    Destinos* destinos_ = nullptr;
    bool recibiendo_ = false, barrido_ = false;
};

/// Reproduce un fichero de IQ (int8 entrelazado, el formato de hackrf_transfer) a su ritmo real, en bucle.
class FuenteFichero {
public:
    FuenteFichero(std::string ruta, double fs, double fc);
    ~FuenteFichero() { parar(); }
    /// Modo barrido del firmware (hackrf_init_sweep): de desde a hasta MHz en pasos de `paso` Hz, `bytes` por sintonía,
    /// con el oscilador `desplazamiento` Hz por encima de cada frecuencia y en modo intercalado. Tras esto, arrancar()
    /// recibe con hackrf_start_rx_sweep: cada bloque lleva delante su frecuencia.
    void prepararBarrido(uint16_t desdeMHz, uint16_t hastaMHz, uint32_t bytes, uint32_t paso, uint32_t desplazamiento);
    void arrancar(Destinos* destinos);
    void parar();
    double posicion() const { return posicion_.load(); }

    const std::string ruta;
    const double fs, fc;
    double duracion = 0;

private:
    std::thread hilo_;
    std::atomic<bool> seguir_{false};
    std::atomic<double> posicion_{0};
};

}  // namespace sintonia
