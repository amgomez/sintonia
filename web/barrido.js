'use strict';
// Sintonía: el modo barrido. El servidor manda, como mucho cada 0,1 s, lo barrido
// desde el envío anterior como un espectro más (tipo 2, con fc el centro del rango y fs su ancho): en la serie cruda, la
// media en potencia de esas pasadas, y en la suavizada, su máximo (con un rango estrecho caben muchas; con todo el rango,
// una). Aquí se calculan las trazas, que son de cada navegador: la actual, la media de los últimos envíos (en potencia, no
// en dB) y el máximo retenido, que guarda el pico de cada bin y deja ver las ráfagas que se cuelan entre pasada y pasada.
// Arrastrar sobre el espectro acerca ese trozo.
// Se carga antes que app.js: en el nivel superior no se usa nada de éste (por qué, en README.md, «Trampas»).

let barridoRes = null;   // escalares del barrido (módulo barrido.resumen)
const barrido = {
  n: 0, fc: 0, fs: 0, pasada: null, maximo: null, mediaLin: null, media: null, cuenta: 0,
  ver: { actual: true, media: true, maximo: true }, nMedia: 10,
};
try {
  const v = JSON.parse(localStorage.getItem('sintonia.barrido') || 'null');
  if (v && v.ver) Object.assign(barrido.ver, v.ver);
  if (v && [4, 10, 30].includes(v.nMedia)) barrido.nMedia = v.nMedia;
} catch (_) {}
const guardarBarrido = () => { try { localStorage.setItem('sintonia.barrido', JSON.stringify({ ver: barrido.ver, nMedia: barrido.nMedia })); } catch (_) {} };

function olvidarBarrido() {
  barridoRes = null;
  Object.assign(mapa, { n: 0, v: null, t: null });
  Object.assign(barrido, { n: 0, fc: 0, fs: 0, pasada: null, maximo: null, mediaLin: null, media: null, cuenta: 0 });
}

/// Un envío nuevo (dB×100: la media y el máximo de sus pasadas): rehace las trazas. Con otro rango o resolución, empiezan
/// de cero.
function nuevaPasada(n, fc, fs, crudo, maxEnvio) {
  if (n !== barrido.n || fc !== barrido.fc || fs !== barrido.fs || !barrido.pasada) {
    Object.assign(barrido, { n, fc, fs, pasada: new Float32Array(n), maximo: new Float32Array(n).fill(-400),
      mediaLin: new Float64Array(n), media: new Float32Array(n), cuenta: 0 });
  }
  const p = barrido.pasada, mx = barrido.maximo, ml = barrido.mediaLin, md = barrido.media;
  // media exponencial con constante de nMedia pasadas (al empezar, la media de las que haya)
  const a = 1 / Math.min(barrido.cuenta + 1, barrido.nMedia);
  for (let k = 0; k < n; k++) {
    const v = crudo[k] / 100;
    p[k] = v;
    const m = maxEnvio[k] / 100;
    if (m > mx[k]) mx[k] = m;
    ml[k] += a * (10 ** (v / 10) - ml[k]);
    md[k] = 10 * Math.log10(ml[k] + 1e-30);
  }
  barrido.cuenta++;
  refrescarMapa(n, fc, fs, crudo);
}

// ---------------------------------------------------------------------------------------------- el mapa de la barra
// El espectro entero, de 1 a 6001 MHz en casillas de 1,25 MHz (la ventana se mueve
// sobre él). Lo llena la pasada panorámica del servidor al entrar en el barrido; después, cada envío de la ventana
// refresca las casillas que cubre entero. Para que el nivel sea comparable, en cada casilla se suma la potencia de los
// bins finos que caen en ella (con bins más estrechos, el ruido por bin es más bajo: 10·log10 de la razón de anchos).
// Cada casilla recuerda cuándo se vio, y lo viejo se dibuja más apagado.
const mapaB = { n: 0, v: null, t: null, desde: 1, hasta: 6001, arrastre: null };
const ALTO_MAPA = 40;

function nuevoPanorama(v, j) {
  mapaB.n = v.length; mapaB.desde = j.desde; mapaB.hasta = j.hasta;
  // el servidor lo manda cada pocos segundos: sólo se toma si es más nuevo que lo que hay en cada casilla
  const t = performance.now() - 1000 * j.edad;
  if (!mapaB.v || mapaB.v.length !== v.length) { mapaB.v = Float32Array.from(v); mapaB.t = new Float64Array(v.length).fill(t); }
  else for (let k = 0; k < v.length; k++) if (t > mapaB.t[k] + 1) { mapaB.v[k] = v[k]; mapaB.t[k] = t; }
  sucio.rf = true;
}

function refrescarMapa(n, fc, fs, crudo) {
  if (!mapaB.v) return;
  const hzMapa = (mapaB.hasta - mapaB.desde) * 1e6 / mapaB.n, f0 = fc - fs / 2, hz = fs / n, ahora = performance.now();
  const k0 = Math.ceil((f0 - mapaB.desde * 1e6) / hzMapa), k1 = Math.floor((f0 + fs - mapaB.desde * 1e6) / hzMapa);
  for (let k = Math.max(0, k0); k < Math.min(mapaB.n, k1); k++) {
    const a = Math.round((mapaB.desde * 1e6 + k * hzMapa - f0) / hz), b = Math.round((mapaB.desde * 1e6 + (k + 1) * hzMapa - f0) / hz);
    let p = 0;
    for (let i = Math.max(0, a); i < Math.min(n, b); i++) p += 10 ** (crudo[i] / 1000);
    if (p > 0) { mapaB.v[k] = 10 * Math.log10(p); mapaB.t[k] = ahora; }
  }
}

/// La franja del mapa: el espectro entero con su edad, las marcas cada 500 MHz y el recuadro de la ventana.
function dibujarMapa(g, r) {
  g.fillStyle = C.panel; g.fillRect(r.x, r.y, r.w, r.h);
  const X = f => r.x + (f - mapaB.desde) / (mapaB.hasta - mapaB.desde) * r.w;
  if (mapaB.v) {
    const ord = Array.from(mapaB.v).sort((a, b) => a - b), y0 = ord[Math.floor(ord.length * 0.05)] - 2, y1 = ord[ord.length - 1] + 2;
    const cols = Math.floor(r.w), ahora = performance.now();
    for (let c = 0; c < cols; c++) {
      const a = Math.floor(c * mapaB.n / cols), b = Math.max(a + 1, Math.floor((c + 1) * mapaB.n / cols));
      let m = -400, t = 0;
      for (let k = a; k < b; k++) { if (mapaB.v[k] > m) m = mapaB.v[k]; t = Math.max(t, mapaB.t[k]); }
      const alto = clamp((m - y0) / (y1 - y0), 0, 1) * (r.h - 12);
      const edad = (ahora - t) / 1000, alfa = edad < 10 ? 0.95 : edad > 300 ? 0.3 : 0.95 - 0.65 * (edad - 10) / 290;
      g.fillStyle = col(C.canal, alfa);
      g.fillRect(r.x + c, r.y + r.h - 12 - alto, 1, alto);
    }
  } else {
    texto(g, 'El mapa del espectro entero llega con la primera pasada…', r.x + r.w / 2, r.y + (r.h - 12) / 2, C.texto2, `11px ${SANS}`, 'mc');
  }
  for (let f = 500; f < mapaB.hasta; f += 500) {
    linea(g, X(f), r.y + r.h - 12, X(f), r.y + r.h - 8, C.eje);
    texto(g, f >= 1000 ? `${f / 1000} GHz` : `${f}`, X(f), r.y + r.h - 7, C.eje, F.eje10, 'tc');
  }
  // la ventana: la que se barre, la pedida (rayada mientras se rearranca) o la que se arrastra
  const [d, h] = mapaB.arrastre ? mapaB.arrastre.rango : rangoBarrido();
  const xa = X(d), xb = Math.max(xa + 3, X(h));
  g.fillStyle = col(C.piloto, 0.18); g.fillRect(xa, r.y, xb - xa, r.h - 12);
  g.strokeStyle = col(C.piloto, 0.95); g.lineWidth = 1.5;
  g.setLineDash(pendienteBarrido.temporizador || mapaB.arrastre ? [3, 3] : []);
  g.strokeRect(xa + 0.5, r.y + 0.5, xb - xa - 1, r.h - 13);
  g.setLineDash([]);
  texto(g, `${d}–${h} MHz`, Math.min(xb + 4, r.x + r.w - 90), r.y + 3, C.texto, F.numero, 'tl');
  zona(g, r.x, r.y, r.w, r.h, 'rf/mapa');
}

/// Ratón en el mapa: arrastrar el recuadro mueve la ventana; un clic la centra ahí. Devuelven true si era del mapaB.
function mapaAbajo(x, y, w) {
  if (y > ALTO_MAPA) return false;
  const [d, h] = rangoBarrido();
  mapaB.arrastre = { x0: x, w, d, h, rango: [d, h], movido: false };
  return true;
}
function mapaMover(x) {
  const a = mapaB.arrastre;
  if (!a) return false;
  const df = (x - a.x0) / a.w * (mapaB.hasta - mapaB.desde);
  if (Math.abs(x - a.x0) > 3) a.movido = true;
  const ancho = a.h - a.d, desde = Math.round(clamp(a.d + df, RANGO_MIN, RANGO_MAX - ancho));
  a.rango = [desde, desde + ancho];
  sucio.rf = true;
  return true;
}
function mapaArriba(x) {
  const a = mapaB.arrastre;
  if (!a) return false;
  mapaB.arrastre = null;
  if (a.movido) pedirRangoBarrido(a.rango[0], a.rango[1]);
  else {
    const f = mapaB.desde + x / a.w * (mapaB.hasta - mapaB.desde), ancho = a.h - a.d;
    pedirRangoBarrido(f - ancho / 2, f + ancho / 2);
  }
  sucio.rf = true;
  return true;
}

/// Con otra ganancia, los dBFS de antes no son comparables con los de ahora (medido el tras una subida de
/// ganancia, el máximo retenido se quedaba hasta 25 dB alto): el máximo y la media empiezan de cero. El servidor ya tira
/// la pasada que mezcla las dos ganancias.
let gananciaTrazas = '';
function comprobarGananciaBarrido(s) {
  if (!s || s.modo !== 'barrido') { gananciaTrazas = ''; return; }
  const g = `${s.lna}/${s.vga}/${s.amp}`;
  if (gananciaTrazas && g !== gananciaTrazas && barrido.maximo) {
    barrido.maximo.fill(-400);
    barrido.mediaLin.fill(0);
    barrido.cuenta = 0;
    sucio.rf = true;
  }
  gananciaTrazas = g;
}

function borrarMaximo() { if (barrido.maximo && barrido.pasada) barrido.maximo.set(barrido.pasada); sucio.rf = true; }

/// Para la cascada: como mucho `ancho` columnas, cada una con el máximo de sus bins (con 9600 bins y 1500 píxeles, el
/// suavizado del lienzo promediaría y borraría las señales estrechas).
function columnasMax(v, ancho) {
  const n = v.length;
  if (n <= ancho) return v;
  const s = new Int16Array(ancho);
  for (let c = 0; c < ancho; c++) {
    const a = Math.floor(c * n / ancho), b = Math.max(a + 1, Math.floor((c + 1) * n / ancho));
    let m = -32768;
    for (let k = a; k < b; k++) if (v[k] > m) m = v[k];
    s[c] = m;
  }
  return s;
}

/// Una traza como línea, con el máximo de cada columna de píxeles (así no se pierden los picos al reducir).
function lineaMax(g, v, r, y0, y1, color, grosor = 1, relleno = null) {
  if (!v || v.length < 2) return;
  const n = v.length, ancho = Math.max(2, Math.floor(r.w)), esc = r.h / (y1 - y0);
  const Y = x => r.y + r.h - (clamp(x, y0, y1) - y0) * esc;
  const cols = Math.min(ancho, n), xs = new Float32Array(cols), ys = new Float32Array(cols);
  for (let c = 0; c < cols; c++) {
    const a = Math.floor(c * n / cols), b = Math.max(a + 1, Math.floor((c + 1) * n / cols));
    let m = -Infinity;
    for (let k = a; k < b; k++) if (v[k] > m) m = v[k];
    xs[c] = r.x + (c + 0.5) * r.w / cols;
    ys[c] = Y(m);
  }
  g.setLineDash([]);
  g.beginPath(); g.moveTo(xs[0], ys[0]);
  for (let c = 1; c < cols; c++) g.lineTo(xs[c], ys[c]);
  if (relleno) {
    g.save();
    g.lineTo(xs[cols - 1], r.y + r.h); g.lineTo(xs[0], r.y + r.h); g.closePath();
    g.fillStyle = col(relleno); g.fill();
    g.restore();
    g.beginPath(); g.moveTo(xs[0], ys[0]);
    for (let c = 1; c < cols; c++) g.lineTo(xs[c], ys[c]);
  }
  g.strokeStyle = col(color); g.lineWidth = grosor; g.stroke();
}

/// Las trazas del barrido sobre el espectro, con su leyenda arriba a la derecha (a la izquierda van los dBFS).
function dibujarTrazasBarrido(g, r, y0, y1) {
  const v = barrido.ver;
  if (v.actual) lineaMax(g, barrido.pasada, r, y0, y1, C.canal, 1, col(C.canal, 0.10));
  if (v.media) lineaMax(g, barrido.media, r, y0, y1, C.suma, 1.2);
  if (v.maximo) lineaMax(g, barrido.maximo, r, y0, y1, C.piloto, 1);
  const ley = [['actual', 'actual', C.canal], ['media', `media (${barrido.nMedia})`, C.suma], ['maximo', 'máximo retenido', C.piloto]]
    .filter(([k]) => v[k]);
  g.font = `10px ${SANS}`;
  // a la derecha van los mandos (lupas y flechas, unos 150 px): la leyenda, a su izquierda
  let x = r.x + r.w - 160 - ley.reduce((s, [, t]) => s + 32 + g.measureText(t).width, 0);
  for (const [, t, c] of ley) {
    g.fillStyle = col(C.fondo, 0.8);
    g.font = `10px ${SANS}`;
    g.fillRect(x - 3, r.y + 2, 32 + g.measureText(t).width, 14);
    linea(g, x, r.y + 9, x + 14, r.y + 9, col(c), 2);
    texto(g, t, x + 18, r.y + 9, C.texto2, `10px ${SANS}`, 'ml');
    x += 32 + g.measureText(t).width;
  }
}

/// La selección al arrastrar en el barrido: el trozo que se va a acercar.
function dibujarSeleccionBarrido(g, r, x0, x1, fIni, fs, w) {
  const a = Math.min(x0, x1), b = Math.max(x0, x1);
  g.fillStyle = col(C.canal, 0.15);
  g.fillRect(a, r.y, b - a, r.h);
  linea(g, a, r.y, a, r.y + r.h, col(C.canal, 0.8));
  linea(g, b, r.y, b, r.y + r.h, col(C.canal, 0.8));
  const f0 = fIni + a / w * fs, f1 = fIni + b / w * fs;
  texto(g, `${Fmt.n(f0 / 1e6, 0)}–${Fmt.n(f1 / 1e6, 0)} MHz: soltar para acercar`, (a + b) / 2, r.y + 22, C.texto, F.numero, 'tc');
}

// Zoom y desplazamiento, con lupas y flechas sobre el espectro: la rueda del ratón
// resultó incontrolable y se quitó. El rango va en anchos del HackRF, de 20 MHz (de 1 a 6001 MHz caben 300; la ventana,
// 30 como mucho), y las flechas saltan media ventana (lo que estaba al borde queda en el centro). Cada cambio rearranca el HackRF, así que los clics seguidos se
// juntan en uno: se va calculando sobre el rango pendiente y se manda cuando pasan 350 ms sin tocar.
const ANCHO_HACKRF = 20, RANGO_MIN = 1, RANGO_MAX = 6001, VENTANA_MAX = 600;   // la ventana: 30 anchos como mucho
const pendienteBarrido = { desde: 0, hasta: 0, temporizador: 0 };
function rangoBarrido() {
  if (pendienteBarrido.temporizador) return [pendienteBarrido.desde, pendienteBarrido.hasta];
  return estado && estado.barrido ? [estado.barrido.desde, estado.barrido.hasta] : [RANGO_MIN, RANGO_MAX];
}
function pedirRangoBarrido(desde, hasta) {
  const ancho = Math.min(VENTANA_MAX, Math.max(ANCHO_HACKRF, Math.round((hasta - desde) / ANCHO_HACKRF) * ANCHO_HACKRF));
  desde = Math.round(clamp(desde, RANGO_MIN, RANGO_MAX - ancho));
  Object.assign(pendienteBarrido, { desde, hasta: desde + ancho });
  clearTimeout(pendienteBarrido.temporizador);
  pendienteBarrido.temporizador = setTimeout(() => {
    pendienteBarrido.temporizador = 0;
    enviar({ c: 'barridoRango', desde: pendienteBarrido.desde, hasta: pendienteBarrido.hasta });
  }, 350);
  sucio.html = true;
}
/// factor 2 aleja (el doble de rango), 0,5 acerca; alrededor de fMHz o del centro.
function zoomBarrido(factor, fHz) {
  const [d, h] = rangoBarrido();
  const c = fHz ? fHz / 1e6 : (d + h) / 2, ancho = (h - d) * factor;
  // ya en un ancho (o en la ventana máxima), acercar (alejar) no hace nada: no se mueve el rango
  const anchos = x => Math.min(VENTANA_MAX, Math.max(ANCHO_HACKRF, Math.round(x / ANCHO_HACKRF) * ANCHO_HACKRF));
  if (anchos(ancho) === anchos(h - d)) return;
  // con la frecuencia del cursor, se queda en el mismo sitio de la pantalla
  const p = fHz ? (c - d) / (h - d) : 0.5;
  pedirRangoBarrido(c - p * ancho, c + (1 - p) * ancho);
}
/// Desplazar por saltos fijos: `fraccion` ventanas (0,5, media: lo que estaba al borde queda en el centro).
function moverBarrido(fraccion) {
  const [d, h] = rangoBarrido(), paso = (h - d) * fraccion;
  pedirRangoBarrido(d + paso, h + paso);
}

function acercarBarrido(f0, f1) {
  const a = Math.min(f0, f1) / 1e6, b = Math.max(f0, f1) / 1e6;
  enviar({ c: 'barridoRango', desde: Math.max(1, Math.floor(a)), hasta: Math.min(6001, Math.ceil(b)) });
}

/// Los mandos sobre el espectro (lupas y flechas), una vez.
function prepararMandosBarrido() {
  const m = $('mandosBarrido');
  if (!m || m.dataset.listo) return;
  m.dataset.listo = '1';
  for (const b of m.querySelectorAll('[data-b-zoom]')) b.onclick = () => zoomBarrido(Number(b.dataset.bZoom));
  for (const b of m.querySelectorAll('[data-b-mover]')) b.onclick = () => moverBarrido(Number(b.dataset.bMover));
}

// ---------------------------------------------------------------------------------------------- módulos
const textoDuracion = s => s < 0.1 ? Fmt.n(1000 * s, 1).replace('.', ',') + ' ms' : Fmt.n(s, 2).replace('.', ',') + ' s';
const textoBin = hz => hz >= 1e6 ? Fmt.n(hz / 1e6, 2).replace(/0$/, '').replace('.', ',') + ' MHz' : Fmt.n(hz / 1e3, 1).replace('.', ',') + ' kHz';

function prepararControlBarrido(el) {
  const $q = s => el.querySelector(s);
  const ir = () => {
    const d = Number($q('[data-b-desde]').value.replace(',', '.')), h = Number($q('[data-b-hasta]').value.replace(',', '.'));
    if (Number.isFinite(d) && Number.isFinite(h) && h > d) enviar({ c: 'barridoRango', desde: d, hasta: h });
  };
  $q('[data-b-ir]').onclick = ir;
  for (const i of el.querySelectorAll('input')) i.addEventListener('keydown', e => { if (e.key === 'Enter') { ir(); i.blur(); } });
  $q('[data-b-mapa]').onclick = () => enviar({ c: 'barridoPanorama' });
  for (const b of el.querySelectorAll('[data-b-zoom]')) b.onclick = () => zoomBarrido(Number(b.dataset.bZoom));
  for (const b of el.querySelectorAll('[data-b-mover]')) b.onclick = () => moverBarrido(Number(b.dataset.bMover));
  prepararMandosBarrido();
  $q('[data-b-puntos]').onchange = e => enviar({ c: 'barridoPuntos', v: Number(e.target.value) });
  $q('[data-b-nmedia]').value = String(barrido.nMedia);
  $q('[data-b-nmedia]').onchange = e => { barrido.nMedia = Number(e.target.value); guardarBarrido(); sucio.rf = true; };
  for (const b of el.querySelectorAll('[data-b-traza]')) {
    b.classList.toggle('on', barrido.ver[b.dataset.bTraza]);
    b.onclick = () => {
      barrido.ver[b.dataset.bTraza] = !barrido.ver[b.dataset.bTraza];
      b.classList.toggle('on', barrido.ver[b.dataset.bTraza]);
      guardarBarrido();
      sucio.rf = true;
    };
  }
  $q('[data-b-borrar]').onclick = borrarMaximo;
}

function pintarControlBarrido(el) {
  if (!estado || !estado.barrido) return;
  const b = estado.barrido, $q = s => el.querySelector(s);
  const d = $q('[data-b-desde]'), h = $q('[data-b-hasta]');
  const [rd, rh] = rangoBarrido();   // con un cambio pendiente (clics seguidos), el que se va a pedir
  if (document.activeElement !== d && document.activeElement !== h) { d.value = rd; h.value = rh; }
  const anchos = Math.round((rh - rd) / ANCHO_HACKRF);
  $q('[data-b-anchos]').textContent = `${anchos} ${anchos === 1 ? 'ancho' : 'anchos'} de 20 MHz${pendienteBarrido.temporizador ? ' · cambiando…' : ''}`;
  const sel = $q('[data-b-puntos]');
  if (sel.options.length !== b.puntos.length)
    sel.innerHTML = b.puntos.map(n => `<option value="${n}">bin de ${textoBin(20e6 / n)}</option>`).join('');
  sel.value = String(b.nPedido);
  const r = barridoRes, ghz = r && r.duracion > 0 ? (r.hasta - r.desde) / 1e3 / r.duracion : NaN;
  $q('.medidas').innerHTML =
    medidaHTML('pasada', r ? textoDuracion(r.duracion) : '—', null, 'barrido/pasada') +
    medidaHTML('por envío', r ? `${r.enEnvio} ${r.enEnvio === 1 ? 'pasada' : 'pasadas'}` : '—', null, 'barrido/enenvio') +
    medidaHTML('velocidad', Fmt.n(ghz, 1) + ' GHz/s', null, 'barrido/velocidad') +
    medidaHTML('sintonías', r ? String(r.sintonias) : '—', null, 'barrido/sintonias') +
    medidaHTML('bins', r ? `${r.bins} de ${textoBin(r.binHz)}` : '—', null, 'barrido/bins') +
    medidaHTML('pasadas', r ? String(r.pasadas) : '—', null, 'barrido/pasadas') +
    medidaHTML('en la media', String(Math.min(barrido.cuenta, barrido.nMedia)), null, 'barrido/enmedia') +
    (b.n !== b.nPedido ? `<span class="medida doble" data-ayuda="barrido/limitada"><span class="etq">resolución</span><span class="num" style="color:${C.aviso}">con este rango, bin de ${textoBin(b.binHz)} como mucho</span></span>` : '') +
    (r && r.malos ? medidaHTML('bloques malos', String(r.malos), C.aviso, 'barrido/malos') : '');
}

/// Lo que se ve en cada banda conocida del rango, con la media (o la pasada, si no hay media todavía).
function medirBandas() {
  const v = barrido.media || barrido.pasada;
  if (!v || !estado) return [];
  const n = v.length, f0 = barrido.fc - barrido.fs / 2, hz = barrido.fs / n;
  const ord = Array.from(v).sort((a, b) => a - b), suelo = ord[Math.floor(n / 2)];
  return (estado.bandas || []).map(b => {
    const ka = clamp(Math.floor((b.d - f0) / hz), 0, n - 1), kb = clamp(Math.ceil((b.h - f0) / hz), 0, n - 1);
    let mx = -Infinity, kmx = ka, ocupados = 0;
    for (let k = ka; k <= kb; k++) { if (v[k] > mx) { mx = v[k]; kmx = k; } if (v[k] > suelo + 6) ocupados++; }
    return Object.assign({}, b, { max: mx, sobre: mx - suelo, ocupada: ocupados / (kb - ka + 1), fPico: f0 + kmx * hz });
  });
}

function pintarBandasBarrido(el) {
  const cuerpo = el.querySelector('tbody');
  const filas = medirBandas();
  if (!filas.length) { cuerpo.innerHTML = `<tr><td colspan="6" class="vacio">${barrido.pasada ? 'Ninguna banda conocida en este rango.' : 'Esperando la primera pasada…'}</td></tr>`; return; }
  cuerpo.innerHTML = filas.map(b => {
    const c = b.sobre > 15 ? C.bien : b.sobre > 6 ? C.texto : C.texto2;
    const boton = b.m && b.m !== 'barrido' ? `<button data-b-escuchar="${b.m}" data-f="${b.fPico}">Escuchar en ${NOMBRE_MODO[b.m]}</button>` : '';
    return `<tr data-d="${b.d}" data-h="${b.h}"><td>${esc(b.n)}</td><td class="n">${Fmt.n(b.d / 1e6, b.d < 10e6 ? 3 : 1)}–${Fmt.n(b.h / 1e6, b.h < 10e6 ? 3 : 1)}</td>` +
      `<td class="n">${Fmt.n(b.max, 0)}</td><td class="n" style="color:${c}">${Fmt.n(b.sobre, 0)} dB</td>` +
      `<td class="n">${Fmt.n(100 * b.ocupada, 0)} %</td><td>${boton}</td></tr>`;
  }).join('');
}

function prepararBandasBarrido(el) {
  el.querySelector('tbody').addEventListener('click', e => {
    const b = e.target.closest('button[data-b-escuchar]');
    if (b) {
      const m = b.dataset.bEscuchar, f = Number(b.dataset.f);
      const paso = m === 'fm' ? 100e3 : m === 'adsb' ? 0 : estado[m].paso;
      cambiarModoA(m, paso ? Math.round(Math.round(f / paso) * paso) : 0);
      return;
    }
    const tr = e.target.closest('tr[data-d]');
    if (!tr) return;
    // acercar la banda, con un poco de margen a cada lado
    const d = Number(tr.dataset.d), h = Number(tr.dataset.h), m = Math.max(1e6, 0.1 * (h - d));
    acercarBarrido(d - m, h + m);
  });
}

function pintarCabecerasBarrido() {
  const r = barridoRes;
  $('tPasada').textContent = r && r.duracion > 0
    ? `pasada ${textoDuracion(r.duracion)} · ${Fmt.n((r.hasta - r.desde) / 1e3 / r.duracion, 1).replace('.', ',')} GHz/s`
    : '—';
}
