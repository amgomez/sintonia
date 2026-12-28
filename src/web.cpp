#include "web.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <sys/uio.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace sintonia {

namespace {

// La página, embebida en el binario (un solo fichero que instalar).
const unsigned char PAGINA[] = {
#embed "../web/index.html"
    , 0};
const unsigned char GUION[] = {
#embed "../web/app.js"
    , 0};
const unsigned char ESTILO[] = {
#embed "../web/estilo.css"
    , 0};
const unsigned char AYUDAS[] = {
#embed "../web/ayudas.js"
    , 0};
const unsigned char MAPA[] = {
#embed "../web/mapa.js"
    , 0};
const unsigned char ADSB[] = {
#embed "../web/adsb.js"
    , 0};
const unsigned char ESCUCHAR[] = {
#embed "../web/escuchar.js"
    , 0};
const unsigned char FORMULAS[] = {
#embed "../web/formulas.js"
    , 0};
const unsigned char CADENA[] = {
#embed "../web/cadena.js"
    , 0};
const unsigned char BARRIDO[] = {
#embed "../web/barrido.js"
    , 0};

/// SHA-1 (FIPS 180-4), sólo para el saludo del WebSocket.
std::string sha1(const std::string& m) {
    uint32_t h0 = 0x67452301, h1 = 0xEFCDAB89, h2 = 0x98BADCFE, h3 = 0x10325476, h4 = 0xC3D2E1F0;
    std::string d = m;
    uint64_t bits = static_cast<uint64_t>(m.size()) * 8;
    d.push_back(static_cast<char>(0x80));
    while (d.size() % 64 != 56) d.push_back(0);
    for (int i = 7; i >= 0; i--) d.push_back(static_cast<char>((bits >> (8 * i)) & 0xFF));
    auto rot = [](uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
    for (size_t b = 0; b < d.size(); b += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = (static_cast<uint32_t>(static_cast<uint8_t>(d[b + 4 * i])) << 24) |
                   (static_cast<uint32_t>(static_cast<uint8_t>(d[b + 4 * i + 1])) << 16) |
                   (static_cast<uint32_t>(static_cast<uint8_t>(d[b + 4 * i + 2])) << 8) |
                   static_cast<uint32_t>(static_cast<uint8_t>(d[b + 4 * i + 3]));
        for (int i = 16; i < 80; i++) w[i] = rot(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h0, bb = h1, c = h2, dd = h3, e = h4;
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (bb & c) | (~bb & dd); k = 0x5A827999; }
            else if (i < 40) { f = bb ^ c ^ dd; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (bb & c) | (bb & dd) | (c & dd); k = 0x8F1BBCDC; }
            else { f = bb ^ c ^ dd; k = 0xCA62C1D6; }
            uint32_t t = rot(a, 5) + f + e + k + w[i];
            e = dd; dd = c; c = rot(bb, 30); bb = a; a = t;
        }
        h0 += a; h1 += bb; h2 += c; h3 += dd; h4 += e;
    }
    std::string r;
    for (uint32_t h : {h0, h1, h2, h3, h4})
        for (int i = 3; i >= 0; i--) r.push_back(static_cast<char>((h >> (8 * i)) & 0xFF));
    return r;
}

std::string base64(const std::string& s) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string r;
    size_t i = 0;
    for (; i + 2 < s.size(); i += 3) {
        uint32_t v = (static_cast<uint8_t>(s[i]) << 16) | (static_cast<uint8_t>(s[i + 1]) << 8) | static_cast<uint8_t>(s[i + 2]);
        r += t[v >> 18]; r += t[(v >> 12) & 63]; r += t[(v >> 6) & 63]; r += t[v & 63];
    }
    if (i + 1 == s.size()) {
        uint32_t v = static_cast<uint8_t>(s[i]) << 16;
        r += t[v >> 18]; r += t[(v >> 12) & 63]; r += "==";
    } else if (i + 2 == s.size()) {
        uint32_t v = (static_cast<uint8_t>(s[i]) << 16) | (static_cast<uint8_t>(s[i + 1]) << 8);
        r += t[v >> 18]; r += t[(v >> 12) & 63]; r += t[(v >> 6) & 63]; r += '=';
    }
    return r;
}

std::string minusculas(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string recortar(const std::string& s) {
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

/// Cabecera de una trama de servidor (sin máscara).
std::string cabeceraTrama(uint8_t opcode, size_t n) {
    std::string h;
    h.push_back(static_cast<char>(0x80 | opcode));
    if (n < 126) {
        h.push_back(static_cast<char>(n));
    } else if (n < 65536) {
        h.push_back(126);
        h.push_back(static_cast<char>(n >> 8));
        h.push_back(static_cast<char>(n & 0xFF));
    } else {
        h.push_back(127);
        for (int i = 7; i >= 0; i--) h.push_back(static_cast<char>((static_cast<uint64_t>(n) >> (8 * i)) & 0xFF));
    }
    return h;
}

constexpr size_t LIMITE_DESCARTABLE = 4u << 20;    // con más pendiente, se saltan espectros e instantáneas
constexpr size_t LIMITE_CONEXION = 32u << 20;      // con más, el cliente no lee: se cierra
constexpr int MAX_CONEXIONES = 32;
}  // namespace

ServidorWeb::ServidorWeb(int puerto, double espera) : puerto_(puerto), espera_(espera) {
    signal(SIGPIPE, SIG_IGN);
    epoll_ = epoll_create1(EPOLL_CLOEXEC);
    escucha_ = socket(AF_INET6, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    int no = 0, si = 1;
    setsockopt(escucha_, IPPROTO_IPV6, IPV6_V6ONLY, &no, sizeof no);
    setsockopt(escucha_, SOL_SOCKET, SO_REUSEADDR, &si, sizeof si);
    sockaddr_in6 dir{};
    dir.sin6_family = AF_INET6;
    dir.sin6_addr = in6addr_any;
    dir.sin6_port = htons(static_cast<uint16_t>(puerto));
    if (bind(escucha_, reinterpret_cast<sockaddr*>(&dir), sizeof dir) != 0 || listen(escucha_, 16) != 0)
        throw std::runtime_error("No se puede escuchar en el puerto " + std::to_string(puerto) + ": " + std::strerror(errno));
    evento_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    reloj_ = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGINT);
    sigaddset(&s, SIGTERM);
    sigaddset(&s, SIGHUP);   // se cierra la sesión SSH desde la que se lanzó: también se para limpio
    pthread_sigmask(SIG_BLOCK, &s, nullptr);
    senales_ = signalfd(-1, &s, SFD_NONBLOCK | SFD_CLOEXEC);
    for (int fd : {escucha_, evento_, reloj_, senales_}) {
        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = fd;
        epoll_ctl(epoll_, EPOLL_CTL_ADD, fd, &ev);
    }
}

ServidorWeb::~ServidorWeb() {
    for (auto& [fd, c] : conexiones_) ::close(fd);
    for (int fd : {escucha_, evento_, reloj_, senales_, epoll_}) if (fd >= 0) ::close(fd);
}

void ServidorWeb::enHiloWeb(std::function<void()> f) {
    {
        std::lock_guard<std::mutex> g(cerrojoCola_);
        tareas_.push_back(std::move(f));
    }
    uint64_t uno = 1;
    [[maybe_unused]] ssize_t r = ::write(evento_, &uno, sizeof uno);
}

void ServidorWeb::publicar(Mensaje m) {
    bool vacia;
    {
        std::lock_guard<std::mutex> g(cerrojoCola_);
        vacia = cola_.empty();
        // si la web no da abasto (no debería), no se acumula sin límite
        if (cola_.size() > 2000) cola_.pop_front();
        cola_.push_back(std::move(m));
    }
    if (vacia) {
        uint64_t uno = 1;
        [[maybe_unused]] ssize_t r = ::write(evento_, &uno, sizeof uno);
    }
}

void ServidorWeb::ejecutar() {
    bitacora::escribir("web: escucha en el puerto " + std::to_string(puerto_));
    epoll_event evs[64];
    for (;;) {
        int n = epoll_wait(epoll_, evs, 64, -1);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        for (int i = 0; i < n; i++) {
            int fd = evs[i].data.fd;
            if (fd == senales_) {
                signalfd_siginfo si;
                [[maybe_unused]] ssize_t r = ::read(senales_, &si, sizeof si);
                const char* que = si.ssi_signo == SIGINT ? "Ctrl-C" : si.ssi_signo == SIGHUP ? "se cerró la sesión" : "señal de terminar";
                bitacora::avisar(std::string(que) + ": se para todo y se suelta el HackRF");
                return;
            }
            if (fd == escucha_) { aceptar(); continue; }
            if (fd == evento_) {
                uint64_t v;
                [[maybe_unused]] ssize_t r = ::read(evento_, &v, sizeof v);
                std::deque<std::function<void()>> tareas;
                {
                    std::lock_guard<std::mutex> g(cerrojoCola_);
                    tareas.swap(tareas_);
                }
                for (auto& t : tareas) t();
                repartir();
                continue;
            }
            if (fd == reloj_) {
                uint64_t v;
                [[maybe_unused]] ssize_t r = ::read(reloj_, &v, sizeof v);
                if (clientes_ == 0 && receptor_) receptor_->hayClientes(false);
                continue;
            }
            auto it = conexiones_.find(fd);
            if (it == conexiones_.end()) continue;
            Conexion& c = *it->second;
            if (evs[i].events & (EPOLLHUP | EPOLLERR)) { cerrar(fd); continue; }
            if (evs[i].events & EPOLLIN) {
                leer(c);
                if (!conexiones_.count(fd)) continue;
            }
            if (evs[i].events & EPOLLOUT) escribir(c);
        }
    }
}

void ServidorWeb::aceptar() {
    for (;;) {
        sockaddr_storage dir;
        socklen_t largo = sizeof dir;
        int fd = accept4(escucha_, reinterpret_cast<sockaddr*>(&dir), &largo, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) return;
        char texto[INET6_ADDRSTRLEN] = "?";
        if (dir.ss_family == AF_INET6)
            inet_ntop(AF_INET6, &reinterpret_cast<sockaddr_in6*>(&dir)->sin6_addr, texto, sizeof texto);
        else if (dir.ss_family == AF_INET)
            inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(&dir)->sin_addr, texto, sizeof texto);
        std::string ip = texto;
        if (ip.rfind("::ffff:", 0) == 0) ip.erase(0, 7);   // IPv4 dentro de IPv6
        if (static_cast<int>(conexiones_.size()) >= MAX_CONEXIONES) {
            bitacora::avisar("demasiadas conexiones abiertas (" + std::to_string(MAX_CONEXIONES) + "): se rechaza una de " + ip);
            ::close(fd);
            continue;
        }
        int si = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &si, sizeof si);
        auto c = std::make_unique<Conexion>();
        c->fd = fd;
        c->ip = ip;
        epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = fd;
        epoll_ctl(epoll_, EPOLL_CTL_ADD, fd, &ev);
        conexiones_[fd] = std::move(c);
    }
}

void ServidorWeb::cerrar(int fd) {
    auto it = conexiones_.find(fd);
    if (it == conexiones_.end()) return;
    const bool eraNavegador = it->second->ws;
    const std::string ip = it->second->ip;
    epoll_ctl(epoll_, EPOLL_CTL_DEL, fd, nullptr);
    ::close(fd);
    conexiones_.erase(it);
    if (eraNavegador) {
        int quedan = 0;
        for (auto& [f, c] : conexiones_) quedan += c->ws;
        bitacora::avisar("navegador desconectado (" + ip + ") · " +
                         (quedan ? "quedan " + std::to_string(quedan) : std::string("no queda ninguno")));
    }
    actualizarCuentas();
}

void ServidorWeb::leer(Conexion& c) {
    char buf[16384];
    for (;;) {
        ssize_t n = ::read(c.fd, buf, sizeof buf);
        if (n > 0) {
            c.entrada.append(buf, static_cast<size_t>(n));
            if (c.entrada.size() > (1u << 20)) { cerrar(c.fd); return; }
            continue;
        }
        if (n == 0) { cerrar(c.fd); return; }
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        if (errno == EINTR) continue;
        cerrar(c.fd);
        return;
    }
    int fd = c.fd;
    if (!c.ws) atenderHTTP(c);
    if (conexiones_.count(fd) && c.ws) atenderWS(c);
}

void ServidorWeb::atenderHTTP(Conexion& c) {
    // Lo que no empieza como una petición HTTP se corta en seguida. Sobre todo el saludo de TLS (0x16): si el navegador
    // intenta https://, así pasa enseguida a http:// en vez de esperar a una respuesta que nunca llega.
    if (!c.entrada.empty()) {
        unsigned char b0 = static_cast<unsigned char>(c.entrada[0]);
        if (b0 == 0x16) {
            bitacora::avisar("desde " + c.ip + " intentan entrar por HTTPS; la web va sólo por http://: se corta la conexión");
            cerrar(c.fd);
            return;
        }
        if (b0 < 'A' || b0 > 'Z') {
            bitacora::avisar("desde " + c.ip + " llega algo que no es HTTP: se corta la conexión");
            cerrar(c.fd);
            return;
        }
    }
    size_t fin = c.entrada.find("\r\n\r\n");
    if (fin == std::string::npos) {
        if (c.entrada.size() > 16384) cerrar(c.fd);
        return;
    }
    std::string cabeza = c.entrada.substr(0, fin);
    c.entrada.erase(0, fin + 4);
    size_t eol = cabeza.find("\r\n");
    std::string linea = cabeza.substr(0, eol);
    std::map<std::string, std::string> h;
    size_t p = eol == std::string::npos ? cabeza.size() : eol + 2;
    while (p < cabeza.size()) {
        size_t q = cabeza.find("\r\n", p);
        if (q == std::string::npos) q = cabeza.size();
        std::string l = cabeza.substr(p, q - p);
        size_t dp = l.find(':');
        if (dp != std::string::npos) h[minusculas(recortar(l.substr(0, dp)))] = recortar(l.substr(dp + 1));
        p = q + 2;
    }
    size_t s1 = linea.find(' '), s2 = linea.find(' ', s1 + 1);
    std::string metodo = linea.substr(0, s1);
    std::string ruta = s1 == std::string::npos ? "" : linea.substr(s1 + 1, s2 - s1 - 1);
    size_t interrogacion = ruta.find('?');
    if (interrogacion != std::string::npos) ruta.resize(interrogacion);

    auto responder = [&](const char* estado, const char* tipo, const char* cuerpo, size_t n) {
        std::string r = std::string("HTTP/1.1 ") + estado + "\r\nContent-Type: " + tipo +
                        "\r\nContent-Length: " + std::to_string(n) +
                        "\r\nCache-Control: no-cache\r\nX-Content-Type-Options: nosniff\r\n"
                        "Content-Security-Policy: default-src 'self'; connect-src 'self' ws:; style-src 'self' 'unsafe-inline'; "
                        "img-src 'self' https://tile.openstreetmap.org\r\n"
                        "Connection: close\r\n\r\n";
        if (metodo != "HEAD") r.append(cuerpo, n);
        Trozo t;
        t.cabecera = std::move(r);
        c.cerrarAlVaciar = true;
        enviar(c, std::move(t));   // puede cerrar la conexión: después ya no se toca `c`
    };

    if (metodo != "GET" && metodo != "HEAD") { responder("405 Method Not Allowed", "text/plain", "", 0); return; }
    if (ruta == "/ws") {
        std::string clave = h["sec-websocket-key"];
        bool upgrade = minusculas(h["upgrade"]) == "websocket" && !clave.empty();
        // Sólo la propia página: un sitio ajeno abierto en el navegador no puede manejar la radio.
        std::string origen = h["origin"], host = h["host"];
        bool mismoOrigen = origen.empty() || origen == "http://" + host;
        if (!upgrade || !mismoOrigen) { responder("403 Forbidden", "text/plain", "", 0); return; }
        std::string acepta = base64(sha1(clave + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
        Trozo t;
        t.cabecera = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                     "Sec-WebSocket-Accept: " + acepta + "\r\n\r\n";
        const int fd = c.fd;
        const std::string ip = c.ip;
        c.ws = true;
        enviar(c, std::move(t));
        if (!conexiones_.count(fd)) return;
        int n = 0;
        for (auto& [f, x] : conexiones_) n += x->ws;
        bitacora::avisar("navegador conectado desde " + ip + " · " + std::to_string(n) + " en total");
        actualizarCuentas();
        if (receptor_ && conexiones_.count(fd)) enviarTexto(*conexiones_[fd], receptor_->estadoJSON());
        return;
    }
    if (ruta == "/" || ruta == "/index.html") {
        bitacora::avisar("página pedida desde " + c.ip);
        responder("200 OK", "text/html; charset=utf-8", reinterpret_cast<const char*>(PAGINA), sizeof PAGINA - 1);
    }
    // La página pregunta aquí si el servidor está antes de abrir el WebSocket (por qué, en app.js, conectar)
    else if (ruta == "/sonda") responder("200 OK", "text/plain; charset=utf-8", "ok", 2);
    else if (ruta == "/app.js") responder("200 OK", "text/javascript; charset=utf-8", reinterpret_cast<const char*>(GUION), sizeof GUION - 1);
    else if (ruta == "/estilo.css") responder("200 OK", "text/css; charset=utf-8", reinterpret_cast<const char*>(ESTILO), sizeof ESTILO - 1);
    else if (ruta == "/ayudas.js") responder("200 OK", "text/javascript; charset=utf-8", reinterpret_cast<const char*>(AYUDAS), sizeof AYUDAS - 1);
    else if (ruta == "/mapa.js") responder("200 OK", "text/javascript; charset=utf-8", reinterpret_cast<const char*>(MAPA), sizeof MAPA - 1);
    else if (ruta == "/adsb.js") responder("200 OK", "text/javascript; charset=utf-8", reinterpret_cast<const char*>(ADSB), sizeof ADSB - 1);
    else if (ruta == "/formulas.js") responder("200 OK", "text/javascript; charset=utf-8", reinterpret_cast<const char*>(FORMULAS), sizeof FORMULAS - 1);
    else if (ruta == "/cadena.js") responder("200 OK", "text/javascript; charset=utf-8", reinterpret_cast<const char*>(CADENA), sizeof CADENA - 1);
    else if (ruta == "/barrido.js") responder("200 OK", "text/javascript; charset=utf-8", reinterpret_cast<const char*>(BARRIDO), sizeof BARRIDO - 1);
    else if (ruta == "/escuchar.js") responder("200 OK", "text/javascript; charset=utf-8", reinterpret_cast<const char*>(ESCUCHAR), sizeof ESCUCHAR - 1);
    else responder("404 Not Found", "text/plain; charset=utf-8", "No existe", 9);
}

void ServidorWeb::atenderWS(Conexion& c) {
    const int fd = c.fd;
    for (;;) {
        if (!conexiones_.count(fd)) return;   // un envío fallido la ha cerrado
        const std::string& e = c.entrada;
        if (e.size() < 2) return;
        uint8_t b0 = static_cast<uint8_t>(e[0]), b1 = static_cast<uint8_t>(e[1]);
        bool fin = b0 & 0x80;
        uint8_t op = b0 & 0x0F;
        bool mascara = b1 & 0x80;
        uint64_t n = b1 & 0x7F;
        size_t p = 2;
        if (n == 126) {
            if (e.size() < 4) return;
            n = (static_cast<uint8_t>(e[2]) << 8) | static_cast<uint8_t>(e[3]);
            p = 4;
        } else if (n == 127) {
            if (e.size() < 10) return;
            n = 0;
            for (int i = 0; i < 8; i++) n = (n << 8) | static_cast<uint8_t>(e[2 + i]);
            p = 10;
        }
        if (!mascara || n > (64u << 10)) { cerrar(fd); return; }   // el cliente siempre enmascara; órdenes pequeñas
        if (e.size() < p + 4 + n) return;
        uint8_t m[4];
        for (int i = 0; i < 4; i++) m[i] = static_cast<uint8_t>(e[p + i]);
        p += 4;
        std::string datos = e.substr(p, n);
        for (size_t i = 0; i < datos.size(); i++) datos[i] = static_cast<char>(datos[i] ^ m[i & 3]);
        c.entrada.erase(0, p + n);
        if (op == 0x8) {   // cierre
            Trozo t;
            t.cabecera = cabeceraTrama(0x8, 0);
            enviar(c, std::move(t));
            c.cerrarAlVaciar = true;
            return;
        }
        if (op == 0x9) {   // ping → pong
            Trozo t;
            t.cabecera = cabeceraTrama(0xA, datos.size()) + datos;
            enviar(c, std::move(t));
            continue;
        }
        if (op == 0x1 || op == 0x0) {
            c.mensaje += datos;
            if (c.mensaje.size() > (64u << 10)) { cerrar(fd); return; }
            if (fin) {
                std::string texto;
                texto.swap(c.mensaje);
                alMensaje(c, texto);
                if (!conexiones_.count(fd)) return;
            }
        }
    }
}

void ServidorWeb::alMensaje(Conexion& c, const std::string& texto) {
    std::map<std::string, ValorJSON> o;
    if (!leerObjetoJSON(texto, o)) return;
    const std::string& orden = o["c"].txt;
    if (orden == "audio") {
        c.audio = o["v"].tipo == ValorJSON::BOOLEANO && o["v"].b;
        actualizarCuentas();
        return;
    }
    if (orden == "modulos") {
        // los ids, separados por comas (el lector de JSON sólo lee objetos planos)
        c.modulos.clear();
        const std::string& s = o["v"].txt;
        size_t i = 0;
        while (i <= s.size()) {
            size_t j = s.find(',', i);
            if (j == std::string::npos) j = s.size();
            if (j > i && j - i < 64) c.modulos.insert(s.substr(i, j - i));
            i = j + 1;
        }
        actualizarCuentas();
        return;
    }
    if (receptor_) receptor_->orden(o);
}

void ServidorWeb::enviar(Conexion& c, Trozo t) {
    c.pendiente += t.total();
    c.salida.push_back(std::move(t));
    if (!c.quiereEscribir) escribir(c);
}

void ServidorWeb::enviarTexto(Conexion& c, const std::string& s) {
    Trozo t;
    t.cabecera = cabeceraTrama(0x1, s.size()) + s;
    enviar(c, std::move(t));
}

void ServidorWeb::escribir(Conexion& c) {
    const int fd = c.fd;
    while (!c.salida.empty()) {
        Trozo& t = c.salida.front();
        iovec v[2];
        int nv = 0;
        size_t hecho = t.enviado;
        if (hecho < t.cabecera.size()) {
            v[nv++] = {const_cast<char*>(t.cabecera.data()) + hecho, t.cabecera.size() - hecho};
            hecho = 0;
        } else {
            hecho -= t.cabecera.size();
        }
        if (t.datos && hecho < t.datos->size())
            v[nv++] = {const_cast<char*>(t.datos->data()) + hecho, t.datos->size() - hecho};
        msghdr mh{};
        mh.msg_iov = v;
        mh.msg_iovlen = static_cast<size_t>(nv);
        ssize_t n = nv ? sendmsg(fd, &mh, MSG_NOSIGNAL) : 0;
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            if (errno == EINTR) continue;
            cerrar(fd);
            return;
        }
        t.enviado += static_cast<size_t>(n);
        c.pendiente -= static_cast<size_t>(n);
        if (t.enviado >= t.total()) c.salida.pop_front();
        else break;
    }
    bool quiere = !c.salida.empty();
    if (quiere != c.quiereEscribir) {
        c.quiereEscribir = quiere;
        epoll_event ev{};
        ev.events = EPOLLIN | (quiere ? EPOLLOUT : 0u);
        ev.data.fd = fd;
        epoll_ctl(epoll_, EPOLL_CTL_MOD, fd, &ev);
    }
    if (c.salida.empty() && c.cerrarAlVaciar) cerrar(fd);
}

void ServidorWeb::repartir() {
    std::deque<Mensaje> lista;
    {
        std::lock_guard<std::mutex> g(cerrojoCola_);
        lista.swap(cola_);
    }
    std::vector<int> fds;
    for (auto& [fd, c] : conexiones_) if (c->ws) fds.push_back(fd);
    for (const Mensaje& m : lista) {
        std::string cab = cabeceraTrama(m.texto ? 0x1 : 0x2, m.datos->size());
        bool descartable = m.tipo == Mensaje::ESPECTRO || m.tipo == Mensaje::EMISORA || m.tipo == Mensaje::MODULO;
        for (int fd : fds) {
            auto it = conexiones_.find(fd);
            if (it == conexiones_.end()) continue;
            Conexion& c = *it->second;
            if (m.tipo == Mensaje::AUDIO && !c.audio) continue;
            if (!m.modulo.empty() && !c.modulos.count(m.modulo)) continue;
            if (c.pendiente > LIMITE_CONEXION) {
                bitacora::avisar("un navegador (" + c.ip + ") no lee lo que se le manda (" + std::to_string(c.pendiente >> 20) +
                                 " MB pendientes): se cierra su conexión");
                cerrar(fd);
                continue;
            }
            if (descartable && c.pendiente > LIMITE_DESCARTABLE) { c.descartados++; continue; }
            Trozo t;
            t.cabecera = cab;
            t.datos = m.datos;
            enviar(c, std::move(t));
        }
    }
}

void ServidorWeb::actualizarCuentas() {
    int ws = 0, audio = 0;
    std::set<std::string> suscritos;
    for (auto& [fd, c] : conexiones_) {
        if (c->ws) { ws++; audio += c->audio; suscritos.insert(c->modulos.begin(), c->modulos.end()); }
    }
    {
        std::lock_guard<std::mutex> g(cerrojoSuscritos_);
        suscritos_.swap(suscritos);
    }
    clientes_ = ws;
    conAudio_ = audio;
    bool hay = ws > 0;
    if (hay == habiaClientes_) return;
    habiaClientes_ = hay;
    bitacora::escribir(std::string("web: ") + (hay ? "primer cliente" : "sin clientes"));
    if (hay) {
        armarEspera(false);
        if (receptor_) receptor_->hayClientes(true);
    } else {
        bitacora::avisar("sin navegadores: si no vuelve ninguno en " + std::to_string(static_cast<int>(espera_)) +
                         " s, se para la fuente");
        armarEspera(true);   // si en unos segundos no vuelve nadie, se para la fuente
    }
}

void ServidorWeb::armarEspera(bool armar) {
    itimerspec t{};
    if (armar) {
        t.it_value.tv_sec = static_cast<time_t>(espera_);
        t.it_value.tv_nsec = static_cast<long>((espera_ - static_cast<double>(t.it_value.tv_sec)) * 1e9);
    }
    timerfd_settime(reloj_, 0, &t, nullptr);
}

}  // namespace sintonia
