// Servidor web de Sintonía: HTTP para la página y WebSocket para las instantáneas, el audio y las órdenes.
// Un solo hilo con epoll; los hilos de DSP publican en una cola y lo despiertan con un eventfd.
// Sin clientes durante unos segundos, se para la fuente (el HackRF deja de recibir y los hilos de DSP terminan).
#pragma once
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "receptor.h"

namespace sintonia {

class ServidorWeb : public Publicador {
public:
    ServidorWeb(int puerto, double esperaSinClientes = 15);
    ~ServidorWeb() override;
    void fijarReceptor(Receptor* r) { receptor_ = r; }
    /// Bucle principal; vuelve al recibir SIGINT, SIGTERM o SIGHUP.
    void ejecutar();

    // Publicador
    void publicar(Mensaje m) override;
    int clientes() const override { return clientes_.load(); }
    bool quiereAudio() const override { return conAudio_.load() > 0; }
    bool quiereModulo(const std::string& id) const override {
        std::lock_guard<std::mutex> g(cerrojoSuscritos_);
        return suscritos_.count(id) > 0;
    }
    void enHiloWeb(std::function<void()> f) override;

private:
    struct Trozo {
        std::string cabecera;
        std::shared_ptr<const std::string> datos;
        size_t enviado = 0;
        size_t total() const { return cabecera.size() + (datos ? datos->size() : 0); }
    };
    struct Conexion {
        int fd;
        std::string ip;           // de dónde llega, para la pantalla
        std::string entrada;
        std::deque<Trozo> salida;
        size_t pendiente = 0;
        bool ws = false, audio = false, cerrarAlVaciar = false, quiereEscribir = false;
        std::string mensaje;      // fragmentos de un mensaje de texto
        std::set<std::string> modulos;   // los que tiene a la vista
        long descartados = 0;
    };

    void aceptar();
    void leer(Conexion& c);
    void escribir(Conexion& c);
    void cerrar(int fd);
    void atenderHTTP(Conexion& c);
    void atenderWS(Conexion& c);
    void alMensaje(Conexion& c, const std::string& texto);
    void enviar(Conexion& c, Trozo t);
    void enviarTexto(Conexion& c, const std::string& s);
    void repartir();
    void actualizarCuentas();
    void armarEspera(bool armar);

    int puerto_;
    double espera_;
    int epoll_ = -1, escucha_ = -1, evento_ = -1, reloj_ = -1, senales_ = -1;
    std::map<int, std::unique_ptr<Conexion>> conexiones_;
    Receptor* receptor_ = nullptr;
    std::mutex cerrojoCola_;
    std::deque<Mensaje> cola_;
    std::deque<std::function<void()>> tareas_;   // de los hilos de DSP, para este hilo (bajo cerrojoCola_)
    std::atomic<int> clientes_{0}, conAudio_{0};
    mutable std::mutex cerrojoSuscritos_;
    std::set<std::string> suscritos_;   // unión de los módulos de todos los navegadores
    bool habiaClientes_ = false;
};

}  // namespace sintonia
