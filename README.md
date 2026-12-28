# Sintonía

Receptor definido por software (SDR) en C++ para **HackRF One** con interfaz web en tiempo real (espectro, cascada, demodulación, decodificación digital y audio por WebSocket).

![Panorama de 1 a 6000 MHz en Sintonía](docs/capturas/panorama.png)

## Qué incluye

- **Panorama (1–6000 MHz):** barrido por firmware con mapa completo, ventana deslizante, trazas actual/media/máximo retenido, rotulado de bandas e identificación al hacer clic.
- **FM estéreo y RDS:** filtro de canal, ecualizador CMA, PLL estéreo en 19 kHz, decodificación RDS (PI/PS/RT/MER), mejora de voz RNNoise y tabla de emisoras en vivo.
- **AM:** aviación civil/militar y onda media, PLL síncrono, envolvente y sondas de actividad.
- **NFM y voz digital C4FM / YSF:** escucha simultánea multicanal (`2 m`, `PMR446`, `70 cm`, `Marina VHF`), escáner de ventana completa, subtonos CTCSS y decodificador automático Yaesu System Fusion (AMBE+2 / IMBE).
- **ADS-B y Mode S (1090 MHz):** tramas DF17/18 (con corrección de 1 bit), DF11 y registros Comm-B sobre mapa vectorial integrado o teselas de OpenStreetMap.
- **Pestaña Cadena:** diagrama de bloques interactivo del procesado DSP con fórmulas y experimentos didácticos (*romper a propósito* ADC, antialias, filtros y diezmado).

![FM estéreo con RDS](docs/capturas/fm-escuchar.png)

![Mapa ADS-B en 1090 MHz](docs/capturas/adsb-mapa.png)

## Inicio rápido

Dependencias en Debian/Ubuntu:

```bash
sudo apt install g++ make pkg-config libhackrf-dev hackrf libfftw3-dev
```

Compilar y lanzar:

```bash
make
./sintonia
```

Abre `http://localhost:8019/` (o la IP del servidor) en **Firefox** (en Safari el audio en tiempo real se entrecorta).

## Documentación

La documentación completa, con capturas de cada modo y detalle técnico, está publicada en **[amgomez.github.io/sintonia](https://amgomez.github.io/sintonia/)**:

- [Inicio, compilación y arquitectura](https://amgomez.github.io/sintonia/index.html)
- [Modos de recepción (Panorama, FM, AM, NFM y C4FM/YSF)](https://amgomez.github.io/sintonia/modos.html)
- [ADS-B y Mode S](https://amgomez.github.io/sintonia/adsb.html)
- [Biblioteca DSP, módulos y pestaña Cadena](https://amgomez.github.io/sintonia/dsp.html)
- [Protocolo WebSocket y desarrollo](https://amgomez.github.io/sintonia/protocolo.html)
- [Pruebas, rendimiento y trampas conocidas](https://amgomez.github.io/sintonia/pruebas.html)
