// Sintonía para Linux: receptor de FM estéreo con RDS para el HackRF One, con interfaz web.
// Versión en C++ de la app de Mac (la implementación original en Swift), con el mismo diseño del
// procesado; cómo está hecha, en README.md.
//
//   sintonia [--puerto 8019] [--datos DIR] [--fichero f.cs8]    servidor web (la fuente arranca con el primer cliente)
//   sintonia --analiza f.cs8 --fs … --fc … --f … [--banda] …     análisis sin interfaz de una grabación
//   sintonia --escalon [dB …] [--rafaga N] [--nan] [--sin-cma]    prueba de robustez de la cadena
//   sintonia --adsb f.cs8 [--fs …] [--receptor LAT,LON] [--mensajes]  decodifica Mode S de una grabación, sin interfaz
//   sintonia --modos HEX …                                         decodifica mensajes Mode S sueltos
// Se lanza a mano en una sesión SSH y vive lo que ella: Ctrl-C, o cerrar la sesión, la para y suelta el HackRF.
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "receptor.h"
#include "web.h"

namespace sintonia {
int analizar(const std::vector<std::string>& a);
int escalon(const std::vector<std::string>& a);
int analizarADSB(const std::vector<std::string>& a);
int decodificarModos(const std::vector<std::string>& a);
}  // namespace sintonia

namespace {
/// Directorio del ejecutable: los datos van a su lado (~/sintonia/datos), se lance desde donde se lance.
std::string dirPrograma() {
    char b[4096];
    ssize_t n = readlink("/proc/self/exe", b, sizeof b - 1);
    if (n <= 0) return ".";
    b[n] = 0;
    std::string s(b);
    return s.substr(0, s.find_last_of('/'));
}

/// Las direcciones en las que abrir la página (IPv4 de la máquina, sin la de bucle).
std::string direcciones(int puerto) {
    std::string r;
    ifaddrs* lista = nullptr;
    if (getifaddrs(&lista) != 0) return r;
    for (ifaddrs* p = lista; p; p = p->ifa_next) {
        if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET || (p->ifa_flags & IFF_LOOPBACK)) continue;
        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(p->ifa_addr)->sin_addr, ip, sizeof ip);
        r += std::string(r.empty() ? "" : "  ") + "http://" + ip + ":" + std::to_string(puerto) + "/";
    }
    freeifaddrs(lista);
    return r;
}
}  // namespace

int main(int argc, char** argv) {
    using namespace sintonia;
    std::vector<std::string> a(argv + 1, argv + argc);
    auto valor = [&](const char* nombre) -> const char* {
        for (size_t i = 0; i + 1 < a.size(); i++) if (a[i] == nombre) return a[i + 1].c_str();
        return nullptr;
    };
    for (size_t i = 0; i < a.size(); i++) {
        if (a[i] == "--analiza") return analizar(a);
        if (a[i] == "--adsb") return analizarADSB(a);
        if (a[i] == "--modos") return decodificarModos(std::vector<std::string>(a.begin() + static_cast<long>(i) + 1, a.end()));
        if (a[i] == "--escalon") return escalon(std::vector<std::string>(a.begin() + static_cast<long>(i) + 1, a.end()));
        if (a[i] == "--ayuda" || a[i] == "-h") {
            std::printf("sintonia [--puerto 8019] [--datos DIR] [--fichero f.cs8]\n"
                        "sintonia --analiza f.cs8 --fs FS --fc FC --f F [--segundos N] [--banda] [--wav s.wav]\n"
                        "         [--sin-cma] [--sin-costas] [--sin-gardner] [--sin-adaptado] [--nco-libre] [--snr dB]\n"
                        "sintonia --escalon [dB ...] [--rafaga N] [--nan] [--sin-cma]\n"
                        "sintonia --adsb f.cs8 [--fs FS] [--segundos N] [--umbral dB] [--receptor LAT,LON] [--mensajes]\n"
                        "sintonia --modos HEX ...\n");
            return 0;
        }
    }
    int puerto = valor("--puerto") ? std::atoi(valor("--puerto")) : 8019;
    std::string datos = valor("--datos") ? valor("--datos") : dirPrograma() + "/datos";
    try {
        bitacora::abrir(datos);
        bitacora::avisar("Sintonía para Linux · pid " + std::to_string(getpid()) + " · datos en " + datos);
        {
            ServidorWeb web(puerto);
            Receptor receptor(datos, &web);
            if (const char* f = valor("--fichero")) receptor.usarFicheroInicial(f);
            web.fijarReceptor(&receptor);
            bitacora::avisar(receptor.resumenAjustes());
            bitacora::avisar("web lista: abre " + direcciones(puerto) + " en Firefox (nunca en Safari: el audio se entrecorta)");
            bitacora::avisar("la fuente arranca cuando se conecta el primer navegador · Ctrl-C para salir");
            web.ejecutar();
            web.fijarReceptor(nullptr);
        }   // aquí el receptor se para y suelta el HackRF
        bitacora::avisar("fin");
        return 0;
    } catch (const std::exception& e) {
        bitacora::avisar(std::string("ERROR, Sintonía se cierra: ") + e.what());
        return 1;
    }
}
