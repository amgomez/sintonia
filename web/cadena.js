'use strict';
// Sintonía: la pestaña «Cadena» de cada modo. La cadena de procesado como diagrama
// de bloques a lo ancho, con la fs de cada etapa, los diezmados y la respuesta de los filtros; al pulsar un bloque, su
// panel sale al lado. Los interruptores para romper a propósito van en los propios bloques (y siguen en los paneles):
// menos bits del ADC, diezmar sin antialias, filtros más cortos y diezmar de más (la tasa del canal por debajo de lo que
// pide la señal, que se pliega sobre sí misma). Lo roto es común a todos los navegadores y vuelve a lo normal al cambiar
// de modo. Los números los manda el servidor (módulo «cadena», una vez por segundo); aquí van la disposición, los textos
// y a qué panel lleva cada bloque. Se carga antes que app.js: en el nivel superior no se usa nada de éste.

let cadenaDatos = null;          // el último módulo «cadena»: {modo, b: {id: {…}}}
const cadenaSel = {};            // el bloque elegido en cada modo (su detalle, debajo del diagrama)
const ramaAbierta = {};          // si la rama de cada modo está desplegada (de serie, plegada)

// Cada bloque: id (el de los datos del servidor, si tiene), título, columna y fila (0 la principal, 1 una rama, que sale
// del bloque `desde`), el panel que abre, lo que se puede romper en él y la explicación para estudiantes: HTML con
// fórmulas en LaTeX ($…$ en línea, $$…$$ aparte; formulas.js). Los bloques sin gráfica la llevan más detallada.
// Las cadenas de texto van con String.raw para que las barras de LaTeX lleguen tal cual.
const R = String.raw;
const BLOQUES_COMUNES = {
  adc: { t: 'ADC', mod: 'frontal', romper: ['bits'], texto: R`
<p>El HackRF convierte I y Q con un ADC de <b>8 bits</b>: cada muestra es un entero de −128 a 127, que aquí se lleva a
[−1, 1) dividiendo entre 128. Entre un nivel y el siguiente hay un escalón $\Delta = 2/2^b$; el error de redondeo se
reparte uniforme en $[-\Delta/2, \Delta/2]$ y tiene potencia $\Delta^2/12$. Con una sinusoide a fondo de escala:</p>
$$\text{SNR}_q = 6,02\,b + 1,76\ \text{dB}$$
<p>Con 8 bits, unos 50 dB: de ahí que una emisora débil junto a una fuerte se pierda en el ruido de cuantificación si la
ganancia está mal puesta (lo vigila el margen del ADC de la barra).</p>
<p><b>Romper</b>: recuantificar a $b$ bits, cada muestra al centro de su escalón de $s = 2^{8-b}$ unidades:</p>
$$x_q = \left(\left\lfloor \frac{x}{s} \right\rfloor + \frac{1}{2}\right) s$$
<p>Cada bit menos sube el ruido 6 dB. Con 1 bit sólo queda el signo de I y de Q (cuatro puntos): una emisora de FM
fuerte aún se oye, porque la información va en la fase y no en la amplitud; lo débil desaparece, y aparecen armónicos
e intermodulación de lo fuerte.</p>` },
  banda: { t: 'Continua e IQ', mod: 'frontal', texto: R`
<p>Tres arreglos de la señal compleja $x = (I + jQ)/128$ antes de nada más:</p>
<p><b>Continua.</b> La fuga del oscilador local al mezclador deja un offset constante, que en el espectro es una raya
en el centro. Se estima la media de cada bloque, suavizada entre bloques ($\hat{d} \gets \hat{d} + 0,2\,(m - \hat{d})$),
y se resta.</p>
<p><b>Desequilibrio IQ.</b> Si las ramas I y Q no tienen exactamente la misma ganancia ni están a 90°, la señal
recibida es $x = s + \nu\, s^*$: cada señal a $+f$ tiene una <i>imagen</i> en $-f$, atenuada en la IRR:</p>
$$\text{IRR} = -20 \log_{10} |\nu|\ \text{dB}$$
<p>Una señal de banda ancha bien centrada es circular ($E[s^2] = 0$), así que el término que sobra se estima ciegamente
y se quita en primer orden:</p>
$$\hat{\nu} = \frac{E[x^2]}{2\,E[|x|^2]}, \qquad y = x - \hat{\nu}\, x^*$$
<p>El panel «Frontal» enseña la IRR antes y después y las medidas del ADC.</p>` },
};

const CADENAS = {
  fm: [
    { id: 'adc', col: 0 }, { id: 'banda', col: 1 },
    { id: 'mezcla', t: 'Mezcla (NCO)', col: 2, mod: 'fm.canal', texto: R`
<p>El HackRF ve una ventana de 16 MHz centrada en $f_c$; la emisora está en $f_e$, a $\Delta f = f_e - f_c$ del centro.
Para quedarse con ella hay que llevarla a 0 Hz, multiplicando por una exponencial compleja (un desplazamiento en
frecuencia, sin imagen porque la señal es compleja):</p>
$$y[n] = x[n]\, e^{-j 2\pi \Delta f\, n / f_s}$$
<p>El oscilador numérico (NCO) no calcula senos y cosenos en cada muestra: los lee de una tabla de
$N = f_s / 1\ \text{kHz}$ entradas. Con $\Delta f$ múltiplo de 1 kHz, la tabla contiene un número entero de ciclos y
se recorre en bucle sin acumular error de fase. El precio es una rejilla de 1 kHz, que en FM (canales de 100 kHz) no
importa: el pequeño error que quede lo sigue el discriminador como un desvío constante.</p>
<p>Coste: una multiplicación compleja por muestra, a la tasa completa del HackRF.</p>` },
    { id: 'dec1', t: 'Diezmado 1', col: 3, romper: ['aa1', 'corto1'], texto: R`
<p>Un FIR paso bajo (ventana de Kaiser, 70 dB) y quedarse con una muestra de cada $D$, de la tasa del HackRF a unos
1,2 MHz. Sólo se calcula la salida que se guarda:</p>
$$y[m] = \sum_{p=0}^{P-1} h[p]\, x[mD + p]$$
<p>El filtro va <i>antes</i> de diezmar porque, a la nueva tasa $f_{s1} = f_s/D$, una componente en $f$ aparece en
$f - k f_{s1}$: lo que haya cerca de los múltiplos de $f_{s1}$ se pliega sobre la emisora. Ése es el antialias. Basta
con atenuar lo que caería sobre la banda útil (±125 kHz), así que la transición puede ser ancha y el filtro, barato.
Kaiser da la longitud:</p>
$$P \approx \frac{A - 8}{2,285 \cdot 2\pi\, \Delta f / f_s}$$
<p><b>Romper</b>: sin filtro (toda la banda de FM cae encima de la emisora) o con menos coeficientes (la transición se
ensancha en proporción y el rechazo baja). Abajo, la respuesta con lo roto.</p>` },
    { id: 'canal', t: 'Filtro del canal', col: 4, mod: 'fm.canal', romper: ['aa2', 'corto2', 'demas'], texto: R`
<p>El filtro que separa la emisora de sus vecinas y un diezmado ×5 hasta unos 240 kHz. Una emisora de FM ocupa, por la
regla de Carson, $B \approx 2(\Delta f_{max} + f_m) = 2\,(75 + 53)\ \text{kHz} \approx 256\ \text{kHz}$; el filtro de
200 kHz recorta algo de los extremos a cambio de rechazar las emisoras a ±200 kHz (el ancho se elige en el panel).</p>
<p><b>Romper</b>: sin filtro, con menos coeficientes o <b>diezmar de más</b>: el canal a $f_{s2}/k$ sin filtrar antes, que
equivale a muestrear el canal a esa tasa. La nueva Nyquist es $f_{s2}/2k$: con ÷2, unos 61,5 kHz, y el MPX (hasta
57 kHz con el RDS) aún cabe justo pero llega con el ruido plegado; con ÷4, el RDS y el estéreo se pliegan sobre el
audio.</p>` },
    { id: 'cma', t: 'Ecualizador CMA', col: 5, mod: 'fm.canal', texto: R`
<p>La FM tiene <b>envolvente constante</b>: $|s| = 1$. El multitrayecto (la señal llega también reflejada, con retardo)
la convierte en $x = h * s$, y el módulo ya no es constante. El ecualizador ciego CMA ajusta un FIR $w$ para devolverle
el módulo, sin señal de entrenamiento, minimizando:</p>
$$J = E\left[\left(|y|^2 - 1\right)^2\right], \qquad y_n = \sum_j w_j\, x_{n-j}$$
<p>con el gradiente estocástico:</p>
$$w \gets w - \mu \left(|y|^2 - 1\right) y\, x^*$$
<p>En el panel: la nube IQ antes y después (un anillo fino es una FM limpia), los coeficientes $|w_j|$ y la respuesta
del canal estimada $1/|W(f)|$.</p>` },
    { id: 'disc', t: 'Discriminador', col: 6, mod: 'fm.mpx', texto: R`
<p>En FM la información va en la frecuencia instantánea, la derivada de la fase. Con muestras discretas, el giro de
fase entre dos seguidas:</p>
$$\Delta\varphi[n] = \arg\left(y[n]\, y^*[n-1]\right), \qquad f_i[n] = \frac{f_s}{2\pi}\,\Delta\varphi[n]$$
<p>No depende de la amplitud, así que el ruido de amplitud no pasa. Normalizado a la desviación máxima de 75 kHz, el
resultado es el <b>MPX</b>: L+R de 0 a 15 kHz, el piloto a 19 kHz, L−R en doble banda lateral a 38 kHz (sin
portadora) y el RDS a 57 kHz. El panel enseña su espectro y su cascada.</p>` },
    { id: 'piloto', t: 'PLL del piloto', col: 7, mod: 'fm.piloto', texto: R`
<p>Un lazo de seguimiento de fase (PLL) de segundo orden engancha el tono de 19 kHz, $x = A \sin\psi$. El detector
baja el MPX con la fase estimada y filtra:</p>
$$z = \text{LPF}\left\{x\, e^{-j\theta}\right\} = \frac{A}{2}\, e^{j(\psi - \theta - \pi/2)}$$
<p>y el lazo lleva $\arg z$ a cero con un filtro proporcional e integral, cuyas ganancias salen del ancho de banda de
ruido $B_n$ elegido (con $\zeta = 0,707$). Enganchado, $\theta = \psi - \pi/2$, y de ahí salen las dos referencias
coherentes que hacen falta después: $\sin 2\psi = -\sin 2\theta$ (los 38 kHz del estéreo) y $\sin 3\psi = -\cos 3\theta$
(los 57 kHz del RDS). Un $B_n$ pequeño da una fase más limpia pero engancha más despacio.</p>` },
    { id: 'estereo', t: 'Estéreo y audio', col: 8, mod: 'fm.relojes', texto: R`
<p>Con la referencia de 38 kHz se demodula la diferencia y se combina con la suma:</p>
$$M = \text{LPF}\{\text{MPX}\}, \quad S = \text{LPF}\{-2\,\text{MPX}\,\sin 2\theta\}, \quad L = M + S, \quad R = M - S$$
<p>Los paso bajo cortan a 15 kHz y se diezma a la tasa del audio. Después, el <b>desénfasis</b> de 50 µs, el paso bajo
de un polo que deshace el preénfasis de la emisora:</p>
$$H(f) = \frac{1}{1 + j 2\pi f \tau}, \qquad \tau = 50\ \mu\text{s}$$
<p>El ruido de la FM crece con la frecuencia ($\propto f^2$ en el MPX): reforzar los agudos al emitir y atenuarlos al
recibir mejora la SNR del audio. Sin piloto enganchado, la salida es mono ($L = R = M$).</p>` },
    { id: 'rds', t: 'RDS: Costas y Gardner', col: 7, fila: 1, desde: 'disc', mod: 'fm.costas', texto: R`
<p>El RDS es una BPSK de chips bifase a 2375 baudios sobre una subportadora de 57 kHz (el tercer armónico del piloto,
sin portadora). Se baja a banda base con la referencia coherente $\Phi = 3\theta$ del PLL del piloto, se filtra con un
coseno alzado en raíz ($\beta = 1$, el filtro adaptado) y quedan dos lazos:</p>
<p><b>Gardner</b> recupera el reloj de símbolo: con dos muestras por símbolo, el error
$e = \left(y_{n} - y_{n-2}\right) y_{n-1}$ dice si se muestrea pronto o tarde, y un interpolador de Farrow corrige el
instante con decimales.</p>
<p><b>Costas</b> corrige la fase fina que quede: en BPSK, $e = \Re\{y\}\,\Im\{y\}$, que se anula con la constelación
sobre el eje real.</p>` },
    { id: 'rdsdatos', t: 'RDS: bloques y datos', col: 8, fila: 1, mod: 'fm.bloques', texto: R`
<p>Los chips bifase se agrupan de dos en dos y se decodifican en diferencial (inmune a la ambigüedad de 180° de la
BPSK), a 1187,5 bit/s. Los bits van en bloques de 26: 16 de información y 10 de comprobación, el resto de un código
cíclico más una palabra de desplazamiento que marca el bloque (A, B, C, C′, D):</p>
$$c(x) = \left[m(x)\, x^{10} \bmod g(x)\right] \oplus d, \qquad g(x) = x^{10} + x^8 + x^7 + x^5 + x^4 + x^3 + 1$$
<p>El síndrome de cada ventana de 26 bits da el sincronismo y corrige ráfagas cortas. Cuatro bloques forman un grupo
de 104 bits, y el tipo de grupo dice qué lleva: nombre (PS), RadioTexto, tipo de programa, hora, frecuencias
alternativas…</p>` },
  ],
  am: [
    { id: 'adc', col: 0 }, { id: 'banda', col: 1 },
    { id: 'mezcla', t: 'Mezcla (NCO)', col: 2, mod: 'am.canal', texto: R`
<p>Lleva la emisora a 0 Hz con $y[n] = x[n]\, e^{-j 2\pi \Delta f\, n / f_s}$, como en FM, pero con una rejilla de 100 Hz
(en aviación hay canales de 8,33 kHz). Lo que quede de error lo absorben el PLL de portadora y el error de reloj
aprendido.</p>` },
    { id: 'dec1', t: 'Diezmado 1', col: 3, romper: ['aa1', 'corto1'], texto: R`
<p>FIR paso bajo de Kaiser y ↓$D$ hasta unos 240 kHz. Deja pasar ±16 kHz intactos y rechaza 70 dB lo que se plegaría
sobre ellos, a partir de $f_{s1} - 16\ \text{kHz}$. Es la etapa cara: la transición es estrecha comparada con $f_s$
(de 20 MHz a 240 kHz, $D = 83$), y la longitud de Kaiser crece como $f_s/\Delta f$. <b>Romper</b>: sin filtro o con menos
coeficientes.</p>` },
    { id: 'dec2', t: 'Diezmado 2', col: 4, mod: 'am.canal', romper: ['aa2', 'corto2', 'demas'], texto: R`
<p>Otro FIR y ↓5 hasta unos 48 kHz, la tasa de trabajo del canal. <b>Romper</b>: sin filtro, con menos coeficientes o
<b>diezmar de más</b>: el canal a $48/k$ kHz. Con ÷8 quedan 6 kHz de tasa, ±3 kHz: el canal de ±4 kHz ya no cabe y la
banda lateral se pliega sobre sí misma.</p>` },
    { id: 'pll', t: 'PLL de portadora', col: 5, mod: 'am.portadora', texto: R`
<p>La portadora no cae donde dice el dial: el reloj del HackRF se desvía unas ppm, y a 125 MHz eso son kHz. Un PLL de
segundo orden la sigue y la lleva a 0 Hz y fase 0:</p>
$$y = x\, e^{-j\theta}, \quad c = \text{LPF}\{y\}, \quad e = \arg c, \quad \omega \gets \omega + k_i e, \quad \theta \gets \theta + \omega + k_p e$$
<p>Las ganancias $k_p, k_i$ salen del ancho de banda de ruido $B_n$ con $\zeta = 0,707$. Enganchado, $c$ es real y
positivo: $|c|$ es la amplitud de la portadora, y la parte imaginaria de $y$ sólo lleva ruido, porque en AM de doble
banda lateral la modulación va toda en fase. El lazo sólo engancha cerca (unas veces $B_n$): la adquisición gruesa es
saltar a la raya más alta del espectro a ±10 kHz.</p>` },
    { id: 'filtro', t: 'Filtro del canal', col: 6, mod: 'am.canal', texto: R`
<p>El filtro que fija la selectividad (±2 a ±5 kHz, en el panel). Va después del PLL, centrado en la portadora real,
y no en el canalizador: con el error del reloj, un filtro centrado en el dial dejaría fuera media emisora. De su salida
sale la relación portadora a ruido:</p>
$$\text{C/N} = \frac{A^2}{2\,E\left[\Im\{y_f\}^2\right]}$$` },
    { id: 'detector', t: 'Detector', col: 7, mod: 'am.audio', texto: R`
<p>Dos formas de sacar la modulación $s = A\,(1 + m\,a(t))\,e^{j\theta}$:</p>
<p><b>Envolvente</b>, $d = |y_f|$: no necesita la fase, pero con poca C/N el ruido se mezcla con la señal de forma no
lineal (hacia los 10 dB aparece el efecto umbral: la salida se hunde de golpe) y con sobremodulación distorsiona.</p>
<p><b>Síncrono</b>, $d = \Re\{y_f\}$ con la portadora enganchada: proyecta sobre el eje de la portadora, desecha el
ruido en cuadratura y es lineal, así que no tiene umbral. Con buena C/N los dos suenan igual. Sólo actúa con el PLL
enganchado.</p>` },
    { id: 'audio', t: 'AGC y silenciador', col: 8, mod: 'am.audio', texto: R`
<p>El nivel de la emisora cambia, la profundidad de la modulación no. Dividiendo por la amplitud de la portadora queda
el índice de modulación, independiente del nivel:</p>
$$m(t) = \frac{d(t)}{A} - 1$$
<p>Un paso alto quita lo que quede de continua y el silenciador corta el audio si el nivel del canal no llega al umbral
elegido (en dBFS).</p>` },
  ],
  nfm: [
    { id: 'adc', col: 0 }, { id: 'banda', col: 1 },
    { id: 'mezcla', t: 'Mezcla (NCO)', col: 2, mod: 'nfm.canal', texto: R`
<p>Lleva el canal a 0 Hz con $y[n] = x[n]\, e^{-j 2\pi \Delta f\, n / f_s}$, en una rejilla de 100 Hz. El resto lo
corrigen el error de reloj aprendido y el AFC, en el NCO del canal.</p>` },
    { id: 'dec1', t: 'Diezmado 1', col: 3, romper: ['aa1', 'corto1'], texto: R`
<p>FIR paso bajo de Kaiser y ↓$D$ hasta unos 240 kHz, con ±16 kHz intactos y 70 dB de rechazo en lo que se plegaría
sobre ellos. <b>Romper</b>: sin filtro o con menos coeficientes.</p>` },
    { id: 'dec2', t: 'Diezmado 2', col: 4, mod: 'nfm.canal', romper: ['aa2', 'corto2', 'demas'], texto: R`
<p>FIR y ↓5 hasta unos 48 kHz. <b>Romper</b>: sin filtro, con menos coeficientes o <b>diezmar de más</b>: con ÷4 quedan
12 kHz de tasa (±6 kHz), y el canal de ±5,5 kHz apenas cabe; con ÷8 se pliega y el discriminador ve una señal con su
propio espejo encima.</p>` },
    { id: 'filtro', t: 'NCO y filtro del canal', col: 5, mod: 'nfm.canal', texto: R`
<p>Un NCO pone la portadora esperada en 0 Hz: la frecuencia nominal corregida con el error de reloj aprendido
($\delta = -\text{ppm}\cdot f \cdot 10^{-6}$) y con el AFC, la media del discriminador mientras el silenciador está
abierto. Después, el filtro del canal: ±3 a ±8 kHz, para canales de 12,5 o 25 kHz.</p>` },
    { id: 'disc', t: 'Discriminador', col: 6, mod: 'nfm.discriminador', texto: R`
<p>La frecuencia instantánea, como en la FM ancha, normalizada a la desviación nominal (2,5 o 5 kHz):</p>
$$d[n] = \frac{f_s}{2\pi\, \Delta f_{nom}} \arg\left(y[n]\, y^*[n-1]\right)$$
<p>Sin portadora, el discriminador da ruido en toda su banda (sube con $f^2$); con portadora, ese ruido cae: es el
«quieting» que usa el silenciador.</p>` },
    { id: 'voz', t: 'Voz', col: 7, mod: 'nfm.discriminador', texto: R`
<p>La voz de radio va de 300 Hz a 3 kHz. Un paso alto a 300 Hz (Butterworth de 6.º orden, tres biquads) quita el
subtono CTCSS, que va por debajo; un paso bajo a 3 kHz quita el ruido de arriba, y el desénfasis (desde 300 Hz)
deshace el preénfasis del emisor. Los biquads se diseñan por la transformación bilineal:</p>
$$H(z) = \frac{b_0 + b_1 z^{-1} + b_2 z^{-2}}{1 + a_1 z^{-1} + a_2 z^{-2}}$$` },
    { id: 'silenciador', t: 'Silenciador', col: 8, mod: 'nfm.discriminador', texto: R`
<p>Silenciador por ruido: se mide la potencia del discriminador por encima de 6 kHz, donde no hay voz. Sin portadora es
alta; con portadora cae (el «quieting»). Se compara con la de sin señal, el máximo reciente que baja despacio, y abre
cuando ha caído más que el margen elegido:</p>
$$Q = 10 \log_{10} \frac{P_{ref}}{P_{ruido}} > \text{margen}$$
<p>No depende de la ganancia ni del nivel de la señal, sólo de su calidad.</p>` },
    { id: 'ctcss', t: 'Subtono CTCSS', col: 7, fila: 1, desde: 'disc', rama: 'Subtono CTCSS', mod: 'nfm.subtono', texto: R`
<p>Muchos walkies y repetidores mandan un tono continuo por debajo de la voz (67 a 254 Hz) para abrir sólo a los
suyos. Paso bajo a 300 Hz, ↓40 y un banco de Goertzel, que calcula la potencia de unas pocas frecuencias sin la DFT
entera:</p>
$$s[n] = x[n] + 2\cos\omega\, s[n-1] - s[n-2], \qquad |X(\omega)|^2 = s_1^2 + s_2^2 - 2\cos\omega\, s_1 s_2$$
<p>Los subtonos más juntos (67,0 y 69,3 Hz) piden una resolución de 1 Hz: bloques de un segundo.</p>` },
    { id: 'ysf_rrc', t: 'Filtro RRC · 4-FSK', col: 7, fila: 2, desde: 'disc', rama: 'C4FM / YSF (voz digital)', mod: 'ysf.ojo', texto: R`
<p><b>Yaesu System Fusion (C4FM)</b> modula en <b>4-FSK</b> a $R_s = 4800$ baudios ($9600$ bit/s) con niveles nominales
de $\pm 900$ y $\pm 2700\ \text{Hz}$ (índice de modulación $h \approx 0{,}375$). Antes de muestrear los símbolos, la
salida del discriminador pasa por el <b>filtro adaptado en raíz de coseno alzado</b> (RRC, factor de exceso
$\alpha = 0{,}2$, 8 símbolos de longitud).</p>
<p>En cascada con el filtro RRC del transmisor forma un pulso de coseno alzado que cumple el <b>primer criterio de
Nyquist</b> ($p(k T_s) = 0$ para $k \ne 0$), eliminando la interferencia entre símbolos (ISI) en el instante de muestreo
y maximizando la SNR:</p>
$$H_{\text{TX}}(f)\, H_{\text{RX}}(f) = H_{\text{RC}}(f), \qquad B = \frac{R_s}{2}(1 + \alpha) = 2{,}88\ \text{kHz}$$` },
    { id: 'ysf_sinc', t: 'Sincronismo 4-FSK', col: 8, fila: 2, desde: 'disc', rama: 'C4FM / YSF (voz digital)', mod: 'ysf.ojo', texto: R`
<p>Cada trama YSF dura exactamente <b>100 ms</b> ($480$ dibits = $960$ bits) y arranca con una palabra de sincronismo de
40 bits (<code>0xD471C9634D</code>, 20 símbolos 4-FSK con código de Gray: $+3\to 01$, $+1\to 00$, $-1\to 10$,
$-3\to 11$). Como la frecuencia del canal ($f_s \approx 48\text{–}50\ \text{kHz}$) no tiene por qué ser múltiplo exacto
de $4800\ \text{Hz}$, se muestrea con paso fraccionario $N_s = f_s / 4800$ mediante <b>interpolación cúbica de
Catmull-Rom</b>.</p>
<p>Para detectar el sincronismo incluso con deriva de frecuencia o ganancia, se calcula la correlación de Pearson y la
regresión lineal sobre los 20 símbolos conocidos:</p>
$$\hat{x}_k = \hat{a}\, s_k + \hat{b}, \qquad u_k = \frac{x(t_0 + k N_s) - \hat{b}}{\hat{a}}$$
<p>Así $\hat{b}$ absorbe el error de frecuencia residual y $\hat{a}$ estima el paso de desviación ($\approx 900\ \text{Hz}$,
o $450\ \text{Hz}$ en modo estrecho). La calidad del ojo se mide con la MER:</p>
$$\text{MER} = 10 \log_{10} \frac{\sum_k s_k^2}{\sum_k (u_k - s_k)^2}\ \text{dB}$$` },
    { id: 'ysf_fich', t: 'FICH · Viterbi y Golay', col: 9, fila: 2, desde: 'disc', rama: 'C4FM / YSF (voz digital)', mod: 'ysf.tramas', texto: R`
<p>Tras el sincronismo llegan 100 dibits de cabecera de trama (<b>FICH</b>: tipo <code>HC/CC/TC</code>, modo de voz
<code>V/D-1</code>, <code>V/D-2</code> o <code>Voice-FR</code>, <code>DG-ID</code>, <code>VoIP</code> y número de trama
<code>FN/FT</code>). Para resistir desvanecimientos lleva <b>triple protección</b>:</p>
<p>1) <b>Desentrelazado</b> de matriz $20 \times 5$ dibits (dispersa ráfagas de errores). 2) <b>Código convolucional</b>
de tasa $1/2$ y longitud $K = 5$ ($G_1 = 11001_2$, $G_2 = 10111_2$), decodificado por el algoritmo de <b>Viterbi</b> de
16 estados. 3) <b>4 palabras Golay extendido (24,12)</b>, que corrigen hasta 3 errores de bit por palabra, seguidas de un
<b>CRC-16-CCITT</b> de 16 bits. Sólo cuando el CRC valida se activa la conmutación automática (AMS) a voz digital,
evitando falsos disparos en FM analógica.</p>` },
    { id: 'ysf_dch', t: 'DCH · Desblanqueo PN9', col: 10, fila: 2, desde: 'disc', rama: 'C4FM / YSF (voz digital)', mod: 'ysf.tramas', texto: R`
<p>El canal de datos (<b>DCH</b>) viaja intercalado en 5 bloques dentro de la carga útil de cada trama y transporta los
indicativos (origen, destino, repetidor de bajada y subida, e ID de radio). En cabecera/fin (<code>HC/TC</code>) y en
<code>V/D-1</code> ocupa 180 dibits ($20\times 9$); en <code>V/D-2</code>, 100 dibits ($20\times 5$, rotando por
<code>FN = 0…5</code>).</p>
<p>Tras desentrelazar, aplicar Viterbi y comprobar el <b>CRC-16</b> sobre los bytes crudos, se deshace el blanqueo
(<i>whitening</i>) mediante XOR con una secuencia pseudoaleatoria <b>PN9</b> generada por el registro de desplazamiento
lineal (LFSR) inicializado en <code>0x1C9</code>:</p>
$$p(x) = x^9 + x^5 + 1, \qquad d[i] = r[i] \oplus \text{PN9}[i]$$` },
    { id: 'ysf_mbe', t: 'Vocoder AMBE+2 / IMBE', col: 11, fila: 2, desde: 'disc', rama: 'C4FM / YSF (voz digital)', mod: 'ysf.vocoder', texto: R`
<p>Cada trama de 100 ms transporta <b>5 subtramas de voz de 20 ms</b> (160 muestras a $8\ \text{kHz}$). En <code>V/D-2</code>
cada subtrama de 104 bits se desentrelaza ($26\times 4$), se desblanquea con PN9 y protege los 27 bits más sensibles con
repetición triple por voto mayoritario (más 22 bits sin codificar = 49 bits → <b>2450 bit/s</b>). En <code>V/D-1</code>
se usa AMBE 3600×2450 y en <code>Voice-FR</code>, IMBE 7200×4400 con Golay(23,12) y Hamming(15,11).</p>
<p>El sintetizador <b>MBE</b> (<i>Multi-Band Excitation</i>) reconstruye la voz con una frecuencia fundamental
$\omega_0 = 2\pi f_0 / f_s$, $L$ armónicos de amplitud $M_l$ y una decisión sonoro/sordo $v_l \in \{0,1\}$ por banda:</p>
$$s[n] = \sum_{l:\, v_l=1} M_l \cos(l\,\omega_0 n + \phi_l) + \sum_{l:\, v_l=0} M_l\, w_l[n]$$
<p>donde $w_l[n]$ es ruido paso banda en torno a $l\,\omega_0$. Por último, la voz a $8\ \text{kHz}$ se interpola con
Catmull-Rom y un filtro Butterworth de 4.º orden a $3{,}4\ \text{kHz}$ hasta la tasa $f_s$ del canal NFM, con un fundido
de 5 ms al conmutar FM ↔ C4FM.</p>` },
  ],
  adsb: [
    { id: 'adc', col: 0 }, { id: 'banda', col: 1 },
    { id: 'filtro', t: 'Paso bajo y diezmado', col: 2, mod: 'adsb.pulsos', romper: ['aa1', 'corto1', 'demas'], texto: R`
<p>Un pulso de 0,5 µs tiene el lóbulo principal de su espectro en ±2 MHz ($\text{sinc}$ con ceros en $\pm 1/T$). Por
encima de 8 Msps se filtra a ±2 MHz, que quita ruido sin quitar señal, y se diezma a 6–10 Msps; por debajo basta el
filtro de banda base del HackRF. <b>Romper</b>: sin filtro, con menos coeficientes o <b>diezmar de más</b>: con pocas
muestras por chip ($f_s \cdot 0,5\ \mu\text{s}$) los pulsos se emborronan y el preámbulo ya no se distingue.</p>` },
    { id: 'energia', t: '|y|² y energía', col: 3, mod: 'adsb.pulsos', texto: R`
<p>Mode S es modulación por posición de pulsos: sólo importa dónde hay energía, no la fase. Se calcula $|y|^2$ y su
suma acumulada $S[n] = \sum_{k \le n} |y[k]|^2$, para integrar cualquier intervalo en dos restas, también con extremos
con decimales (interpolando):</p>
$$E(t_1, t_2) = S(t_2) - S(t_1)$$
<p>Hace falta porque un chip de 0,5 µs no dura un número entero de muestras: a 6 Msps son 3, a 10 son 5, a 9,6 son
4,8.</p>` },
    { id: 'preambulo', t: 'Preámbulo', col: 4, mod: 'adsb.pulsos', texto: R`
<p>Cada mensaje empieza con 8 µs de preámbulo: pulsos en 0, 1, 3,5 y 4,5 µs y nada más. Con la energía de cada chip
$E(c)$ se acepta si cada pulso dobla a sus chips vecinos, la media de los pulsos triplica la de los chips que deben
estar callados y supera al ruido en el umbral (6 dB de serie). Después, una alineación fina prueba desplazamientos de
1/8 de chip y se queda con el que maximiza</p>
$$E(0) + E(2) + E(7) + E(9) - E(1) - E(3) - E(8) - E(10)$$` },
    { id: 'bits', t: 'Bits PPM y CRC', col: 5, mod: 'adsb.mensajes', texto: R`
<p>Cada bit dura 1 µs: un pulso en la primera mitad es un 1, en la segunda un 0. El bit $i$ compara la energía de sus
dos mitades, y la diferencia relativa es su confianza:</p>
$$b_i = \left[E(16 + 2i) > E(17 + 2i)\right], \qquad \text{conf}_i = \frac{|E_1 - E_0|}{E_1 + E_0}$$
<p>56 o 112 bits, los últimos 24 de paridad: el resto de un CRC de polinomio 0xFFF409. En ADS-B (DF17/18) el síndrome
es 0 si llegó bien, y uno distinto de cero identifica qué bit falló (se corrige uno). En las respuestas a radar, la
paridad va sumada a la dirección del avión: el síndrome <i>es</i> la dirección.</p>` },
    { id: 'trafico', t: 'Tráfico', col: 6, mod: 'adsb.mapa', texto: R`
<p>Junta los mensajes de cada avión por su dirección ICAO de 24 bits: identificación (vuelo y categoría), altitud
barométrica y GNSS, velocidad respecto al suelo y rumbo, velocidad vertical, código transpondedor y, de las respuestas
Comm-B a los radares, rumbo magnético, IAS, Mach o la altitud seleccionada. Un avión se olvida tras 60 s callado.</p>` },
    { id: 'cpr', t: 'Posición CPR', col: 6, fila: 1, desde: 'trafico', mod: 'adsb.cpr', texto: R`
<p>Para que quepa en el mensaje, la posición va <b>comprimida</b> (CPR): 17 bits por coordenada, la posición dentro de
una zona, no la zona. La latitud se divide en 60 zonas (formato par) o 59 (impar); la longitud, en $NL(\text{lat})$
zonas, de 59 en el ecuador a 1 cerca de los polos. Con un mensaje par y uno impar de menos de 10 s se despeja la zona
(decodificación <b>global</b>); con una referencia a menos de media zona (la posición anterior o el receptor), basta un
mensaje (<b>local</b>):</p>
$$\text{lat} = \frac{360°}{4 \cdot 15 - i} \left(j + \frac{\text{YZ}}{2^{17}}\right)$$` },
  ],
  barrido: [
    { id: 'adc', col: 0, mod: 'barrido.control' },
    { id: 'salto', t: 'Saltos del firmware', col: 1, mod: 'barrido.control', texto: R`
<p>El HackRF sólo ve 20 MHz a la vez. En modo barrido su firmware salta de frecuencia él solo, sin pasar por el
ordenador: en cada salto toma un bloque de 16 384 bytes (8192 muestras complejas a 20 Msps, 0,41 ms) y le pone delante
una cabecera con la frecuencia $F$. El oscilador va a $F + 7,5$ MHz, y en cada paso de 20 MHz hace dos saltos, en
$F$ y en $F + 5$ MHz. Cada salto cuesta lo mismo, así que la velocidad (unos 8 GHz/s) no depende de la resolución.</p>` },
    { id: 'fft', t: 'FFT y Welch', col: 2, mod: 'barrido.control', texto: R`
<p>De cada bloque se toman las muestras desde la 1024 (las primeras, por si el sintetizador aún se asienta) y se
promedian todas las tramas de $N$ que caben (Welch sin solape, ventana de Blackman-Harris):</p>
$$\hat{P}(k) = \frac{1}{M} \sum_{m=1}^{M} \left| \sum_{n=0}^{N-1} w[n]\, x_m[n]\, e^{-j 2\pi k n / N} \right|^2$$
<p>El bin mide $20\ \text{MHz}/N$. Con $N$ pequeño caben muchas tramas $M$ y la varianza del ruido baja como $1/M$: un
espectro mucho más estable que el de <code>hackrf_sweep</code>, que usa una sola trama.</p>` },
    { id: 'ensamblado', t: 'Dos cuartos por salto', col: 3, mod: 'barrido.control', texto: R`
<p>De los 20 MHz de cada salto sólo valen dos cuartos: de $F$ a $F + 5$ MHz y de $F + 10$ a $F + 15$ MHz (los bins de
$-3N/8$ a $-N/8$ y de $N/8$ a $3N/8$). Fuera quedan los ±2,5 MHz del centro, donde está la continua del mezclador, y los
2,5 MHz de cada borde, donde cae el filtro antialias. El salto en $F + 5$ MHz rellena lo que falta.</p>` },
    { id: 'envio', t: 'Media y máximo', col: 4, mod: 'barrido.control', texto: R`
<p>Con un rango estrecho una pasada dura milisegundos. Como mucho cada 0,1 s se manda la media en potencia de las
pasadas desde el envío anterior y su máximo bin a bin:</p>
$$\bar{P} = 10 \log_{10}\left( \frac{1}{K} \sum_{k=1}^{K} 10^{P_k/10} \right), \qquad P_{max} = \max_k P_k$$
<p>La media se hace en potencia y no en dB: promediar en dB sesga el ruido hacia abajo. Con un solo periodograma por
valor, la potencia del ruido en un bin es exponencial, y para ella</p>
$$E\left[10 \log_{10} P\right] = 10 \log_{10} E[P] - \frac{10\,\gamma}{\ln 10} \approx 10 \log_{10} E[P] - 2,5\ \text{dB}$$
<p>con $\gamma \approx 0,577$ la constante de Euler. Con Welch el sesgo es menor, pero no cero.</p>` },
  ],
};

const fmtHz = hz => !Number.isFinite(hz) ? '—' : hz >= 1e6 ? Fmt.n(hz / 1e6, hz % 1e6 ? 2 : 0).replace('.', ',') + ' Msps'
  : hz >= 1e3 ? Fmt.n(hz / 1e3, hz % 1e3 ? 1 : 0).replace('.', ',') + ' kHz' : Fmt.n(hz, 0) + ' Hz';
const fmtFrecuencia = hz => fmtHz(hz).replace('sps', 'Hz');

/// La línea de números de un bloque (lo que manda el servidor y lo roto).
function numerosBloque(id, d) {
  const r = estado && estado.rotura;
  if (id === 'adc') return d ? `${fmtHz(d.fs)} · ${d.bits} bits` : '';
  if (!d) return '';
  if (id === 'mezcla') return `${fmtHz(d.fs)} · Δf ${fmtFrecuencia(Math.abs(d.desplazamiento))}`;
  if (d.resp || d.taps !== undefined && d.fe) {
    let s = d.d > 1 ? `${fmtHz(d.fe)} ↓${d.d} → ${fmtHz(d.fsal)}` : `${fmtHz(d.fe)}, sin diezmar`;
    s += d.sinFiltro ? ' · sin filtro' : d.taps ? ` · ${d.taps} coef.` : '';
    return s;
  }
  if (id === 'filtro' && d.ancho) return `±${fmtFrecuencia(d.ancho / 2)} a ${fmtHz(d.fs)}`;
  if (id === 'energia') return `${fmtHz(d.fs)} · ${Fmt.n(d.spc, 2).replace('.', ',')} muestras/chip`;
  if (id === 'estereo') return `audio a ${fmtHz(d.fsAudio)}`;
  if (id === 'fft') return `N = ${d.n} · bin ${fmtFrecuencia(d.bin)} · ${d.tramas} tramas`;
  if (id === 'salto') return `${d.desde}–${d.hasta} MHz · ${d.sintonias} saltos`;
  if (id === 'ysf_sinc') return d.bloqueado ? `r = ${Fmt.n(d.corr, 3)} · MER ${Fmt.n(d.mer, 1)} dB · ${Fmt.n(d.baud, 1)} Bd`
    : `${Fmt.n(d.sps, 2).replace('.', ',')} m/símb · buscando 4800 Bd`;
  if (id === 'ysf_fich') return d.ok ? `${d.modo} · ${d.ok} OK${d.mal ? ` / ${d.mal} mal` : ''} · Vit ${d.vitMet} · Golay ${d.golayErr}`
    : 'Viterbi K=5 · 4×Golay(24,12) · CRC-16';
  if (id === 'ysf_dch') return d.origen ? `${d.origen}${d.repetidor ? ' → ' + d.repetidor : ''} · DCH ${d.ok} OK`
    : (d.ok ? `DCH ${d.ok} OK` : 'PN9 (x⁹+x⁵+1) · indicativos');
  if (id === 'ysf_mbe') return d.bloques ? `${d.modo} · ${d.f0 > 0 ? `f₀ ${Fmt.n(d.f0, 0)} Hz` : 'sordo'} · L=${d.L} · ${fmtHz(d.fsVoz)}→${fmtHz(d.fsOut)}`
    : `${fmtHz(d.fsVoz)} → ${fmtHz(d.fsOut)} · 20 ms/trama`;
  return '';
}

function bloquesDe(m) {
  return (CADENAS[m] || []).map(b => Object.assign({ fila: 0 }, BLOQUES_COMUNES[b.id] || {}, b));
}

/// Si un bloque tiene algo roto ahora.
function bloqueRoto(b) {
  const r = estado && estado.rotura;
  if (!r || !b.romper) return false;
  return b.romper.some(k => k === 'bits' ? r.bits < 8 : k === 'aa1' ? r.aa1 : k === 'aa2' ? r.aa2 : k === 'corto1' ? r.corto1 > 1
    : k === 'corto2' ? r.corto2 > 1 : k === 'demas' ? r.demas > 1 : false);
}

/// Los controles de romper de un bloque.
function controlesRomper(b) {
  const r = (estado && estado.rotura) || {};
  return (b.romper || []).map(k => {
    if (k === 'bits') return `<select data-romper="bits" data-ayuda="cadena.bits">${[8, 6, 4, 3, 2, 1].map(v => `<option value="${v}"${r.bits === v ? ' selected' : ''}>${v} bits</option>`).join('')}</select>`;
    if (k === 'aa1' || k === 'aa2') return `<button class="interruptor${r[k] ? ' on' : ''}" data-romper="${k}" data-ayuda="cadena.aa">sin antialias</button>`;
    if (k === 'corto1' || k === 'corto2') return `<select data-romper="${k}" data-ayuda="cadena.corto">${[[1, 'filtro entero'], [2, '½ coef.'], [4, '¼ coef.'], [8, '⅛ coef.']].map(([v, t]) => `<option value="${v}"${r[k] === v ? ' selected' : ''}>${t}</option>`).join('')}</select>`;
    if (k === 'demas') return `<select data-romper="demas" data-ayuda="cadena.demas">${[[1, 'tasa entera'], [2, 'tasa ÷2'], [4, 'tasa ÷4'], [8, 'tasa ÷8']].map(([v, t]) => `<option value="${v}"${r.demas === v ? ' selected' : ''}>${t}</option>`).join('')}</select>`;
    return '';
  }).join('');
}

function pintarCadena(el) {
  if (!modo) return;
  const lista = bloquesDe(modo);
  if (!cadenaSel[modo] || !lista.some(b => b.id === cadenaSel[modo])) cadenaSel[modo] = lista[0] && lista[0].id;
  const datos = cadenaDatos && cadenaDatos.modo === modo ? cadenaDatos.b : {};
  const r = estado && estado.rotura;
  // el diagrama, en vertical (el ancho es limitado): la cadena principal de arriba abajo con ↓ entre
  // bloques, y la rama como un desplegable justo debajo del bloque del que sale (plegada de serie; se abre sola si el
  // bloque elegido está en ella)
  const bloque = b => {
    const clases = ['bloque', b.id === cadenaSel[modo] ? 'elegido' : '', bloqueRoto(b) ? 'roto' : ''].filter(Boolean).join(' ');
    return `<div class="${clases}" data-bloque="${b.id}"><div class="cabB"><span class="bt">${b.t}</span>` +
      `<span class="bn">${numerosBloque(b.id, datos[b.id])}</span></div>` + (b.romper ? `<div class="br">${controlesRomper(b)}</div>` : '') + '</div>';
  };
  const flecha = '<div class="flecha">↓</div>';
  const principal = lista.filter(b => !b.fila).sort((a, b) => a.col - b.col);
  const gruposRama = new Map();
  for (const b of lista.filter(x => x.fila).sort((a, b) => a.fila - b.fila || a.col - b.col)) {
    if (!gruposRama.has(b.fila)) gruposRama.set(b.fila, []);
    gruposRama.get(b.fila).push(b);
  }
  const desplegablesDe = idPadre => {
    let s = '';
    for (const [fila, rs] of gruposRama) {
      if (rs[0].desde !== idPadre) continue;
      const claveR = `${modo}:${fila}`;
      if (rs.some(b => b.id === cadenaSel[modo])) ramaAbierta[claveR] = true;
      const nom = rs[0].rama || rs.map(b => b.t).join(', ');
      const nb = rs.length === 1 ? '1 bloque' : `${rs.length} bloques`;
      s += `<details class="rama" data-rama="${claveR}"${ramaAbierta[claveR] ? ' open' : ''}>` +
        `<summary>rama: ${nom} <span class="secundario">(${nb})</span></summary>` +
        `<div class="bloquesRama">${rs.map(bloque).join(flecha)}</div></details>`;
    }
    return s;
  };
  const html = principal.map(b => bloque(b) + desplegablesDe(b.id)).join(flecha);
  const caja = el.querySelector('.diagrama');
  if (caja.dataset.clave !== html && !caja.contains(document.activeElement)) {
    caja.dataset.clave = html;
    caja.innerHTML = html;
  }
  const est = el.closest('.panel').querySelector('[data-cadena-estado]');
  if (est) { est.textContent = r && r.rota ? 'hay algo roto' : 'todo normal'; est.style.color = r && r.rota ? C.mal : C.texto2; }
  // el detalle del bloque elegido: su explicación, sus números y, si es un filtro, su respuesta
  const b = lista.find(x => x.id === cadenaSel[modo]);
  const d = b && datos[b.id];
  const texto = el.querySelector('.detalle .texto');
  const claveT = b ? b.id + '|' + numerosBloque(b.id, d) + '|' + (d && d.rechazo) : '';
  if (texto.dataset.clave !== claveT) {
    texto.dataset.clave = claveT;
    texto.innerHTML = b ? `<div class="tit"><b>${b.t}</b> <span class="num secundario">${numerosBloque(b.id, d)}</span></div>` +
      (d && d.d > 1 && d.rechazo !== undefined ? `<div class="num" style="color:${d.rechazo < 40 ? C.mal : d.rechazo < 60 ? C.aviso : C.bien}">lo que se plegaría sobre ±${fmtFrecuencia(d.paso)}, atenuado ≥ ${Fmt.n(d.rechazo, 0)} dB</div>` : '') +
      conFormulas(b.texto) : '';
  }
  const lienzo = el.querySelector('.detalle canvas');
  lienzo.hidden = !(d && d.resp);
  if (d && d.resp) dibujarRespuesta(lienzo, d);
}

/// La respuesta de un filtro diezmador de 0 a fs/2. Al diezmar, todo lo que pasa de fs_sal/2 se pliega: lo que hay
/// entre fs_sal/2 y fs_sal − paso cae sobre la transición (sin daño, en naranja claro), y lo de más allá, sobre la banda
/// útil ±paso (en rojo): ahí el filtro tiene que atenuar.
function dibujarRespuesta(lienzo, d) {
  const [g, w, h] = preparar(lienzo);
  g.fillStyle = C.fondo; g.fillRect(0, 0, w, h);
  const r = { x: 48, y: 8, w: w - 60, h: h - 26 }, y0 = -110, y1 = 8, hasta = d.fe / 2;
  const X = f => r.x + f / hasta * r.w;
  const div = hasta >= 2e6 ? 1e6 : 1e3, ud = div === 1e6 ? 'MHz' : 'kHz';
  const paso = [0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500].find(p => hasta / div / p <= r.w / 70) || 1000;
  const marcasX = [];
  for (let f = 0; f <= hasta / div + 1e-9; f += paso) marcasX.push([f * div, `${+f.toFixed(2)}`]);
  const marcasY = [];
  for (let v = -100; v <= 0; v += 20) marcasY.push([v, `${v} dB`]);
  reticula(g, r, 0, hasta, y0, y1, marcasX, marcasY);
  // lo que se pliega: de fs_sal/2 a fs/2
  // la banda útil, en verde
  g.fillStyle = col(C.diferencia, 0.10);
  g.fillRect(r.x, r.y, X(Math.min(d.paso, hasta)) - r.x, r.h);
  if (d.d > 1 && d.fsal / 2 < hasta) {
    const a = X(d.fsal / 2), b = X(Math.min(hasta, Math.max(d.fsal / 2, d.fsal - d.paso)));
    g.fillStyle = col(C.piloto, 0.08);
    g.fillRect(a, r.y, b - a, r.h);
    g.fillStyle = col([230, 84, 74], 0.14);
    g.fillRect(b, r.y, r.x + r.w - b, r.h);
    linea(g, a, r.y, a, r.y + r.h, col(C.piloto, 0.7), 1, [3, 3]);
    linea(g, b, r.y, b, r.y + r.h, col([230, 84, 74], 0.8), 1, [3, 3]);
    texto(g, `fs_sal − paso = ${fmtFrecuencia(d.fsal - d.paso)}: desde aquí se pliega sobre la banda útil`, b + 4, r.y + 4, C.texto2, `10px ${SANS}`, 'tl');
    texto(g, `fs_sal/2`, a + 3, r.y + r.h - 28, C.texto2, `10px ${SANS}`, 'tl');
  }
  if (d.d > 1) texto(g, `±${fmtFrecuencia(d.paso)}`, r.x + 4, r.y + r.h - 28, C.texto2, `10px ${SANS}`, 'tl');
  else texto(g, `banda útil ≤ ${fmtFrecuencia(d.paso)}`, X(Math.min(d.paso, hasta)) + 5, r.y + 4, C.diferencia, `10px ${SANS}`, 'tl');
  serie(g, Float32Array.from(d.resp), r, y0, y1, C.canal, 1.3);
  texto(g, ud, r.x + r.w, r.y + r.h + 4, C.eje, F.eje10, 'tr');
  zonaR(g, r, 'cadena/respuesta');
}

function prepararCadena(el) {
  const caja = el.querySelector('.diagrama');
  // abrir o cerrar la rama: se recuerda, para que repintar el diagrama no la vuelva a plegar
  caja.addEventListener('toggle', e => { if (e.target.matches('[data-rama]')) ramaAbierta[e.target.dataset.rama] = e.target.open; }, true);
  caja.addEventListener('click', e => {
    const boton = e.target.closest('button[data-romper]');
    if (boton) {
      enviar({ c: 'romper', clave: boton.dataset.romper, v: !(estado && estado.rotura[boton.dataset.romper]) });
      return;
    }
    if (e.target.closest('select')) return;
    const b = e.target.closest('[data-bloque]');
    if (!b) return;
    elegirBloque(b.dataset.bloque);
  });
  caja.addEventListener('change', e => {
    const s = e.target.closest('select[data-romper]');
    if (s) { enviar({ c: 'romper', clave: s.dataset.romper, v: Number(s.value) }); s.blur(); }
  });
  const rep = el.closest('.panel').querySelector('[data-cadena-reparar]');
  if (rep) rep.onclick = () => enviar({ c: 'romper', clave: 'reparar' });
}

/// Elegir un bloque: su detalle debajo del diagrama y su panel al lado (el segundo módulo de la pestaña).
function elegirBloque(id) {
  cadenaSel[modo] = id;
  const b = bloquesDe(modo).find(x => x.id === id);
  const v = vistaDe(modo);
  if (b && b.mod && v.cadena && v.modulos[1] !== b.mod) {
    v.modulos = ['cadena', b.mod, ...v.modulos.slice(2).filter(m => m !== b.mod && m !== 'cadena')];
    guardarVistas();
    construirVista();
  } else {
    sucio.html = true;
  }
}
