#include "radio.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace sintonia {

namespace {
void comprobar(int r, const char* que) {
    if (r != HACKRF_SUCCESS)
        throw ErrorRadio(std::string(que) + ": " + hackrf_error_name(static_cast<hackrf_error>(r)) + " (" +
                         std::to_string(r) + ")");
}
std::once_flag iniciado;
}  // namespace

void DispositivoHackRF::abrir() {
    int r0 = HACKRF_SUCCESS;
    std::call_once(iniciado, [&] { r0 = hackrf_init(); });
    comprobar(r0, "hackrf_init");
    hackrf_device* d = nullptr;
    int r = hackrf_open(&d);
    if (r != HACKRF_SUCCESS || !d) comprobar(r == HACKRF_SUCCESS ? HACKRF_ERROR_NOT_FOUND : r, "No se encuentra el HackRF");
    dev_ = d;
    char buf[255] = {};
    if (hackrf_version_string_read(d, buf, 254) == HACKRF_SUCCESS) version = buf;
    read_partid_serialno_t s;
    if (hackrf_board_partid_serialno_read(d, &s) == HACKRF_SUCCESS) {
        char b[32];
        std::snprintf(b, sizeof b, "%08x%08x", s.serial_no[2], s.serial_no[3]);
        serie = b;
    }
}

void DispositivoHackRF::configurar(double fs, uint64_t fc, uint32_t lna, uint32_t vga, bool amp) {
    if (!dev_) return;
    comprobar(hackrf_set_sample_rate(dev_, fs), "Frecuencia de muestreo");
    uint32_t bw = hackrf_compute_baseband_filter_bw(static_cast<uint32_t>(0.75 * fs));
    comprobar(hackrf_set_baseband_filter_bandwidth(dev_, bw), "Filtro de banda base");
    sintonizar(fc);
    ganancias(lna, vga, amp);
}

void DispositivoHackRF::sintonizar(uint64_t fc) {
    if (dev_) comprobar(hackrf_set_freq(dev_, fc), "Sintonía");
}

void DispositivoHackRF::ganancias(uint32_t lna, uint32_t vga, bool amp) {
    if (!dev_) return;
    comprobar(hackrf_set_lna_gain(dev_, lna), "Ganancia LNA");
    comprobar(hackrf_set_vga_gain(dev_, vga), "Ganancia VGA");
    comprobar(hackrf_set_amp_enable(dev_, amp ? 1 : 0), "Amplificador");
}

int DispositivoHackRF::alRecibir(hackrf_transfer* t) {
    auto* d = static_cast<Destinos*>(t->rx_ctx);
    if (d) d->entregar(reinterpret_cast<const int8_t*>(t->buffer), static_cast<size_t>(t->valid_length));
    return 0;
}

void DispositivoHackRF::prepararBarrido(uint16_t desde, uint16_t hasta, uint32_t bytes, uint32_t paso, uint32_t desplazamiento) {
    if (!dev_) return;
    const uint16_t rangos[2] = {desde, hasta};
    comprobar(hackrf_init_sweep(dev_, rangos, 1, bytes, paso, desplazamiento, INTERLEAVED), "Barrido");
    barrido_ = true;
}

void DispositivoHackRF::arrancar(Destinos* destinos) {
    if (!dev_) return;
    destinos_ = destinos;
    if (barrido_)
        comprobar(hackrf_start_rx_sweep(dev_, &DispositivoHackRF::alRecibir, destinos), "Arranque del barrido");
    else
        comprobar(hackrf_start_rx(dev_, &DispositivoHackRF::alRecibir, destinos), "Arranque de la recepción");
    recibiendo_ = true;
}

void DispositivoHackRF::parar() {
    if (!dev_ || !recibiendo_) return;
    hackrf_stop_rx(dev_);
    recibiendo_ = false;
}

void DispositivoHackRF::cerrar() {
    parar();
    if (dev_) hackrf_close(dev_);
    dev_ = nullptr;
}

bool DispositivoHackRF::desbordamientos(long& numero, long& maximo) {
    if (!dev_) return false;
    hackrf_m0_state e{};
    if (hackrf_get_m0_state(dev_, &e) != HACKRF_SUCCESS) return false;
    numero = static_cast<long>(e.num_shortfalls);
    maximo = static_cast<long>(e.longest_shortfall);
    return true;
}

// ---------------------------------------------------------------------------------------------

FuenteFichero::FuenteFichero(std::string r, double fs_, double fc_) : ruta(std::move(r)), fs(fs_), fc(fc_) {
    FILE* f = std::fopen(ruta.c_str(), "rb");
    if (!f) throw ErrorRadio("No se puede leer " + ruta);
    std::fseek(f, 0, SEEK_END);
    long tam = std::ftell(f);
    std::fclose(f);
    if (tam <= 0) throw ErrorRadio("Grabación vacía: " + ruta);
    duracion = tam / 2.0 / fs;
}

void FuenteFichero::arrancar(Destinos* destinos) {
    seguir_ = true;
    hilo_ = std::thread([this, destinos] {
        FILE* f = std::fopen(ruta.c_str(), "rb");
        if (!f) return;
        const size_t trozo = 1 << 18;
        std::vector<int8_t> datos(trozo);
        auto inicio = std::chrono::steady_clock::now();
        double enviados = 0;
        while (seguir_) {
            size_t n = std::fread(datos.data(), 1, trozo, f);
            if (n == 0) {
                std::rewind(f);
                n = std::fread(datos.data(), 1, trozo, f);
                if (n == 0) break;
            }
            destinos->entregar(datos.data(), n);
            enviados += n / 2.0 / fs;
            posicion_ = std::ftell(f) / 2.0 / fs;
            double transcurrido = std::chrono::duration<double>(std::chrono::steady_clock::now() - inicio).count();
            double falta = enviados - transcurrido;
            if (falta > 0) std::this_thread::sleep_for(std::chrono::duration<double>(falta));
            else if (falta < -1) { inicio = std::chrono::steady_clock::now(); enviados = 0; }
        }
        std::fclose(f);
    });
}

void FuenteFichero::parar() {
    seguir_ = false;
    if (hilo_.joinable()) hilo_.join();
}

}  // namespace sintonia
