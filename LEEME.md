# Sintonía para Linux

Receptor para el HackRF One con interfaz web, por **modos**: FM estéreo con RDS, AM y FM estrecha (NFM), con un
**escáner** en la AM y la NFM, **ADS-B y Mode S** en 1090 MHz (aviones en un mapa, con la decodificación a la vista) y un
**analizador de barrido** de 1 MHz a 6 GHz. El modo es común a todos los
navegadores (se cambia en la barra; la fuente se para y vuelve a arrancar), y la ventana de cada modo se compone de
**módulos** que cada navegador quita, añade y ordena («✎ módulos»). El procesado común de los modos es la
biblioteca `src/dsp`, pensada también para enseñar. Reescrita en C++ desde la implementación original en Swift, manteniendo el mismo diseño de procesado.

## Usar

- **`./sintonia`** (en local o en una sesión SSH) y abrir
  `http://localhost:8019/` (o la IP del servidor) **en Firefox, nunca en Safari**, donde el audio se entrecorta (lo recuerda el mensaje
  de arranque). Vive lo que la sesión: Ctrl-C o cerrarla la para y suelta el HackRF
  (SIGINT, SIGTERM y SIGHUP). Sin servicio ni jaula, con el usuario actual.
- El HackRF sólo recibe con algún navegador conectado: arranca con el primero y se para 15 s después de
  irse el último. Sin nadie mirando, el proceso no gasta CPU.
- **La pantalla de la sesión cuenta lo que hace**, con la hora (`bitacora::avisar`, que lo escribe también en la
  bitácora): los ajustes con que arranca y la dirección de la web; cada página pedida y cada navegador que llega o se va,
  con su IP; cada paso del arranque de la fuente con lo que tarda (abrir el HackRF, configurarlo, preparar el procesado,
  primeras muestras); los primeros enganches de cada arranque (piloto y RDS en FM, portadora en AM, primer mensaje y
  primer avión con posición en ADS-B); los cambios de modo, las grabaciones, los errores (con qué mirar) y un parte por
  minuto (modo, lo que recibe, navegadores, carga de los hilos y, si los hay, desbordamientos USB y muestras perdidas).
  Lo de cada segundo va sólo a la bitácora.
- El audio se pide en cada navegador con «▶ Escuchar» (sólo se manda a los que lo piden).
- **Módulos**: cada navegador recuerda los suyos (localStorage) y le dice al servidor cuáles tiene a la vista; el
  servidor sólo calcula y manda esos (más el resumen del modo). «restablecer» vuelve a los de serie.
- **Orientarse sin saber de radio** (`web/escuchar.js`):
  - **Clic en una señal del espectro**: una ficha dice qué es por su banda (`identificar`, con detalle dentro de la
    banda: VOR o voz en aviación, APRS o repetidor en 2 m, canal de PMR446 o de TDT…) y cómo es en el espectro
    (`medirSenal`: cuánto destaca de la mediana, ancho a −10 dB y en qué fracción de los últimos 100 espectros crudos
    estaba: continua o a ráfagas). Si cerca del clic destaca algo, cuenta su máximo y no el píxel. En FM, AM y NFM la
    sintoniza siempre en el modo actual (para experimentar libremente por todo el
    espectro) y, si pertenece a otro modo, ofrece además el botón «Escuchar en …» (la orden `modo` con `f`). Nada cambia
    de modo sin pedirlo. ⌥ y clic sintoniza exacto,
    sin ficha.
  - **La primera pestaña de cada modo, «Escuchar»**, con lo justo (en FM, la tabla de emisoras, el RDS y las escenas; en
    AM, las escenas, las sondas, el canal, el audio y la portadora; en NFM, los canales de la banda activa, las sondas —ocultas
    en bandas cerradas como PMR446 o Marina mientras no haya sondas en ventana—, el canal, el subtono y el discriminador);
    las demás, de laboratorio. En ADS-B, la de Tráfico ya lo era.
    Al cambiar el número de pestañas, las vistas guardadas de ese modo en cada navegador vuelven a las de serie.
  - **Escenas de un clic** (módulo «Qué oír aquí», en FM y AM): en FM, la emisora más fuerte (con RDS si lo tiene)
    y la siguiente; en AM, la baliza VOR más fuerte que se vea entre 108 y 118 MHz (si no, 113,4), la torre y los
    pilotos con el escáner y 121,5 MHz.
  - **Bandas y canales en NFM** (decidido el 27/12/2026): encima del waterfall aparece una franja con las cuatro bandas
    de NFM (`2 m`, `Walkies PMR446`, `70 cm`, `Marina VHF`, definidas en `src/bandas.cpp`). En PMR446 (200 kHz de ancho),
    `centroPara` centra el HackRF en 445,9 MHz para que la continua (±25 kHz) no tape los canales 7–10. El módulo
    `nfm.canales` sustituye a «Qué oír aquí» en NFM: muestra los 16 canales de PMR446 en dos columnas (1–8 clásicos,
    9–16 ampliados), los canales de referencia de 2 m (llamada 145,500, símplex, APRS, repetidores R0–R7) y 70 cm
    (433,500 y repetidores 438,65–439,40) junto a Sondas, y los canales principales de Marina VHF; todos con nivel en vivo
    (dB sobre la mediana del espectro), sintonía con un clic, exclusión individual y botón «▶ Vigilar» propio.
  - En la barra: el largo de cada brazo del dipolo (λ/4) para la frecuencia sintonizada y el margen del ADC (satura,
    bien o poca señal, con 20·log10(128/pico)); en el desplegable de fs, la recomendada del modo (FM 16, AM 20, NFM 16,
    ADS-B 8 Msps).
- **Ganancia automática** (`autoGanancia`): reparte LNA, VGA y amplificador por una escalera de 50 peldaños de 1 o 2 dB
  (primero el LNA hasta 32 con el VGA rellenando, luego el VGA hasta 40, luego el amplificador y al final el resto) para
  llevar el pico del ADC a unos 90 de 128; no toca entre 71 y 113, y si satura baja 8 dB de golpe. Con peldaños de 8 dB
  (sólo el LNA) se quedaba a 1 dB de saturar en FM. Medido el 14/12/2026 en vivo: FM con el pico entre 93 y 100, AM 90,
  NFM 88 y ADS-B 89, sin recortes.
- **Bandas** (`src/bandas.cpp`): cada modo tiene las suyas (FM: la comercial; AM: aviación, de 108 a 137 MHz, y onda
  media; NFM: 2 m, marina VHF, 70 cm y PMR446). **Un modo recuerda su frecuencia sólo si cae en una de sus bandas**; si
  no, al cargar los ajustes o al entrar en él, va a la de entrada de su banda de serie (FM 92,0 MHz; AM 113,4 MHz, una
  VOR que se recibe aquí con el dipolo; NFM 144,800 MHz, el APRS), y lo dice en la pantalla. Así se evita dejar guardadas frecuencias sin señal al arrastrar la banda. El centro
  del HackRF (`centroPara`) se coloca en el punto medio de la banda correspondiente mientras la emisora quepa en lo
  visible (`±0,5·fs`; si la banda es más ancha y la emisora no cabe en el centro, alrededor de ésta sin salirse de la
  banda). Volver a pulsar el botón del modo activo recentra en su banda; sintonizar dentro de lo visible (`±0,5·fs`) no
  mueve el centro, y sólo se recentra si la frecuencia pedida cae fuera de la ventana. En FM, AM y NFM hay botones flotantes `− + ◀ ▶` sobre el espectro (igual que en Panorama) además del arrastre: `◀ ▶` saltan media ventana (trasladando la parte solapada de la cascada) y las lupas `− +` (y las teclas `+`/`−`) cambian la frecuencia de muestreo `fs` del HackRF por peldaños (`2,4 · 4,8 · 8 · 16 · 20 Msps`), conservando el centro actual si la emisora sigue dentro (si no, centrando en la emisora). El espectro rotula en una franja las bandas conocidas que se ven (también las de ningún
  modo: TDT, telefonía, ISM, radiosondas…), y junto al dial sale la banda de la emisora.
  El botón «Centrar banda» del waterfall (diana junto a las flechas) coloca el centro en el punto medio de la banda
  del modo actual, o de su banda de serie si la frecuencia está fuera de las suyas. Conserva fs, las sondas y la
  frecuencia sintonizada si cabe en la nueva ventana. Comprobado en vivo el 18/12/2026 en AM (122,5 MHz) y NFM (145 MHz).
  **Las bandas conocidas están en dos listas que se tocan juntas**: `src/bandas.cpp` (la franja del espectro y «Bandas
  a la vista») e `identificar()` en `web/escuchar.js` (la ficha del clic). Desde el 14/12/2026 llegan a 6 GHz: subidas
  y bajadas de telefonía (700, 800, 900, 1800, 2100, 2600), DECT, 5G de 3,5 GHz, WiFi de 2,4, 5 y 6 GHz, ISM 5,8, GPS
  L1, TETRA (sólo rotulada), el radar secundario de 1030 MHz y la **aviación militar UHF (225–400 MHz), banda de la
  AM** con entrada en 243 MHz. En `identificar()` el orden importa: TETRA (380–400) va antes que la militar.
- **Panorama**: así se rotula el modo `barrido` en la página (botón, ayuda, «Escuchar en …»; el nombre interno no
  cambia). Es el primero del selector y **Sintonía arranca siempre en él**: `modo_` empieza en `BARRIDO` y el `modo`
  de `ajustes.json` no se lee al arrancar (se sigue guardando).
- **Listas del escáner y bandas**: elegir una lista de otra banda que la sintonizada salta a esa banda, a su frecuencia
  de entrada (`escanerLista` en `receptor.cpp`). «Aviación militar UHF (AM)» va de 225 a 379,975 MHz: sin la parte de
  TETRA, cuyas portadoras fijas engancharían el escáner.
- **AM**: sintonizable en cualquier frecuencia (onda media y VHF); paso en la barra (1 a 100 kHz, 8,33 y 12,5
  incluidos), filtro del canal, silenciador por nivel, Bn del PLL y detector de envolvente o síncrono en los módulos.
- **NFM**: filtro del canal (±3 a ±8 kHz; con ±5,5 o menos, desviación nominal de 2,5 kHz, y si no, de 5), silenciador
  por ruido (margen de «quieting»), desénfasis y detección del subtono CTCSS.
- **Escáner** (módulo de la AM y la NFM; cada modo sólo ofrece las listas de serie de su modulación, y las propias):
  elige una lista, «▶ escanear», y salta al canal que abre. Sintonizar a mano
  lo para. «excluir» saca el canal actual; «readmitir», todos los excluidos. **Listas**: cuatro de serie (PMR446,
  aviación, 2 m y 70 cm) y las propias, que se editan en «editar listas…» y se guardan en `datos/listas.json`; cada
  modo recuerda la suya.
- **Sondas de actividad (AM y NFM)**: Mayús + clic en el espectro o en una ráfaga del waterfall coloca una sonda
  (otro Mayús + clic sobre ella, o × en el módulo «Sondas», la quita). Si la fila cruda aún está disponible, se busca
  el máximo cerca del clic y se corrige el error de reloj aprendido. Las marcas son frecuencias absolutas, con una
  línea discontinua y un triángulo (gris en espera, verde con energía). «Vigilar» activa la sintonización automática.
  El módulo de Escuchar muestra todas las sondas, el nivel sobre el ruido y cuántas caben en la ventana. El escáner
  de listas sigue en Receptor. Las sondas de AM y NFM son independientes y viven en memoria mientras corre Sintonía;
  cambiar de fuente o modo, o sintonizar a mano, para la vigilancia. Las marcas se conservan al mover la banda.
  El umbral es el mismo que el del escáner. En el hilo A, reutiliza `Escaner` con `sondas=true`: dos espectros
  consecutivos para entrar, histéresis de 3 dB, conserva el canal mientras tenga energía y hasta 350 ms de pausa
  (si habla otro, 100 ms). Nunca salta de ventana ni excluye automáticamente una frecuencia elegida. No vigila los
  ±25 kHz de la continua ni los canales cuyo filtro queda fuera de lo visible. Silencia el audio entre transmisiones.
  El comienzo de la ráfaga que precede a la detección no se recupera.
- **ADS-B**: el HackRF fijo en 1090 MHz (sintonizar, el paso y arrastrar la banda no hacen nada); a cualquier fs (8 Msps
  de serie). Cuatro vistas: tráfico (mapa, lista y ficha del avión elegido), señal (los pulsos de un mensaje con sus bits
  y su CRC, la CPR paso a paso y el tráfico por formato), mensajes y frontal. El mapa se dibuja con los contornos de
  Natural Earth que van dentro del programa o, a elegir en su cabecera, con las teselas de OpenStreetMap (las pide el
  navegador a `tile.openstreetmap.org`). **La posición del receptor** se escribe en «receptor…» del mapa y se queda en el
  localStorage de cada navegador, que se la manda al servidor al conectar; éste la usa sólo en memoria (ni ajustes ni
  bitácora). Hace falta para los aviones en tierra; sin ella, los que están en vuelo salen igual por
  decodificación global. El umbral del preámbulo, en el módulo de tráfico.
- **Barrido**: el firmware del HackRF salta él solo de frecuencia
  (`hackrf_init_sweep`) y se ve de un vistazo todo el espectro, de serie de 1 a 6001 MHz (600 sintonías por pasada,
  unos 0,75 s). No demodula: para buscar señales y escucharlas luego en su modo. **Ventana y mapa** (14/12/2026): se barre una ventana de hasta 600 MHz (30 anchos, 60 sintonías, unos 75 ms por pasada; de serie, 80–680
  MHz) que se mueve sobre un **mapa** del espectro entero, la franja de arriba del espectro. El mapa lo llena una pasada de
  1 a 6001 MHz con bins de 1,25 MHz al arrancar el barrido (`panoramaPendiente_`: al entrar en el modo, con el primer
  navegador o con «rehacer el mapa»); el hilo A la manda (módulo `barrido.panorama`, bloque 70) y pide al hilo de la web
  (`Publicador::enHiloWeb`) que rearranque con la ventana, porque él no puede pararse a sí mismo. Después, el navegador
  refresca las casillas del mapa que cubre la ventana, sumando la potencia de sus bins (así el nivel es comparable), y
  apaga lo que lleva rato sin verse. En el mapa se arrastra el recuadro de la ventana o se hace clic para centrarla.
  Medido el 14/12/2026: el mapa, en unos 0,7 s; la ventana, 60 sintonías en 70–78 ms. **Zoom y desplazamiento** (14/12/2026), con dos lupas y dos flechas sobre el espectro (la rueda del
  ratón resultó incontrolable y se quitó; los − + ◀ ▶ del módulo y las teclas + − ← → hacen lo mismo): las lupas acercan
  y alejan ×2 alrededor del centro, en anchos enteros de 20 MHz (de 30 a 1), y las flechas saltan media ventana (lo que estaba al borde queda en el centro). Los clics seguidos se juntan en un solo rearranque (se pide 350 ms después del último). Arrastrar sobre el espectro acerca ese trozo («todo» vuelve al rango completo); el clic en una señal da la ficha de siempre, con «Escuchar en …» y «Acercar
  aquí». Trazas, de cada navegador (localStorage): la actual, la media de los últimos envíos (en potencia) y el máximo
  retenido. Resolución de 2,5 MHz a 4,9 kHz por bin; si el rango daría más de 65 536 bins, la más fina que quepa. El
  módulo «Bandas a la vista» resume cada banda conocida del rango (máximo, cuánto destaca de la mediana, qué parte
  ocupa) y la acerca con un clic. Sin grabaciones: con una abierta, el barrido da un error y pide el HackRF. Cambiar el
  rango rearranca el HackRF (el firmware no cambia de rango en marcha); la resolución, no.
- **Pestaña «Cadena»**, la última de cada modo: el procesado como diagrama de bloques
  **en vertical** (el ancho es limitado), con la fs de cada etapa, los diezmados y los coeficientes, y las ramas sangradas
  con el bloque del que salen; al pulsar un bloque, a su derecha la explicación detallada con sus fórmulas (y, si es un
  filtro diezmador, su respuesta de 0 a fs/2 con la banda útil en verde, lo que se pliega sobre la transición en naranja y
  lo que se pliega sobre la banda útil en rojo) y más a la derecha su panel, a dos columnas.
- **Fórmulas** (`web/formulas.js`): en los textos, LaTeX entre `$…$` (en línea) o `$$…$$` (aparte), que la página pasa a
  MathML y Firefox dibuja sin bajar nada de fuera. Sólo un subconjunto (lo dice la cabecera del fichero): una orden que
  no conozca sale como texto, así que una fórmula nueva se mira en la página. **Romper**, en los propios bloques: bits del
  ADC (8 a 1), sin antialias y con ½, ¼ u ⅛ de los coeficientes en cada diezmado, y diezmar de más el canal (÷2, ÷4, ÷8).
  Lo roto es común a todos los navegadores, vive en memoria y vuelve a lo normal al cambiar de modo; «reparar todo» lo
  deshace. Los textos y la disposición de cada cadena, en `web/cadena.js`.
- Opciones: `--puerto N` (8019), `--datos DIR` (`datos/` junto al ejecutable), `--fichero f.cs8` (empezar
  con una grabación en vez del HackRF).

- **Explicaciones al pasar el ratón**, escritas para estudiantes: los textos están en `web/ayudas.js`, como
  `clave: [título, texto]`. En la página, un elemento lleva `data-ayuda="clave"`; en los lienzos, cada panel
  registra al dibujarse sus zonas con `zona()` o `zonaR()`, y `medida()` registra sola la suya como
  «módulo/etiqueta» (si el módulo no tiene texto propio, se usa el de la etiqueta sola). Una medida o un control
  nuevo, con su texto en `ayudas.js`; si falta, no sale nada.

## Compilar y probar

- `make`. g++ 15 con `-std=gnu++23` por `#embed`: la web (`web/`, también `ayudas.js`) va dentro del binario, así que tras
  tocarla hay que recompilar. FFTW y libhackrf, de apt.
- **Regresión contra la app de Mac**, con la grabación de `pruebas/` (10 s a 16 Msps, centro 96,0 MHz,
  13/12/2026) y la salida de la app de Mac con esa misma grabación:
  `./sintonia --analiza pruebas/ref-16M-96.0.cs8 --fs 16000000 --fc 96000000 --f 92000000 --banda > /tmp/l.txt`
  y `diff <(grep -v -E 's de señal|^Banco:' pruebas/ref-16M-96.0-mac.txt) <(grep -v -E 's de señal|^Banco:' /tmp/l.txt)`.
  El 13/12/2026: 37 de 43 líneas idénticas y las otras 6 en la última cifra (jitter ±0,1°, fase 0,1°,
  IRR 0,1 dB, el piloto de una emisora sin enganchar 0,009 Hz), salvo el Δf del primer segundo, aún sin
  converger (867 frente a 849 Hz); desde t = 2 s, igual.
- **Robustez**: `./sintonia --escalon`, `--escalon 30 --rafaga 1` y `--escalon 20 --nan`: todo 0 y L ≈ −6,9 dB.
- **WebSocket sin navegador**: `python3 -I pruebas/prueba_ws.py 8019` con el servidor en marcha (pasa a FM, cuenta
  mensajes y caudal, pide audio y sintoniza 99,5 MHz; con un segundo argumento, los bytes de cada módulo).
- **Modos y módulos sin navegador**: `python3 -I pruebas/prueba_modulos.py PUERTO F_AM [TONO]`: pasa a AM, sintoniza,
  mide el tono del audio (Goertzel) con envolvente y síncrono, prueba el silenciador y vuelve a FM pidiendo sólo dos
  módulos. Sin antena, con la grabación de `pruebas/genera_am.cpp` (portadora en 123 MHz + 1,7 kHz, 60 % con 1 kHz,
  C/N teórica de 43,4 dB): el 13/12/2026 midió Δf +1700,0 Hz, C/N 43,7 dB, m 61 % y el tono 38 dB sobre el resto.
- **FM estrecha y escáner sin antena**: la grabación de `pruebas/genera_nfm.cpp` (PMR 3 y PMR 8 hablando por turnos,
  1 kHz y 600 Hz, subtonos 88,5 y 123,0 Hz a 350 Hz, todo +1,5 kHz) y
  `python3 -I pruebas/prueba_escaner.py PUERTO nfm 446031250 "PMR446 (FM estrecha)" 12`, que sintoniza, da el resumen y
  escanea contando cada cambio. El 13/12/2026: Δf +1499,7 Hz, desviación de pico 1878 Hz, subtonos 88,5 Hz (347 Hz)
  y 123,0 Hz (326 Hz), quieting 53 dB y, dentro de una ráfaga, el tono 1 kHz con todo lo demás por debajo de −57 dB
  (el subtono, de −60). Con el HackRF vale igual con `am`/`nfm`, una frecuencia y una lista de serie.
- **ADS-B sin antena ni interfaz**:
  - `./sintonia --modos HEX …` decodifica mensajes sueltos (acepta respuestas a radar de cualquier dirección). Con los
    ejemplos clásicos (`8D4840D6202CC371C32CE0576098` «KLM1023»; el par `8D40621D58C382D690C8AC2863A7` y
    `8D40621D58C386435CC412692AD6`, que da 52,2658 en el impar; `8D485020994409940838175B284F`, 159 kt y 182,9°;
    `8DA05F219B06B6AF189400CBC33F`, TAS 375 kt; los Comm-B `A000029C85E42F313000007047D3` 4,0,
    `A000139381951536E024D4CCF6B5` 5,0 y `A00004128F39F91A7E27C46ADC21` 6,0) da los valores publicados.
  - `pruebas/genera_adsb.cpp` fabrica una grabación con cuatro aviones inventados cerca de Madrid (uno con un bit cambiado
    en uno de cada siete DF17, uno débil, uno sin ADS-B y uno en tierra en Barajas) y 300 trenes de pulsos de basura por
    segundo: `g++ -O2 -std=c++20 -o /tmp/genera_adsb pruebas/genera_adsb.cpp && /tmp/genera_adsb /tmp/adsb8 8000000 20`
    (fs y segundos; un 4.º argumento escala las amplitudes y un 5.º, `solo`, deja sólo el débil sin basura). Después,
    `./sintonia --adsb /tmp/adsb8.cs8 --receptor 40.4,-3.7 [--mensajes] [--umbral dB]`. El 14/12/2026: los cuatro aviones,
    los 8 errores corregidos, el de tierra con posición y Comm-B 2,0, 4,0, 5,0 y 6,0. Sin `--receptor`, la primera
    posición en vuelo sale global y el de tierra no tiene posición.
  - Sensibilidad (sólo el débil, 66 mensajes): con S/R media de 7,5 dB salen 31; de 8,8 dB, 60; de 11 dB, todos. Bajar el
    umbral a 4 dB apenas gana y multiplica por veinte los candidatos. Funciona de 2,4 a 20 Msps (1,2 a 5 muestras por
    chip); la grabación sintética pone el mismo ruido por muestra a cualquier fs, así que no compara tasas.
  - Con el servidor en marcha: `python3 -I pruebas/prueba_adsb.py PUERTO [SEGUNDOS] [LAT,LON]` (pasa a ADS-B, da o quita
    la posición del receptor y resume aviones, mensajes por paridad, pulsos y caudal por módulo); y en el Mac,
    `RECEPTOR=40.4,-3.7 node captura_adsb.mjs http://localhost:PUERTO/ DIR` (las cuatro vistas, el mapa de OpenStreetMap
    y el diálogo del receptor; la posición va al perfil temporal de Firefox). Con una grabación, `--fichero`.
- **Máximo retenido del barrido y ganancia**: `python3 -I pruebas/prueba_maximo.py PUERTO` calcula las trazas como el
  navegador, con la ganancia quieta y tras 3 s de ganancia alta (LNA 32, VGA 30) y vuelta al automático, y da la mediana
  de (máximo − media) por zonas. El 14/12/2026, antes del arreglo: 0,8–1,1 dB con la ganancia quieta y 13–25 dB después
  de la subida, que se quedaban (los dBFS dependen de la ganancia, y la saturación deja intermodulación). Con el arreglo
  (el servidor tira la pasada que mezcla dos ganancias, lo acumulado del envío y, con la automática, las pasadas que
  saturan; el navegador pone el máximo y la media a cero con otra ganancia): 0,8–1,2 dB en los dos casos.
- **Barrido sin navegador**: `python3 -I pruebas/prueba_barrido.py PUERTO DESDE HASTA N SEGUNDOS [PICOS]` (pasa a
  barrido con ese rango en MHz y N puntos de FFT, resume pasadas y caudal y, con PICOS, lista las rayas que más destacan
  de la mediana en la media de lo recibido). Así se comprobó el 14/12/2026 que las frecuencias caen en su sitio: de 80 a
  120 MHz con bins de 19,5 kHz, las emisoras de FM que decodifica el modo FM (90,7, 92,0, 93,9, 95,4, 99,5, 103,4 MHz…)
  salen a menos de un bin. En el Mac, `node captura_barrido.mjs http://localhost:PUERTO/ DIR` saca el rango completo,
  80–120 MHz y la ficha de una emisora, y deja el rango completo y el modo como estaban.
- **Cadena y roturas**: en el Mac, `node captura_cadena.mjs http://localhost:PUERTO/ DIR` saca la pestaña «Cadena» de
  cada modo y en FM rompe cada cosa midiendo piloto, RDS y MER (y en AM, la C/N con ÷8), con una captura de cada rotura;
  al acabar repara. El 14/12/2026, en 92,0 MHz: normal, MER 13,2 dB y RDS con BLER 0; 2 bits, MER 2,3 dB y el RDS aún
  sincronizado; ⅛ de coeficientes en el diezmado 1, el rechazo de lo que se pliega baja de 68,6 a 5,8 dB y se pierde el
  RDS; sin antialias en el diezmado 1, MER −5,0 dB y sin RDS; diezmar de más ÷2, MER 1,3 dB (el RDS, a 57 kHz, aún cabe
  bajo los 61,5 kHz de la nueva Nyquist); ÷4, sin RDS. AM con ÷8: C/N de 11,9 a 8,5 dB. Reparada, todo como al principio.
- **Contornos del mapa**: `web/mapa.js` lo genera `herramientas/prepara_mapa.py` desde los GeoJSON de Natural Earth
  (`github.com/nvkelso/natural-earth-vector`, carpeta `geojson/`): costa, fronteras, provincias de España y Portugal,
  aeropuertos y ciudades de más de 100 000 habitantes, recortados a la península y simplificados (103 KB).
- **Buscar portadoras**: `python3 -I pruebas/picos.py PUERTO FS F` (en AM, las rayas que destacan 10 dB del suelo).
- **Pruebas con el servidor aparte**: otro puerto y otro `--datos` (`./sintonia --puerto 8021 --datos /tmp/x`), para
  no tocar los ajustes; el HackRF, sólo si no lo tiene la Sintonía en uso.
- **Ver la página**: `pruebas/captura.mjs` se lanza en el Mac (`node captura.mjs http://localhost:8019/ DIR`),
  con Firefox sin ventana por WebDriver BiDi: las dos vistas de la FM, la AM y la AM editando módulos, y deja el
  modo como estaba; con `AUDIO=1` mide también el audio del navegador.

## Datos (`datos/`)

`bitacora.log` (eventos y un parte por segundo del hilo A, distinto en FM y en AM, y cada 10 s en ADS-B y en el barrido; la de la ejecución anterior, en
`bitacora-anterior.log`), `ajustes.json` (el modo; fs y frecuencia de cada modo, con prefijo `am`, `nfm` o `adsb`, y las ganancias, también con
`barrido`; el umbral del ADS-B; el rango y la resolución pedida del barrido, `barridoDesde`, `barridoHasta` y `barridoN`; los ajustes de la AM y la NFM, la lista del escáner de cada
modo y el error de reloj, `amPpm`), `listas.json` (las listas propias del escáner, `{"nombre": "texto"}`) y `grabaciones/` («Grabar IQ»:
`.cs8` int8 IQ entrelazado como `hackrf_transfer`, y un `.json` con `fs` y `fc`; se abren desde el menú de
la fuente). A 16 Msps una grabación ocupa 32 MB/s.

## Arquitectura

```
libhackrf (hilo USB) ─▶ anillos A y B (64 MB) ◀─ FuenteFichero (al ritmo real, en bucle)
 hilo A «emisora»: EtapaBanda → Canalizador → CadenaEmisora → audio, espectro e instantáneas (30 Hz)
 hilo B «banda»:   EtapaBanda → BancoPolifasico → MonitorEmisora × N (en paralelo, Reparto de 3 hilos)
 hilo de la web:   epoll (HTTP, WebSocket, eventfd de la cola, timerfd de los 15 s, signalfd)
```

En AM y NFM el hilo B no hace nada (no hay banco ni monitores) y el hilo A lleva `EtapaBanda → CanalizadorFino →
CadenaAM` o `CadenaNFM`; el escáner corre también en el hilo A, con cada espectro de banda ancha. En ADS-B, el hilo A lleva
`EtapaBanda → CadenaADSB` (sin canalizador: el HackRF va centrado en 1090 MHz) y el hilo B tampoco hace nada. En el
barrido, el hilo A es otro bucle, `bucleBarrido`: lee bloques de 16 384 bytes y se los da a `CadenaBarrido`; el B no hace
nada.

**`src/dsp`, la biblioteca común** (con `-Isrc/dsp`, los `#include` no llevan ruta): `util` (buffers, seno por tabla,
atan2), `filtros` (diseño de FIR con Kaiser, decimadores), `espectro` (Welch y `EspectroDeslizante` para flujos),
`visual.h` (densidades), `cma`, `polifasico`, `nco` (NCO y `MezcladorTabla`), `canalizador` (`CanalizadorFino`: de la
tasa del HackRF a ~48 kHz con ±16 kHz limpios), `pll` (`PLLPortadora`, segundo orden con Bn y ζ), `detectores`
(discriminador polar con su desviación nominal, envolvente, `NormalizadorAM` y `Silenciador`), `Biquad` (en
`filtros`, los diseños de Bristow-Johnson), `goertzel` (`BancoGoertzel`), `crc` (CRC bit a bit con cualquier generador y
corrección de un bit por síndrome) y `pulsos` (`EnergiaAcumulada`: la energía entre instantes con decimales, para
integrar chips que no duran un número entero de muestras), `submuestreo` (diezmar de más, para romper a propósito) y, en
`filtros`, `DisenoPasoBajo` (un Kaiser que recuerda su diseño para poder quitarlo o acortarlo). Cada cabecera explica su bloque con su fórmula.
Lo propio de un modo se queda en él: el PLL del piloto, el estéreo y el RDS en la FM.

Cada fichero de la FM es el de Swift del mismo nombre (los genéricos, ahora en `dsp/`): `filtros`, `espectro`,
`banda`, `polifasico`, `fm`, `cma`, `rds`, `rdsdatos`, `cadenas`, `descubrimiento.h`, `receptor` (Receptor.swift y
las órdenes de Control.swift), `radio` (HackRF.swift), `anillo.h`, `analisis.cpp` (Analisis y Escalon); el
discriminador pasó de `fm` a `dsp/detectores`. Sin equivalente en Swift: `web` (servidor), `json.h`, `pool.h` (el
`concurrentPerform`), `am`, `nfm`, `escaner` y lo nuevo de `dsp`. Lo que cambia respecto a Swift:

- vDSP → bucles con `#pragma omp simd` (sólo `-fopenmp-simd`, sin hilos de OpenMP); DFT, de FFTW. El banco
  admite cualquier M par (con vDSP, sólo {1,3,5,15}·2ⁿ), así que hay 8, 10, 12,8 y 20 Msps.
- `vvatan2f` → `atan2r` (polinomio de Abramowitz y Stegun 4.4.49, error < 4e-8 rad).
- Las densidades (constelaciones, ojo, goniómetro) salen como intensidades 0–255 y el navegador aplica la
  paleta; las cascadas se pintan en el navegador.

### La cadena AM (`am.h`, que lo explica entero)

El filtro del canal va detrás del PLL y no en el canalizador, porque el error del reloj del HackRF (unos 14 ppm)
mueve la portadora kHz a 100 MHz. Adquisición: sin enganche, cada 0,3 s el lazo salta a la raya más alta a ±10 kHz
si destaca 15 dB de la mediana; enganchado más de 1 s, el desvío alimenta el error de reloj aprendido, que coloca el
lazo al sintonizar otra emisora. C/N = A² / 2·E[Im{yf}²]. El detector síncrono sólo actúa con el PLL enganchado.
Centro del HackRF: la emisora a fs/4 (lejos de la continua y de su imagen); por debajo de 1 MHz de centro, al otro lado.

### La cadena NFM (`nfm.h`) y el escáner (`escaner.h`), que lo explican enteros

- NFM: NCO a la portadora esperada (error de reloj y AFC) → filtro del canal → discriminador → ruido por encima de
  6 kHz (silenciador, decide cada 20 ms), CTCSS (paso bajo 300 Hz, ↓40, banco de Goertzel de 52 subtonos con 1 s de
  bloque) y voz (paso alto 300 Hz Butterworth de 6.º orden, paso bajo 3 kHz, desénfasis desde 300 Hz).
- **Mezclador multicanal NFM (`MezcladorNFM` en `nfm.h`, 27/12/2026)**: cuando se activan varios canales a la vez en
  `nfm.canales` (dentro de la ventana del HackRF), un `BancoPolifasico` a 100 kHz (`fsCanal = 200 kHz`) extrae en
  O(1) todas las subbandas necesarias en paralelo (con `reparto_`), y cada canal activo baja ↓4 a 50 kHz con NCO
  fino y su `CadenaNFM` ligera (mismo discriminador, AFC y silenciador propio, sin espectros ni Goertzel), con los
  decimadores prellenados a la misma fase para producir cuentas exactas por bloque. Los canales abiertos se suman en
  mono con ganancia suave $1/\sqrt{N}$ (rampa de 10 ms). Con un solo canal activo que coincide con el enfocado corre
  directamente `canalFino_` + `cadenaNFM_` sin sobrecoste; las sondas quedan sólo para AM.
- Escáner: los canales de la lista que caen en la ventana (±0,33·fs, sin los ±25 kHz de la continua) se miran en
  cada espectro de banda ancha; un canal está activo si su máximo destaca de la mediana en el umbral (histéresis de
  3 dB), y para saltar a él tiene que estarlo en dos espectros seguidos. Se queda 2,5 s tras callar, salvo que tras
  1 s hable otro. Si la lista no cabe en una ventana, se reparte en varias y pasa a la siguiente tras 1,5 s sin nada.
- **Exclusiones automáticas** (todas en la bitácora, salvo la de tiempo): una portadora sin modulación (mediana del
  audio entre los 2 y los 7 s de llegar por debajo de −30 dB: las espurias del HackRF); en NFM, lo que no abre el
  silenciador en 2,5 s; y lo activo sin pausa más de 30 s en AM (un ATIS) o 120 s en NFM.
- **Error de reloj** (uno para la AM y la NFM, `amPpm`): lo fija el consenso de la banda FM cuando su dispersión baja
  de 3 ppm; la AM y la NFM sólo lo afinan con portadoras dentro de ±150 Hz de lo esperado. En aviación hay portadoras
  desplazadas kHz a propósito, y una espuria lo llevaba a 0 (pasó en las pruebas: de −14,00 a +0,11 ppm).

### La cadena ADS-B (`adsb.h`) y la decodificación (`modos.h`), que lo explican enteras

- Señal: por encima de 8 Msps, paso bajo de ±2 MHz y ↓d a 6–10 Msps; |y|² y energía acumulada. Compuerta: los centros de
  los cuatro pulsos del preámbulo, por encima del ruido en el umbral; alineación fina en octavos de chip; preámbulo si cada
  pulso dobla a sus vecinos, la media triplica la de los chips callados y supera al ruido en el umbral. Bits: la energía
  de las dos mitades de cada µs. Ruido: la energía media por muestra con cada muestra recortada a 10 veces el valor actual.
- Paridad: DF17/18 con síndrome 0, o con un bit corregido (fuera del DF) si el avión ya se conoce; DF11 con síndrome 0 da de
  alta al avión, y con un interrogador (síndrome < 128) sólo si ya se conoce; DF0/4/5/16/20/21, si el síndrome es la
  dirección de un avión conocido con algún mensaje limpio. Un avión se olvida tras 60 s callado.
- Comm-B: se prueban 2,0, 1,0, 3,0, 4,0, 5,0 y 6,0 (bits de estado, reservados a 0 y rangos físicos) y se puntúan con lo que
  dice el ADS-B del avión (velocidad y derrota en 5,0; rumbo, y el Mach que da la atmósfera tipo con la IAS y la altitud,
  en 6,0). Gana el de más puntos; un empate es «ambiguo» y no se usa.
- CPR: primero local con la posición anterior del avión (si el salto es creíble: 1000 kt en vuelo, 100 en tierra); si no,
  global con un par y un impar de menos de 10 s (25 en tierra, que necesita además una referencia para el cuadrante); si
  no, local con el receptor (a menos de 300 km en vuelo, 40 en tierra).

### El barrido (`barrido.h`, que lo explica entero)

- Cada bloque del firmware lleva delante 0x7F 0x7F y la frecuencia F (u64 LE); el oscilador está en F + 7,5 MHz y se
  aprovechan F…F + 5 y F + 10…F + 15 MHz (fuera la continua del centro y los bordes del filtro antialias). En modo
  intercalado, dos sintonías por paso de 20 MHz (F y F + 5) cubren el paso entero. Una pasada empieza cuando llega la F
  del principio del rango.
- Del bloque se toman las muestras desde la 1024 y se promedian todas las tramas de N que quepan (Welch, Blackman-Harris,
  dBFS como el espectro de los otros modos): con N pequeño, mucha menos varianza que `hackrf_sweep`, que usa una trama.
- Se publica como mucho cada 0,1 s: con un rango estrecho una pasada dura milisegundos. Cada envío lleva la media en
  potencia y el máximo de las pasadas desde el anterior, así que el máximo retenido no pierde ninguna. La duración de la
  pasada es la media en ese envío: los bloques llegan a ráfagas (16 por transferencia USB), y entre dos pasadas seguidas
  el reloj mediría el procesado.
- La ganancia automática es la de los otros modos, cada 0,6 s, con el pico del ADC de todas las pasadas de ese tiempo.

### Protocolo del WebSocket (`/ws`)

- `GET /sonda` contesta «ok»: la página la usa para saber si el servidor está antes de abrir el WebSocket.
- Servidor → navegador, texto: `{"t":"estado",…}` (4 Hz y tras cada orden; con `banda`, la de la emisora, y `bandas`,
  las que se ven: `{n, d, h, m}`, nombre, desde, hasta en Hz y modo; `fsRecomendada`, la del modo; y `barrido`, `{desde, hasta,
  n, nPedido, binHz, puntos}`, el rango en MHz, la resolución usada y la pedida y las que hay; y `rotura`, `{bits, aa1, aa2,
  corto1, corto2, demas, rota}`) y `{"t":"grabaciones","lista":[…]}`.
- Servidor → navegador, binario; el byte 0 es el tipo:
  - 1, audio: 3 bytes de relleno, f32 fs del audio, int16 L/R entrelazados (ya con la ganancia de 0,6).
  - 2, espectro: relleno, u32 n, f64 fc, f64 fs, f32 mín y máx de la cascada, int16 rf[n] y rfSuave[n] (dB×100). En el
    barrido, fc es el centro del rango y fs su ancho (el bin k está en fc − fs/2 + k·fs/n), y las dos series son la media
    en potencia y el máximo de las pasadas desde el envío anterior.
  - 5, módulo: relleno, u16 largo del id, u32 largo del JSON, id (`fm.canal`…), JSON de escalares (sólo en los
    `*.resumen`; en el resto, `{}`), alineado a 4, y bloques de cabecera `u8 id, u8 tipo (0 f32, 1 u8 con los ceros
    en tiradas, 2 u8), u16 ancho, u16 alto, u16 0, u32 bytes` con los datos alineados a 4. Módulos de la FM:
    `fm.resumen` (escalares), `fm.canal` (1, 2, 10–13), `fm.mpx` (14, 15), `fm.piloto` (16–18), `fm.relojes` (6),
    `fm.costas` (3, 4, 21), `fm.gardner` (5, 19, 20), `fm.bloques` (22). De la AM: `am.resumen`, `am.canal` (40,
    espectro del canal), `am.portadora` (41 constelación, 42 error de fase), `am.audio` (43 espectro del audio),
    `am.deriva` (44 desvío y 45 nivel, 30 s). De la NFM: `nfm.resumen`, `nfm.canal` (50), `nfm.discriminador` (51,
    espectro de la salida del discriminador), `nfm.subtono` (52, los 52 subtonos en dB) y `nfm.deriva` (53 desvío,
    54 quieting). Del ADS-B, con JSON propio además del resumen: `adsb.resumen` (escalares, cada 0,25 s),
    `adsb.aviones` (`{t, aviones: […]}`, cada 0,5 s; cada avión con lo que se sabe y sus dos últimas CPR, `cprPar` e
    `cprImpar` = [YZ, XZ, edad, en tierra]), `adsb.mensajes` (`{lista: […]}` con su número `n`: los nuevos cada 0,25 s
    y los 80 últimos cada 5 s; el navegador quita los repetidos), `adsb.pulsos` (el JSON del mensaje capturado, con sus
    bits, CRC, paridad recibida y síndrome, y los bloques 60, |y|² desde dos chips antes del preámbulo, y 61, la
    confianza de cada bit) y `cadena` (una vez por segundo: por cada bloque con números, sus tasas, su diezmado, sus coeficientes y, en los
    filtros diezmadores, `paso`, `rechazo` sobre la banda útil y `resp`, la respuesta en dB de 0 a fe/2), `barrido.resumen` (con cada envío: rango, n, binHz, bins, pasadas, `enEnvio`,
    `duracion` por pasada, sintonías, bloques malos, pico del ADC y recorte) y
    `adsb.trafico` (cada segundo: 62–67, mensajes por segundo de preámbulos, DF17/18, DF11,
    DF0/4/5/16, DF20/21 y malos en 60 s; 68, el histograma de niveles). El escáner no tiene módulo del servidor: va en el
    estado (`escaner.ahora`). Las sondas también: `sondas {activo, marcas, ahora: {activos, enVentana, actual}}`,
    frecuencias en Hz y niveles en dB sobre la mediana. Los ids de bloque son
    únicos entre modos. Ids de la FM: 1–6 densidades (IQ antes y después del CMA, constelación antes y después del
    Costas, ojo, goniómetro), 10 |w| del CMA, 11 canal estimado, 12–13 coste del CMA, 14 MPX suavizado,
    15 filas nuevas de la cascada del MPX, 16–17 fasor del piloto, 18 error de fase, 19 detector de
    Gardner, 20 periodo de chip (ppm), 21 fase del Costas, 22 bits recientes.
- Navegador → servidor, objetos JSON planos con `c`: `modo {v: "fm"|"am"|"nfm"|"adsb"|"barrido", f?}` (con `f`, el modo
  entra sintonizado ahí), `barridoRango {desde, hasta}` (MHz; se ajusta a 1–6001 y a pasos de 20 MHz) y `barridoPuntos {v}`
  (N de la FFT), `romper {clave, v}` (claves `bits` 8–1, `aa1`/`aa2` sí o no, `corto1`/`corto2` 1, 2, 4 u 8,
  `demas` 1, 2, 4 u 8, y `reparar`), `adsbReceptor {lat, lon}` (sin
  ellos, sin receptor; no contesta), `adsbUmbral`, `modulos {v: "id,id,…"}` (de cada
  navegador; separados por comas porque el lector de JSON sólo lee objetos planos), `amAncho`, `amSincrono`,
  `amSilenciador {v|null}`, `amBn`, `amPaso`, `nfmAncho`, `nfmSilenciador {v|null}`, `nfmDesenfasis`, `nfmPaso`,
  `banda {id}` (salta a esa banda del modo y centra el waterfall), `canalActivo {i, v?}` (activa/desactiva ese canal
  de la banda NFM en la escucha paralela), `canalesTodos {v}` (`true` activa todos los visibles; `false` silencia),
  `canalEnfocar {i}` (enfoca el canal en los paneles técnicos o cambia a él si sólo hay uno activo),
  `sonda {f}` (sólo AM: añade o quita esa frecuencia, Hz), `vigilar {v}` (sólo AM),
  `escaner {v}`, `escanerLista {nombre}`, `escanerUmbral`, `escanerExcluir`, `escanerReadmitir`, `lista {nombre}`
  (contesta `{"t":"lista",…}` con su texto), `listaGuardar {nombre, texto}`, `listaBorrar {nombre}`, `hackrf`, `abrir {nombre}`, `parar`, `fs {v}`,
  `sintonizar {f}`, `paso {v}`, `mover {centro}`, `centrar`, `ganancias {lna, vga, amp}`, `auto {v}`, los conmutadores
  `cma costas gardner adaptado piloto desenfasis mono iq bandaActiva {v}`, `ancho {v}`, `ruido {v|null}`,
  `bn {v}`, `grabar`, `grabaciones` y `audio {v}` (éste, de cada navegador).

### Medidas (13/12/2026, 16 Msps)

- `--analiza` con la grabación de referencia: ×2,9 el tiempo real; cadena de la emisora 14 %, banco 13 %,
  24 monitores 5 % (la app de Mac, en el Mac: ×1,4; 38, 21 y 10 %).
- En vivo: hilo A entre el 25 y el 58 % de un núcleo, hilo B entre el 47 y el 74 %; ninguna muestra
  perdida ni desbordamiento USB.
- Caudal a cada navegador: instantáneas de la emisora 1,8–2,1 MB/s (~85 KB cada una, la mitad en
  densidades: el ojo solo, 22 KB), espectro 350 KB/s, audio 194 KB/s, estado ~30 KB/s.
- Audio en Firefox: 49 231 Hz remuestreados a 48 kHz con el anillo en 200–270 ms (objetivo 250); 13 s sin huecos.

- AM (13/12/2026): a 8 Msps el hilo A al 25 % de un núcleo y a 20 Msps al 38 % (la primera etapa del
  canalizador, 415 coeficientes a ~240 kHz). En vivo, la portadora de 113,400 MHz (banda de los VOR) engancha con
  C/N de 13 a 16 dB con el dipolo y da −14,0 ppm de reloj; la FM, a la vez, −10,0 ppm de consenso de sus portadoras.
  En onda media, con el dipolo, nada: sólo la fuga de la continua y espurias.
- Escáner en vivo (13/12/2026, 20 Msps, dipolo): la banda de aviación cabe en dos ventanas (centros 125,6 y
  138,8 MHz). Excluyó la espuria de 120,000 MHz a los 7 s (mediana −33 dB) y siguió por los canales con actividad;
  en 2 m, a medianoche, sólo portadoras que no abren el silenciador. El consenso de la FM dio −11,67 ± 0,29 ppm.
- Una línea de `--analiza` (el piloto de una emisora mono, en la última cifra) cambia entre dos ejecuciones del
  mismo binario: viene del reparto entre hilos, no de un cambio de código.

- ADS-B (14/12/2026): sin interfaz, 20 s de la grabación sintética a 20 Msps en 3,5 s (el 18 % de un núcleo). En vivo con
  el servidor a 8 Msps y el dipolo sin ajustar a 1090 MHz, de día: 23 aviones (21 con posición) en 40 s, unos 150
  mensajes aceptados por segundo, el hilo A entre el 45 y el 49 % de un núcleo, ningún desbordamiento USB ni muestra
  perdida. Caudal a un navegador con todos los módulos: unos 60 KB/s (mensajes 35, aviones 14).

- NFM multicanal (27/12/2026, grabación sintética): a 8 Msps con los 16 canales PMR446 activos a la vez (3 hablando
  a la vez en 700, 1000 y 1500 Hz y 13 callados), los 13 callados quedan silenciados, los 3 tonos salen en mono con
  ~80 dB de SNR y normalización 1/√3, con el hilo A al 46 %. A 16 Msps con los 19 canales de 70 cm activos a la vez,
  hilo A entre el 50 y el 62 % de un núcleo, 0 muestras perdidas.

- C4FM / YSF (27/12/2026, `src/ysf.h/.cpp` y `src/mbe/` ISC): decodificador automático (AMS) integrado en `CadenaNFM`
  y `MezcladorNFM` (4-FSK a 4800 Bd con RRC α=0,2, muestreo fraccionario Catmull-Rom, Viterbi K=5, Golay(24,12),
  CRC-16, PN9 y síntesis MBE AMBE+2/IMBE a 8 kHz remuestreada a `fs`), con pestaña `C4FM` (`ysf.ojo`, `ysf.tramas`,
  `ysf.vocoder`), insignia clicable en la barra, etiqueta por canal y rama desplegable de 5 bloques en `Cadena`.
  Probado sobre la grabación real de R5 (`205337.cs8`, `V/D-2`): 59/59 tramas OK, r = 0,9998,
  MER 27,7 dB, 0 errores de voz, hilo A al 18,5 % en monocanal y 41,6 % con los 12 canales de 2 m activos; 0 falsos
  disparos sobre FM analógica (`202239.cs8`, R1).

- Barrido (14/12/2026, dipolo, con el servidor de prueba): de 1 a 6001 MHz, 600 sintonías en 0,73–0,75 s (8,0–8,2 GHz/s),
  ningún bloque malo ni desbordamiento USB; el hilo A al 13 % de un núcleo con bins de 156 kHz y al 27 % de 80 a 120 MHz
  con bins de 4,9 kHz. De 80 a 120 MHz, 4 sintonías en 4,4–5,3 ms; de 400 a 480 MHz, 8 en 9,2–10,7 ms. Caudal a un
  navegador: 53 KB/s con todo el rango y bins de 625 kHz, unos 80 KB/s de 80 a 120 MHz con 19,5 kHz y 608 KB/s de 400 a
  480 MHz con 4,9 kHz (16 384 bins, diez envíos por segundo). Con el dipolo se ven la FM, la aviación, la marina, LTE 800,
  GSM y LTE 900, LTE 1800 y el WiFi de 2,4 GHz; la onda media sale «ocupada», pero es la fuga del propio HackRF.

## Trampas

- **En 2 m el dipolo recoge la interferencia de los aparatos de alrededor** (medido el 14/12/2026 con
  `pruebas/espectro_cs8.cpp`, 8 Msps en 145 MHz, LNA 32, VGA 30, amplificador): un peine de portadoras de 1–4 kHz cada
  ~61 kHz y jorobas de 45–65 kHz cada 2,457 MHz (142,495, 144,95, 147,41), continuas, en las mismas frecuencias al mover
  el centro. Sin el dipolo, el suelo baja 10,8 dB y de 82 rayas quedan 3: entran por la antena. La portadora de
  144,000 MHz (y otra en 96,000) sigue sin antena, 13 dB más baja: es en parte del HackRF o del USB. El escáner se
  paraba en ellas y no abría el silenciador (quieting de 0–3 dB): no es un fallo de la NFM. Origen sin localizar (cerca
  hay cargadores, un portátil, tableta, móviles, ratón y teclado USB). Compilar y usar:
  `g++ -O2 -o /tmp/espectro pruebas/espectro_cs8.cpp -lfftw3f`, grabar con
  `hackrf_transfer -r /tmp/x.cs8 -f 145000000 -s 8000000 -l 32 -g 30 -a 1 -n 40000000` (con Sintonía sin navegador) y
  `/tmp/espectro /tmp/x.cs8 145000000 8000000`, que da el suelo y las rayas 8 dB por encima (media, máximo y
  ocupación en bloques de 20 ms).

- **Los guiones de `web/` comparten el ámbito global**: un `const` de nivel superior con el mismo nombre en dos ficheros
  («redeclaration of const») hace que el segundo no cargue entero, sin más aviso que la consola. Pasó con `mapa` (el de
  ADS-B en `adsb.js` y el del barrido): el del barrido se llama `mapaB`. Un nombre nuevo de nivel superior, buscado antes
  en los demás guiones.

- **Firefox retrasa cada vez más los WebSocket hacia un servidor con el que han fallado** (hasta 60 s, aunque el servidor
  ya haya vuelto). Con Sintonía parada y la pestaña abierta, la página reintentaba y, al relanzarla, tardaba casi un minuto
  en conectar. Por eso `conectar()` pregunta antes a `/sonda` con un fetch (que no cuenta para ese retraso) cada segundo,
  y sólo abre el WebSocket cuando el servidor contesta. Mientras, el panel del espectro dice desde cuándo no contesta.
  Lo mide `pruebas/reconexion.mjs` (en el Mac: `node reconexion.mjs SEGUNDOS DIR GRABACION`). El 14/12/2026, con 420 s
  de parada: sin la sonda, los intentos de la página pasaron de cada 10 s a cada 60 s y reconectó 8,1 s después de
  relanzar (lo que quedara de ese minuto; en un arranque real, 54 s); con la sonda, ningún WebSocket durante la parada y
  reconectó 0,6 s después de relanzar.
- **`web/adsb.js` se carga antes que `app.js`**: en su nivel superior no puede usar nada de éste (la paleta `C`, `F`,
  `sucio`…), que aún está en la zona muerta del `const`. Si lo hace, el guion se corta ahí y lo que va detrás queda sin
  definir («can't access lexical declaration … before initialization»). Dentro de las funciones, sí.
- La cabecera `Content-Security-Policy` de `web.cpp` sólo deja imágenes propias y de `https://tile.openstreetmap.org`:
  otro servidor de teselas tiene que entrar ahí.
- `#embed` en un `char` con signo falla («narrowing conversion») con los bytes UTF-8: los arrays son `unsigned char`.
- La cabecera propia no puede llamarse `hackrf.h` (taparía la de libhackrf): es `radio.h`.
- AudioWorklet exige contexto seguro (HTTPS o localhost) y la página va por HTTP: el audio usa
  ScriptProcessorNode (bloques de 4096) y remuestrea en JavaScript, con ±500 ppm como mucho para absorber
  la deriva entre el reloj del HackRF y el de la tarjeta.
- Un envío fallido cierra la conexión dentro de `escribir()`: tras `enviar()` no se toca la `Conexion` sin
  comprobar antes que sigue en el mapa.
- El WebSocket sólo acepta el `Origin` de la propia página: una web ajena abierta en el navegador no puede
  manejar la radio.
- El HackRF tiene espurias propias, como la de 120,000 MHz (C/N de 29 dB con el dipolo): en su marco de reloj
  sale a 0 Hz (−13,7 Hz medidos), no al desvío de las emisoras, y sin modulación. El escáner las
  excluye solo; no deben entrar en el error de reloj.
- Para parar un servidor de prueba por SSH, el `pkill -f` en una orden aparte de la que lo lanza: si el número del
  puerto aparece en la misma orden, el patrón casa con el bash remoto y lo mata (sale con 255 sin hacer nada).
- `fftwf_execute_split_dft` con arrays nuevos exige lo mismo que al planificar: la alineación y **la distancia
  entre la parte real y la imaginaria** (`ii − ri`, `io − ro`). Cada tramo del banco pide un bloque con la parte
  imaginaria a una distancia fija. Antes las pedía por separado, y la distancia dependía del heap: con `FFTW_MEASURE`,
  a 10 Msps (M = 100) y tras usar la AM, el plan reventaba dentro de FFTW («corrupted double-linked list» o un
  SIGSEGV) al volver a FM. AddressSanitizer no lo ve, porque FFTW no está instrumentada.
