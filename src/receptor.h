// Motor en tiempo real (Receptor.swift + la parte de órdenes de Control.swift):
//   fuente (HackRF o grabación) → dos hilos de DSP, y lo que hay que enseñar, publicado para la web.
//   Hilo A: banda ancha (espectro, IQ), canalizador y cadena completa de la emisora, audio.
//   Hilo B: banco polifásico y monitores de todas las emisoras (en paralelo).
#pragma once
#include <atomic>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "adsb.h"
#include "am.h"
#include "anillo.h"
#include "bandas.h"
#include "banda.h"
#include "barrido.h"
#include "cadenas.h"
#include "canalizador.h"
#include "escaner.h"
#include "json.h"
#include "mejora_voz.h"
#include "nfm.h"
#include "polifasico.h"
#include "pool.h"
#include "radio.h"
#include "submuestreo.h"

namespace sintonia {

struct Mensaje {
    enum Tipo { ESTADO = 0, AUDIO = 1, ESPECTRO = 2, EMISORA = 3, GRABACIONES = 4, MODULO = 5 };
    Tipo tipo;
    std::shared_ptr<const std::string> datos;
    bool texto;
    std::string modulo = {};   // MODULO: sólo a los navegadores que lo tienen a la vista
};

/// Lo que el motor necesita de la web: publicar (desde cualquier hilo) y saber si hay alguien mirando.
class Publicador {
public:
    virtual ~Publicador() = default;
    virtual void publicar(Mensaje m) = 0;
    virtual int clientes() const = 0;
    virtual bool quiereAudio() const = 0;
    /// Si algún navegador tiene a la vista ese módulo (para no calcular lo que nadie mira).
    virtual bool quiereModulo(const std::string& id) const = 0;
    /// Ejecuta f en el hilo de la web, el de las órdenes (desde un hilo de DSP, para lo que no puede hacer él mismo,
    /// como rearrancar la fuente: se esperaría a sí mismo).
    virtual void enHiloWeb(std::function<void()> f) = 0;
};

/// Bitácora en <datos>/bitacora.log (la de la ejecución anterior, en bitacora-anterior.log).
namespace bitacora {
void abrir(const std::string& dir);
void escribir(const std::string& s);
/// Lo que se ve en la pantalla desde la que se lanzó (con la hora) y, además, en la bitácora: arranques, paradas,
/// navegadores que llegan y se van, errores y un parte por minuto. Lo de cada segundo, sólo en la bitácora.
void avisar(const std::string& s);
std::string mhz(double f);
}  // namespace bitacora

/// Conmutadores de laboratorio, iguales para todos los navegadores.
struct Laboratorio {
    bool cma = true;
    double anchoCanal = 200'000;
    bool hayRuido = false;
    double ruido = 20;
    double bnPLL = 10;
    bool costas = true, gardner = true, adaptado = true, conPiloto = true, desenfasis = true, mono = false;
    bool corregirIQ = true, bandaActiva = true;
};

/// Ajustes del modo AM, iguales para todos los navegadores.
struct LaboratorioAM {
    double ancho = 8'000;
    bool sincrono = false;
    double silenciador = NAN;   // dBFS; NaN, sin silenciador
    double paso = 25'000;
    double bn = 30;
};

/// Ajustes de la FM estrecha, iguales para todos los navegadores.
struct LaboratorioNFM {
    double ancho = 11'000;
    double silenciador = 6;    // margen de «quieting» (dB); NaN, sin silenciador
    bool desenfasis = true;
    bool c4fm = true;          // conmutación automática AMS a voz digital C4FM / YSF
    double paso = 12'500;
};

/// Ajustes del modo ADS-B, iguales para todos los navegadores.
struct LaboratorioADSB {
    double umbral = 6;   // dB sobre el ruido para aceptar un preámbulo
};

/// Ajustes del barrido, iguales para todos los navegadores: el rango en MHz enteros (hasta − desde, múltiplo de 20) y los
/// puntos de la FFT (el bin mide 20 MHz/n). De serie, todo lo que sintoniza el HackRF.
struct LaboratorioBarrido {
    // La ventana: 30 anchos de 20 MHz como mucho, que se mueve sobre un mapa del
    // espectro entero hecho con una pasada completa al entrar (el «panorama»). De serie, de la FM a la TDT.
    static constexpr int VENTANA_MAX = 600;
    int desde = 80, hasta = 680;
    int nPedido = 32;   // la resolución elegida: bin de 625 kHz, 9600 bins de 1 a 6001 MHz
    int n = 32;         // la que se usa: la elegida o, si con ella la pasada pasa de MAX_BINS, la más fina que quepa
};

/// Lo roto a propósito desde la pestaña «Cadena», igual para todos los navegadores.
/// Vive sólo en memoria y vuelve a lo normal al cambiar de modo. Etapa 1: el primer diezmado (en ADS-B, su paso bajo);
/// etapa 2: el segundo (en FM, el filtro del canal).
struct Rotura {
    int bits = 8;                       // bits del ADC: 8 (normal) a 1
    bool sinAntialias[3] = {false, false, false};
    int acortar[3] = {1, 1, 1};         // 1/acortar de los coeficientes: 1, 2, 4 u 8
    int demas = 1;                      // diezmar de más el canal: 1, 2, 4 u 8
    bool rota() const {
        return bits < 8 || sinAntialias[1] || sinAntialias[2] || acortar[1] > 1 || acortar[2] > 1 || demas > 1;
    }
};

/// Lo que se quiere del escáner (lo cambian las órdenes; lo aplica el hilo A).
struct ConfigEscaner {
    bool activo = false;
    std::string listaAM = "Aviación (AM)", listaNFM = "Radioaficionados 2 m (FM estrecha)";   // cada modo, la suya
    double umbral = 10;
};

struct InfoEmisoraBanda {
    double frecuencia = 0, nivelDB = 0, sobreSuelo = 0;
    std::string nombre, rt;
    bool hayPI = false;
    uint16_t pi = 0;
    int pty = -1;
    bool estereo = false, rds = false;
    double bler = 1;
    float mer = 0;
    double desvioHz = 0, ppm = 0, pilotoHz = NAN, fasePiloto = NAN;
    long grupos = 0;
};

class Receptor {
public:
    enum class Modo { FM, AM, NFM, ADSB, BARRIDO };
    static const std::vector<double> muestreos;
    static constexpr size_t bloque = 1 << 18;   // bytes por bloque (131072 muestras complejas)

    Receptor(std::string dirDatos, Publicador* pub);
    ~Receptor();

    /// Lo llama la web: con el primer cliente arranca la fuente; sin clientes, la para.
    void hayClientes(bool si);
    /// Orden de un navegador (objeto JSON plano con "c").
    void orden(const std::map<std::string, ValorJSON>& o);
    /// Arranca con una grabación dada por ruta (línea de órdenes) en vez del HackRF.
    void usarFicheroInicial(const std::string& ruta);
    std::string estadoJSON();
    std::string grabacionesJSON();
    /// Una línea con lo que se va a hacer al arrancar (modo, fs, frecuencia, listas), para la pantalla.
    std::string resumenAjustes();

private:
    enum class Fuente { HACKRF, FICHERO, PARADA };

    // Arranque y parada (hilo de la web)
    void arrancar();
    void arrancarHackRF(bool conservarCentro = false);
    void arrancarFichero(const std::string& ruta);
    void arrancarComun(const std::string& etiqueta);
    void lanzarHilos();
    void parar();
    void publicarEstado();
    void guardarAjustes();
    void cargarAjustes();

    // Modos: uno activo para todos; cambiar para la fuente y la vuelve a arrancar con el otro
    void cambiarModo(Modo m);
    static const char* nombreModo(Modo m) {
        return m == Modo::AM ? "am" : m == Modo::NFM ? "nfm" : m == Modo::ADSB ? "adsb" : m == Modo::BARRIDO ? "barrido" : "fm";
    }
    static const char* nombreVisible(Modo m) {
        return m == Modo::AM ? "AM" : m == Modo::NFM ? "NFM" : m == Modo::ADSB ? "ADS-B" : m == Modo::BARRIDO ? "Barrido" : "FM";
    }
    /// La fs que se recomienda en cada modo (la de serie): FM 16 Msps, casi toda la banda sin desbordamientos USB; AM 20,
    /// la banda aérea entera; NFM 16; ADS-B 8, cuatro muestras por chip (más no mejora la decodificación).
    static double fsRecomendada(Modo m) { return m == Modo::AM || m == Modo::BARRIDO ? 20e6 : m == Modo::ADSB ? 8e6 : 16e6; }
    /// Los modos sin frecuencia que sintonizar: el ADS-B (fijo en 1090 MHz) y el barrido (un rango).
    bool sinSintonia() const { return modo_ == Modo::ADSB || modo_ == Modo::BARRIDO; }
    /// AM y FM estrecha: un canal que se sintoniza, con escáner.
    bool estrecho() const { return modo_ == Modo::AM || modo_ == Modo::NFM; }
    std::string& listaEsc() { return modo_ == Modo::AM ? escCfg_.listaAM : escCfg_.listaNFM; }
    void aplicarAM();
    void aplicarNFM();
    void aplicarMejora();
    void aplicarADSB();
    void aplicarRotura();
    /// Los datos del diagrama de la pestaña «Cadena» (módulo `cadena`): tasas, diezmados, coeficientes y respuestas.
    void publicarCadena();
    /// El rango del barrido, en MHz: lo deja en 1–6001, con hasta − desde múltiplo de 20 y al menos 20.
    static void ajustarRango(int& desde, int& hasta);
    /// Si la frecuencia que recuerda el modo m no cae en una de sus bandas, la de entrada de su banda de serie. Dice si la
    /// ha cambiado.
    bool aBanda(int m);
    /// Si una lista del escáner vale para el modo (las de serie, por su modulación; las propias, en los dos).
    bool listaDelModo(const std::string& nombre, Modo m) const;

    // Escáner y listas de canales (listas.json en el directorio de datos)
    void cargarListas();
    void guardarListas();
    ListaCanales lista(const std::string& nombre) const;
    void aplicarEscaner(bool arrancar);
    void escanear(const std::vector<float>& rf, double t);
    void aplicarSondas();
    void vigilarSondas(const std::vector<float>& rf, double t, double fc, double fs, double ancho, double ppm);
    struct CanalBandaInfo { double f; std::string nombre; std::string detalle; bool propio = false; };
    std::vector<CanalBandaInfo> canalesEfectivos(const std::string& id) const;
    int indiceCanalEfectivo(const std::string& id, double f) const;
    void aplicarCanalesBanda(bool forzar = false);
    void medirCanalesBanda(const std::vector<float>& rf, double t, double fc, double fs, double ancho, double ppm);

    // Sintonía (Receptor.centro, sintonizar, recentrar; Control.moverBanda)
    double centroPara(double f, double fs) const;
    bool hayQueRecentrar(double f, double fc, double fs) const;
    void sintonizar(double f);
    void recentrar(double nuevo, double f);
    void sintonizarCadena(double f, double fc);   // en el hilo A
    void pararEscanerAMano();
    void moverBanda(double centro);
    void cambiarMuestreo(double fs);
    void fijarGanancias(uint32_t lna, uint32_t vga, bool amp);
    void alternarGrabacion();
    void aplicarLaboratorio();

    void enA(std::function<void()> f);
    void enB(std::function<void()> f);
    void ejecutarOrdenes(bool a);

    // Hilos de DSP
    void bucleA();
    void bucleB();
    void bucleBarrido();   // el hilo A en el modo barrido
    void publicarBarrido(const CadenaBarrido& c, const std::vector<float>& media, const std::vector<float>& maximo, int pasadas,
                         float cmin, float cmax);
    void publicarPanorama();
    /// El parte de cada minuto para la pantalla (en el hilo A).
    std::string latido(double carga, long usb, long perdidas);
    void autoGanancia(float picoADC, double fraccionRecorte);
    void descubrir(BancoPolifasico& pfb);
    void publicarTabla(double carga);
    void publicarEmisora();
    void publicarAM();
    void publicarNFM();
    void publicarADSB();
    void publicarEspectro(const std::vector<float>& rf, const std::vector<float>& rfSuave);
    void alAudio(const float* l, const float* r, int n, double fsAudio);

    const std::string dir_;
    Publicador* pub_;
    std::mutex m_;                 // estado compartido entre la web y los hilos de DSP

    // Lo que se quiere (lo cambian las órdenes) y cómo está
    Fuente deseada_ = Fuente::HACKRF;
    std::string rutaFichero_;
    double fs_ = 16'000'000;              // la preferida para el HackRF (se guarda)
    double fsActual_ = 0;                 // la de la fuente en marcha (HackRF o grabación)
    double fc_ = 97'800'000, frecuencia_ = 92'000'000;
    uint32_t lna_ = 24, vga_ = 16;
    bool amp_ = false;
    std::atomic<bool> gananciaAuto_{true};
    Laboratorio lab_;
    Modo modo_ = Modo::BARRIDO;   // se arranca siempre en Panorama
    // Lo que recuerda cada modo (FM, AM, NFM): fs, frecuencia y ganancias. El modo activo lo lleva en fs_,
    // frecuencia_, lna_, vga_, amp_ y gananciaAuto_; se guarda aquí al cambiar de modo y al escribir ajustes.json.
    struct AjustesModo {
        double fs, frecuencia;
        uint32_t lna = 24, vga = 16;
        bool amp = false, gananciaAuto = true;
    };
    static constexpr int NMODOS = 5;
    static constexpr double F_ADSB = 1'090'000'000;
    AjustesModo ajustesModo_[NMODOS] = {{16'000'000, 92'000'000},        // las de entrada de las bandas de serie
                                        {20'000'000, 113'400'000},
                                        {16'000'000, 144'800'000},
                                        {8'000'000, F_ADSB, 32, 20, true, true},
                                        {20'000'000, F_ADSB, 16, 20, false, true}};   // barrido: fs y frecuencia no se usan
    AjustesModo ajustesActuales() const { return {fs_, frecuencia_, lna_, vga_, amp_, gananciaAuto_.load()}; }
    void tomarAjustes(const AjustesModo& a) {
        fs_ = a.fs; frecuencia_ = a.frecuencia; lna_ = a.lna; vga_ = a.vga; amp_ = a.amp; gananciaAuto_ = a.gananciaAuto;
    }
    LaboratorioAM labAM_;
    LaboratorioNFM labNFM_;
    AjustesMejora mejora_;
    LaboratorioADSB labADSB_;
    LaboratorioBarrido labBarrido_;
    Rotura rotura_;
    // El panorama del barrido: una pasada de 1 a 6001 MHz con bins de 1,25 MHz al arrancar el barrido (o al pedirlo),
    // antes de ir a la ventana. Lo escribe el hilo A y se manda cada pocos segundos a quien lo tenga a la vista.
    static constexpr int PANORAMA_N = 16;
    std::atomic<bool> panoramaPendiente_{true};
    bool enPanorama_ = false;
    std::vector<float> panorama_;
    double tPanorama_ = 0;   // cuándo se hizo (reloj de pared)
    std::unique_ptr<Submuestreo> demas_;   // del hilo A: diezmar de más el canal (FM, AM y NFM)
    // Posición del receptor para la CPR del ADS-B: la manda cada navegador desde su localStorage y aquí sólo vive en
    // memoria (ningún fichero del servidor la guarda, ni la bitácora).
    double receptorLat_ = NAN, receptorLon_ = NAN;
    // Del hilo A: cuándo se publicó cada módulo del ADS-B (s de señal) y la última captura de pulsos enviada
    double tResumen_ = -1e9, tAviones_ = -1e9, tMensajes_ = -1e9, tMensajesTodos_ = -1e9, tTrafico_ = -1e9;
    long capturaEnviada_ = -1, mensajeEnviado_ = -1;
    ConfigEscaner escCfg_;
    std::vector<ListaCanales> listas_;               // las propias (las de serie no se guardan)
    std::string escResumen_ = "{}";                  // JSON del escáner para el estado (lo escribe el hilo A)
    std::vector<CanalEscaner> sondasAM_;
    bool vigilar_ = false;
    std::string sondasResumen_ = "{}";
    struct EstadoCanalesBanda {
        std::string banda;
        std::vector<float> niveles;
        std::set<int> activos;                       // RF por encima del umbral en el espectro
        std::set<int> abiertos;                      // silenciador abierto (contribuyendo al audio)
        std::map<int, std::string> c4fm;             // canales decodificando C4FM/YSF -> indicativo (o vacío)
    };
    std::string bandaCanalesId_;
    bool canalesSilencio_ = false;                   // verdadero al pulsar «Ninguno» o apagar el último canal
    std::map<std::string, std::vector<CanalBandaInfo>> canalesPropios_;
    std::map<std::string, std::set<int>> canalesActivos_;
    EstadoCanalesBanda canalesEstado_;
    Escaner canales_;                                // del hilo A: mide RF de todos los canales de la banda NFM
    Escaner sondas_;                                 // del hilo A (sólo AM)
    Escaner escaner_;                                // del hilo A
    double tA_ = 0;                                  // segundos de señal del hilo A (para el escáner)
    double ppmConsensoAnt_ = NAN;                    // el último consenso de la FM que se tomó como error de reloj
    int canalVigilado_ = -1;                         // del escáner: si el canal actual lleva modulación
    double tVigilado_ = 0;
    std::vector<float> audioVigilado_;               // nivel del audio desde los 2 s de llegar
    bool vigiladoDecidido_ = false, abrioVigilado_ = false;
    double ppmReloj_ = 0;                            // error del reloj del HackRF que aprenden la AM y la FM estrecha (se guarda)
    bool funcionando_ = false, esFichero_ = false;
    std::string etiqueta_ = "Sin fuente", error_;

    // Fuente y anillos
    std::unique_ptr<DispositivoHackRF> dispositivo_;
    std::unique_ptr<FuenteFichero> fichero_;
    AnilloBytes anilloA_{1 << 26}, anilloB_{1 << 26};
    Aviso avisoA_, avisoB_;
    Destinos destinos_{};
    std::thread hiloA_, hiloB_;
    std::atomic<bool> seguir_{false};

    // Etapas (cada una es del hilo que la usa)
    std::unique_ptr<EtapaBanda> banda_, bandaB_;
    std::unique_ptr<Canalizador> canal_;
    std::unique_ptr<CadenaEmisora> cadena_;
    std::unique_ptr<CanalizadorFino> canalFino_;
    std::unique_ptr<CadenaAM> cadenaAM_;
    std::unique_ptr<CadenaNFM> cadenaNFM_;
    std::unique_ptr<MezcladorNFM> mezcladorNFM_;     // del hilo A: demodulación simultánea de canales NFM
    bool multiNFMActivo_ = false;                    // del hilo A: el audio sale de mezcladorNFM_
    bool silencioNFMActivo_ = false;                 // del hilo A: todos los canales NFM apagados
    BufF ceroAudio_{1 << 14};                        // del hilo A: silencios cuando canalesSilencio_
    std::unique_ptr<CadenaADSB> cadenaADSB_;
    std::unique_ptr<CadenaBarrido> cadenaBarrido_;
    std::unique_ptr<BancoPolifasico> pfb_;
    std::vector<std::unique_ptr<MonitorEmisora>> monitores_;
    std::unique_ptr<Reparto> reparto_;

    std::mutex cerrojoOrdenes_;
    std::vector<std::function<void()>> ordenesA_, ordenesB_;

    // Lo que publican los hilos (bajo m_)
    struct Frontal {
        double irrAntes = 0, irrDespues = 0;
        float nuR = 0, nuI = 0, picoADC = 0, rmsADC = 0, dcI = 0, dcQ = 0;
        double recorte = 0, cargaA = 0, cargaB = 0, tiempoSenal = 0;
        long perdidas = 0, usb = 0, usbMax = 0, usbRecientes = 0;
        float cascadaMin = -100, cascadaMax = -40;
    } frontal_;
    std::vector<InfoEmisoraBanda> emisoras_;
    double sueloBanda_ = 0, ppmConsenso_ = NAN, ppmDispersion_ = NAN;
    std::vector<float> pfbRespuesta_;

    // Grabación (la escribe el hilo A)
    FILE* grabacion_ = nullptr;
    std::atomic<bool> grabando_{false};
    std::atomic<long> bytesGrabados_{0};

    // Del hilo B
    double sueloB_ = 0;
    std::map<int, double> nivelesCanal_;
    // Del hilo A (bitácora y medidas del audio)
    long noFinitas_ = 0;
    float picoBloque_ = 0;
    // Para la pantalla: cuándo empezó el arranque en curso y lo que ya se ha contado de él (cada hito, una vez)
    double tArranque_ = 0;
    bool avisoMuestras_ = false, avisoPiloto_ = false, avisoRDS_ = false, avisoPortadora_ = false, avisoADSB_ = false,
         avisoPosicion_ = false, avisoBarrido_ = false;
};

}  // namespace sintonia
