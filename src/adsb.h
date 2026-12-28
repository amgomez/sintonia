// Modo ADS-B: el receptor de Mode S en 1090 MHz, del IQ del HackRF a los mensajes (la decodificación, en modos.h).
//
//   x (EtapaBanda, el HackRF centrado en 1090 MHz) ─ paso bajo ±2 MHz y ↓d (a 6–10 Msps; nada por debajo de 8) ─ y
//   y ─ |y|² ─ energía acumulada (pulsos.h) ─┬─ compuerta: los centros de los cuatro pulsos del preámbulo sobre el ruido
//                                             └─ preámbulo ─ alineación fina ─ 56 o 112 bits PPM ─ paridad ─ Trafico
//
// La señal: modulación por posición de pulsos (PPM) a 1 Mbit/s. Cada bit dura 1 µs y lleva un pulso de 0,5 µs en su
// primera mitad (un 1) o en la segunda (un 0). Delante va un preámbulo de 8 µs con pulsos en 0, 1, 3,5 y 4,5 µs, y nada
// más. Se trabaja con chips de 0,5 µs: a fs muestras por segundo, un chip son spc = fs·0,5 µs muestras, con decimales.
//
// Preámbulo: la energía de cada chip E(c) (integrada entre instantes con decimales). Se acepta si cada pulso dobla a
// los chips vecinos, la media de los pulsos triplica la de los chips que deben estar callados y supera al ruido en el
// umbral (6 dB). La alineación fina prueba desplazamientos de 1/8 de chip y se queda con el que más energía mete en los
// pulsos y menos en sus vecinos. Bits: el bit i compara E(16+2i) con E(17+2i); cuanto más parecidas, más dudoso.
//
// Ruido: la energía media por muestra, con cada muestra recortada a 10 veces el valor actual para que los mensajes (que
// ocupan poco tiempo) no lo suban. El nivel de un mensaje es la energía media de sus pulsos por muestra, en dBFS.
#pragma once
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "filtros.h"
#include "modos.h"
#include "pulsos.h"
#include "submuestreo.h"
#include "util.h"

namespace sintonia {

class CadenaADSB {
public:
    explicit CadenaADSB(double fsEntrada);
    void procesar(const float* re, const float* im, int n);
    double tiempo() const { return t_; }   // s de señal
    /// Romper a propósito (pestaña «Cadena»): el paso bajo de ±2 MHz (si lo hay) y diezmar de más la señal de trabajo.
    void romper(bool sinAntialias, int acortar, int demas);
    bool hayFiltro() const { return filtro_ != nullptr; }
    const std::vector<float>& coeficientes() const { static const std::vector<float> nada; return filtro_ ? filtro_->coeficientes() : nada; }
    int demas() const { return demas_ ? demas_->k : 1; }
    double paso() const { return dis_.paso; }

    const double fsEntrada;
    int d = 1;            // diezmado
    double fs, spc;       // tasa de trabajo y muestras por chip
    double umbralDB = 6;  // relación señal a ruido mínima del preámbulo
    double vecino = 2;    // cada pulso del preámbulo, por encima de sus chips vecinos por este factor
    double callados = 3;  // la media de los pulsos, por encima de la de los chips callados por este factor
    Trafico trafico;

    // Medidas
    float sueloDB = -100;              // energía media del ruido por muestra (dBFS)
    long candidatos = 0, preambulos = 0;
    struct Cuenta { int candidatos = 0, preambulos = 0, df17 = 0, df11 = 0, vigilancia = 0, commB = 0, malos = 0; };
    Cuenta ultimoSegundo;
    Historia hPreambulos{60}, hDF17{60}, hDF11{60}, hVigilancia{60}, hCommB{60}, hMalos{60};
    std::vector<float> histNivel = std::vector<float>(30, 0.f);   // niveles de los aceptados, de −60 a 0 dBFS

    /// El último mensaje aceptado, con su señal, para enseñar los pulsos (se renueva cada segundo o con un ADS-B).
    struct Captura {
        std::vector<float> mag;        // |y|² desde dos chips antes del preámbulo
        double inicio = 0;             // dónde empieza el preámbulo dentro de `mag` (muestras, con decimales)
        MensajeModoS m;
        std::vector<float> confianza;  // de cada bit: |E1 − E0| / (E1 + E0)
        long numero = 0;
        double t = -1e9;
    } captura;

    /// Mensajes aceptados recientes (con su número de orden) para la web.
    std::deque<std::pair<long, MensajeModoS>> recientes;
    long numMensaje = 0;

private:
    void buscar();
    bool preambulo(double t, double& nivel, double& snr) const;
    double alineacion(double t) const;
    double chip(double t, int c) const { return acc_.energia(t + c * spc, t + (c + 1) * spc); }
    void contar(const MensajeModoS& m, bool aceptado);

    std::unique_ptr<DecimadorComplejo> filtro_;
    DisenoPasoBajo dis_;
    bool sinAA_ = false;
    int acortar_ = 1;
    std::unique_ptr<Submuestreo> demas_;
    BufC y_{1 << 17};
    BufF e_{1 << 17};
    EnergiaAcumulada acc_;
    long base_ = 0;      // índice absoluto (a fs) de la primera muestra que guarda acc_
    long pos_ = 0;       // el siguiente candidato, en acc_
    double ruido_ = -1;  // energía media del ruido por muestra
    double t_ = 0, proxSegundo_ = 1;
    Cuenta cuenta_;
};

/// `sintonia --adsb f.cs8 [--fs FS] [--segundos N] [--receptor LAT,LON] [--mensajes]`: decodifica una grabación sin
/// interfaz, tan deprisa como pueda, y da los aviones y las cuentas.
int analizarADSB(const std::vector<std::string>& a);
/// `sintonia --modos HEX …`: decodifica mensajes sueltos dados en hexadecimal.
int decodificarModos(const std::vector<std::string>& a);

}  // namespace sintonia
