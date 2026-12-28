'use strict';
// Sintonía: la interfaz web. Dibuja lo que manda el servidor (instantáneas binarias de la emisora, líneas del
// espectro y el estado en JSON), reproduce el audio y le manda las órdenes. Es la interfaz SwiftUI de la app de
// Mac llevada a Canvas 2D, con los mismos paneles, colores, escalas y textos.

// ---------------------------------------------------------------------------------------------- estilo
const C = {
  fondo: '#0b0d10', panel: '#111419', borde: '#21262e', reticula: '#29303b', eje: '#738091',
  texto: '#dbe3ed', texto2: '#94a1b3', bien: '#5cd48a', aviso: '#f2b033', mal: '#e6544a',
  canal: [79, 209, 232], piloto: [242, 176, 51], suma: [115, 168, 250], diferencia: [107, 212, 138],
  rds: [227, 107, 219], audio: [217, 217, 204],
};
const col = (c, a = 1) => typeof c === 'string' ? c : `rgba(${c[0]},${c[1]},${c[2]},${a})`;
const MONO = 'ui-monospace, "SF Mono", SFMono-Regular, Menlo, monospace';
const SANS = '-apple-system, BlinkMacSystemFont, system-ui, "Helvetica Neue", sans-serif';
const F = {
  numero: `11px ${MONO}`, numeroGrande: `500 13px ${MONO}`, etiqueta: `11px ${SANS}`, eje10: `9.5px ${MONO}`,
};
const Fmt = {
  n: (v, d) => (typeof v === 'number' && Number.isFinite(v)) ? v.toFixed(d) : '—',
  s: (v, d) => (typeof v === 'number' && Number.isFinite(v)) ? (v >= 0 ? '+' : '−') + Math.abs(v).toFixed(d) : '—',
  mhz: (hz, d = 1) => (hz / 1e6).toFixed(d),
};

// Paletas (Visual.swift): enteros RGBA en el orden de bytes de ImageData (little-endian).
function rgba(r, g, b, a = 1) {
  const q = v => Math.max(0, Math.min(255, Math.round(v * 255)));
  return (q(r) | (q(g) << 8) | (q(b) << 16) | (q(a) << 24)) >>> 0;
}
const FONDO = [0.043, 0.051, 0.063];
const INFERNO = (() => {
  const p = [[0.000, 0.000, 0.016], [0.086, 0.043, 0.224], [0.259, 0.039, 0.408], [0.416, 0.090, 0.431],
    [0.576, 0.149, 0.404], [0.737, 0.216, 0.329], [0.867, 0.318, 0.227], [0.953, 0.471, 0.098],
    [0.988, 0.647, 0.039], [0.965, 0.843, 0.275], [0.988, 1.000, 0.643]];
  const t = new Uint32Array(256);
  for (let k = 0; k < 256; k++) {
    const x = k / 255 * (p.length - 1);
    const i = Math.min(Math.floor(x), p.length - 2), f = x - i, a = p[i], b = p[i + 1];
    t[k] = rgba(a[0] + f * (b[0] - a[0]), a[1] + f * (b[1] - a[1]), a[2] + f * (b[2] - a[2]));
  }
  return t;
})();
function fosforo(r, g, b) {
  const t = new Uint32Array(256);
  for (let k = 0; k < 256; k++) {
    const x = k / 255;
    if (x === 0) { t[k] = rgba(FONDO[0], FONDO[1], FONDO[2]); continue; }
    const u = Math.min(1, x / 0.65), w = Math.max(0, (x - 0.65) / 0.35) * 0.75;
    const cr = FONDO[0] + (r - FONDO[0]) * Math.pow(u, 0.9);
    const cg = FONDO[1] + (g - FONDO[1]) * Math.pow(u, 0.9);
    const cb = FONDO[2] + (b - FONDO[2]) * Math.pow(u, 0.9);
    t[k] = rgba(cr + (1 - cr) * w, cg + (1 - cg) * w, cb + (1 - cb) * w);
  }
  return t;
}
const LUT_CANAL = fosforo(0.31, 0.82, 0.91), LUT_RDS = fosforo(0.89, 0.42, 0.86), LUT_AUDIO = fosforo(0.85, 0.85, 0.80);
const LUT_DENSIDAD = { 1: LUT_CANAL, 2: LUT_CANAL, 3: LUT_RDS, 4: LUT_RDS, 5: LUT_RDS, 6: LUT_AUDIO, 41: LUT_CANAL, 80: LUT_CANAL };

const $ = id => document.getElementById(id);
const clamp = (v, a, b) => Math.max(a, Math.min(b, v));

// ---------------------------------------------------------------------------------------------- primitivas
function texto(g, s, x, y, color = C.eje, fuente = F.eje10, ancla = 'tl') {
  g.fillStyle = col(color);
  g.font = fuente;
  g.textAlign = ancla[1] === 'r' ? 'right' : ancla[1] === 'c' ? 'center' : 'left';
  g.textBaseline = ancla[0] === 't' ? 'top' : ancla[0] === 'b' ? 'bottom' : 'middle';
  g.fillText(s, x, y);
}
function linea(g, x0, y0, x1, y1, color, grosor = 1, trazos = null) {
  g.strokeStyle = col(color);
  g.lineWidth = grosor;
  g.setLineDash(trazos || []);
  g.beginPath(); g.moveTo(x0, y0); g.lineTo(x1, y1); g.stroke();
  g.setLineDash([]);
}
function marco(g, r, color = C.borde, grosor = 1) {
  g.strokeStyle = col(color); g.lineWidth = grosor; g.setLineDash([]);
  g.strokeRect(r.x + 0.5, r.y + 0.5, r.w - 1, r.h - 1);
}
// ---------------------------------------------------------------------------------------------- explicaciones
// Al pasar el ratón: los elementos de la página llevan data-ayuda; en los lienzos, cada panel registra al dibujarse
// sus zonas (medidas y gráficas) con su clave. Los textos están en ayudas.js.
let PANEL = '';   // el módulo que se está dibujando: prefijo de las claves de sus medidas
function zona(g, x, y, w, h, clave) { (g.canvas._zonas || (g.canvas._zonas = [])).push({ x, y, w, h, clave }); }
const zonaR = (g, r, clave) => zona(g, r.x, r.y, r.w, r.h, clave);
/// La entrada de una clave; «módulo/etiqueta» cae en la etiqueta sola si el módulo no tiene la suya.
function ayudaDe(clave) {
  if (!clave || typeof AYUDAS === 'undefined') return null;
  if (AYUDAS[clave]) return AYUDAS[clave];
  const i = clave.indexOf('/');
  return i > 0 ? AYUDAS[clave.slice(i + 1)] || null : null;
}
const flotante = { clave: null, temporizador: 0, x: 0, y: 0 };
function claveBajo(e) {
  const t = e.target;
  if (t instanceof HTMLCanvasElement && t._zonas) {
    const r = t.getBoundingClientRect(), x = e.clientX - r.left, y = e.clientY - r.top;
    for (let k = t._zonas.length - 1; k >= 0; k--) {
      const z = t._zonas[k];
      if (x >= z.x && x <= z.x + z.w && y >= z.y && y <= z.y + z.h && ayudaDe(z.clave)) return z.clave;
    }
  }
  const el = t.closest && t.closest('[data-ayuda]');
  return el ? el.dataset.ayuda : null;
}
function colocarAyuda() {
  const f = $('ayudaFlotante');
  const w = f.offsetWidth, h = f.offsetHeight;
  let x = flotante.x + 16, y = flotante.y + 18;
  if (x + w > innerWidth - 8) x = Math.max(8, flotante.x - w - 12);
  if (y + h > innerHeight - 8) y = Math.max(8, flotante.y - h - 12);
  f.style.left = x + 'px'; f.style.top = y + 'px';
}
function esconderAyuda() { clearTimeout(flotante.temporizador); flotante.clave = null; $('ayudaFlotante').hidden = true; }
function preparaAyudas() {
  document.addEventListener('mousemove', e => {
    flotante.x = e.clientX; flotante.y = e.clientY;
    const clave = claveBajo(e), f = $('ayudaFlotante');
    if (clave !== flotante.clave) {
      clearTimeout(flotante.temporizador);
      f.hidden = true;
      flotante.clave = clave;
      const a = ayudaDe(clave);
      if (a) flotante.temporizador = setTimeout(() => {
        f.innerHTML = `<b>${a[0]}</b><p>${a[1]}</p>`;
        f.hidden = false;
        colocarAyuda();
      }, 450);
    } else if (!f.hidden) colocarAyuda();
  });
  document.addEventListener('mousedown', esconderAyuda);
  document.addEventListener('mouseleave', esconderAyuda);
  window.addEventListener('scroll', esconderAyuda, true);
}

/// Par etiqueta-valor; devuelve el ancho. Registra su zona con la clave «módulo/etiqueta».
function medida(g, etiqueta, valor, x, y, color = C.texto) {
  texto(g, etiqueta, x, y, C.texto2, F.etiqueta);
  g.font = F.etiqueta;
  const a = g.measureText(etiqueta).width + 4;
  texto(g, valor, x + a, y + 0.5, color, F.numero);
  g.font = F.numero;
  const ancho = a + g.measureText(valor).width;
  zona(g, x, y - 1, ancho, 14, (PANEL ? PANEL + '/' : '') + etiqueta);
  return ancho;
}
function luz(g, x, y, encendida, color) {
  g.beginPath(); g.arc(x + 4, y + 4, 3.5, 0, 2 * Math.PI);
  if (encendida) { g.fillStyle = col(color); g.fill(); }
  g.strokeStyle = encendida ? col(color) : C.eje; g.lineWidth = 1; g.stroke();
}
/// Retícula con marcas: posiciones en coordenadas de datos dentro de [x0,x1]×[y0,y1].
function reticula(g, r, x0, x1, y0, y1, marcasX, marcasY) {
  for (const [v, s] of marcasX) {
    const px = r.x + (v - x0) / (x1 - x0) * r.w;
    if (px < r.x - 0.5 || px > r.x + r.w + 0.5) continue;
    linea(g, px, r.y, px, r.y + r.h, C.reticula, 0.5);
    if (s) texto(g, s, px + 2, r.y + r.h - 12);
  }
  for (const [v, s] of marcasY) {
    const py = r.y + r.h - (v - y0) / (y1 - y0) * r.h;
    if (py < r.y - 0.5 || py > r.y + r.h + 0.5) continue;
    linea(g, r.x, py, r.x + r.w, py, C.reticula, 0.5);
    if (s) texto(g, s, r.x + 2, py - 11);
  }
}
/// Serie equiespaciada en x; con más puntos que píxeles, envolvente máx/mín por columna.
function serie(g, v, r, y0, y1, color, grosor = 1, relleno = null, desde = 0, hasta = null) {
  if (!v) return;
  const fin = hasta ?? v.length, n = fin - desde;
  if (n < 2) return;
  const ancho = Math.floor(r.w), esc = r.h / (y1 - y0);
  const Y = val => r.y + r.h - (Math.min(Math.max(val, y0), y1) - y0) * esc;
  g.setLineDash([]);
  if (n > ancho * 2 && ancho > 0) {
    const ax = new Float32Array(ancho), ay = new Float32Array(ancho), by = new Float32Array(ancho);
    for (let c = 0; c < ancho; c++) {
      const a = desde + Math.floor(c * n / ancho), b = Math.max(a + 1, desde + Math.floor((c + 1) * n / ancho));
      let mx = -Infinity, mn = Infinity;
      for (let k = a; k < Math.min(b, fin); k++) { const x = v[k]; if (x > mx) mx = x; if (x < mn) mn = x; }
      ax[c] = r.x + c + 0.5; ay[c] = Y(mx); by[c] = Y(mn);
    }
    if (relleno) {
      g.beginPath(); g.moveTo(ax[0], ay[0]);
      for (let c = 1; c < ancho; c++) g.lineTo(ax[c], ay[c]);
      g.lineTo(ax[ancho - 1], r.y + r.h); g.lineTo(ax[0], r.y + r.h); g.closePath();
      g.fillStyle = col(relleno); g.fill();
    }
    g.beginPath(); g.moveTo(ax[0], ay[0]);
    for (let c = 1; c < ancho; c++) g.lineTo(ax[c], ay[c]);
    if (!relleno) for (let c = 0; c < ancho; c++) if (Math.abs(ay[c] - by[c]) > 1) { g.moveTo(ax[c], ay[c]); g.lineTo(ax[c], by[c]); }
    g.strokeStyle = col(color); g.lineWidth = grosor; g.stroke();
  } else {
    g.beginPath();
    for (let k = 0; k < n; k++) {
      const x = r.x + k / (n - 1) * r.w, y = Y(v[desde + k]);
      if (k === 0) g.moveTo(x, y); else g.lineTo(x, y);
    }
    if (relleno) {
      g.save();
      g.lineTo(r.x + r.w, r.y + r.h); g.lineTo(r.x, r.y + r.h); g.closePath();
      g.fillStyle = col(relleno); g.fill();
      g.restore();
      g.beginPath();
      for (let k = 0; k < n; k++) {
        const x = r.x + k / (n - 1) * r.w, y = Y(v[desde + k]);
        if (k === 0) g.moveTo(x, y); else g.lineTo(x, y);
      }
    }
    g.strokeStyle = col(color); g.lineWidth = grosor; g.stroke();
  }
}
function imagen(g, lienzo, r) {
  if (!lienzo) return;
  g.imageSmoothingEnabled = true;
  g.imageSmoothingQuality = 'medium';
  g.drawImage(lienzo, r.x, r.y, r.w, r.h);
}
/// Texto partido en renglones que caben en `ancho`.
function parrafo(g, s, x, y, ancho, alto, color, fuente, maxLineas) {
  g.font = fuente;
  const palabras = s.split(' ');
  let renglon = '', n = 0;
  for (let i = 0; i < palabras.length; i++) {
    const prueba = renglon ? renglon + ' ' + palabras[i] : palabras[i];
    if (g.measureText(prueba).width > ancho && renglon) {
      texto(g, renglon, x, y + n * alto, color, fuente);
      if (++n >= maxLineas) return n;
      renglon = palabras[i];
    } else renglon = prueba;
  }
  if (renglon) { texto(g, renglon, x, y + n * alto, color, fuente); n++; }
  return n;
}
/// Ajusta el lienzo a su tamaño en pantalla (con la densidad de píxeles) y devuelve [contexto, ancho, alto].
function preparar(lienzo) {
  const dpr = window.devicePixelRatio || 1;
  const w = lienzo.clientWidth, h = lienzo.clientHeight;
  const W = Math.max(1, Math.round(w * dpr)), H = Math.max(1, Math.round(h * dpr));
  if (lienzo.width !== W || lienzo.height !== H) { lienzo.width = W; lienzo.height = H; }
  const g = lienzo.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, h);
  lienzo._zonas = [];
  return [g, w, h];
}

// ---------------------------------------------------------------------------------------------- estado
let estado = null;          // último {t:"estado"} del servidor
let emisora = null;         // escalares de la emisora FM (módulo fm.resumen)
let amRes = null;           // escalares de la AM (módulo am.resumen)
let nfmRes = null;          // escalares de la FM estrecha (módulo nfm.resumen)
let ysfOjo = null, ysfTramas = null, ysfVocoder = null;   // módulos C4FM / YSF
const bloques = {};         // series y bloques de los módulos, por su id de bloque (únicos entre modos)
const sucio = { rf: true, vista: true, html: true };
let modo = null;            // el del servidor, según el último estado
let ws = null;
const conexion = { caida: Date.now(), sondas: 0, fallosWS: 0 };   // desde cuándo no hay servidor y cuántas veces se ha preguntado

function enviar(o) { if (ws && ws.readyState === 1) ws.send(JSON.stringify(o)); }

/// Firefox retrasa cada vez más (hasta 60 s) los WebSocket hacia un servidor con el que han fallado, aunque ya haya
/// vuelto: con Sintonía parada, una pestaña abierta reintentaba y, al relanzarla, tardaba casi un minuto en conectar.
/// Por eso, mientras el servidor no contesta, se le pregunta con un fetch a /sonda (que no cuenta para ese retraso) cada
/// segundo, y el WebSocket sólo se abre cuando ya responde.
async function conectar() {
  for (;;) {
    try {
      const corte = new AbortController();
      const t = setTimeout(() => corte.abort(), 3000);
      const r = await fetch('/sonda', { cache: 'no-store', signal: corte.signal });
      clearTimeout(t);
      if (r.ok) break;
    } catch (_) {}
    conexion.sondas++;
    sucio.rf = true;
    await new Promise(ok => setTimeout(ok, 1000));
  }
  let abierto = false;
  ws = new WebSocket(`ws://${location.host}/ws`);
  ws.binaryType = 'arraybuffer';
  ws.onopen = () => {
    abierto = true; conexion.sondas = 0; conexion.fallosWS = 0;
    suscribir(); mandarReceptor(); if (audio.activo) enviar({ c: 'audio', v: true });
  };
  ws.onmessage = e => {
    if (typeof e.data === 'string') alTexto(JSON.parse(e.data));
    else alBinario(e.data);
  };
  ws.onclose = () => {
    estado = null; emisora = null; amRes = null; nfmRes = null; adsbRes = null; barridoRes = null; cadenaDatos = null;
    if (abierto) conexion.caida = Date.now();
    pintarEstado();
    sucio.rf = sucio.vista = sucio.html = true;
    // si el servidor contesta a la sonda pero el WebSocket no llega a abrir, no se insiste deprisa
    setTimeout(conectar, abierto ? 300 : Math.min(1000 * 2 ** conexion.fallosWS++, 10000));
  };
}

function alTexto(o) {
  if (o.t === 'estado') {
    estado = o;
    comprobarGananciaBarrido(o);
    pintarEstado();
    sucio.html = true;
    sucio.rf = true;
  } else if (o.t === 'lista') {
    mostrarLista(o);
  } else if (o.t === 'grabaciones') {
    mostrarGrabaciones(o.lista);
  }
}

function alBinario(buf) {
  const tipo = new Uint8Array(buf, 0, 1)[0];
  if (tipo === 1) audio.meter(buf);
  else if (tipo === 2) nuevoEspectro(buf);
  else if (tipo === 5) nuevoModulo(buf);
}

// ---------------------------------------------------------------------------------------------- espectro y cascada
const ALTO_CASCADA = 320;
const rf = { n: 0, ancho: 0, fc: 0, fs: 0, modo: null, fcPedido: null, tPedido: 0, fsPedido: null, tZoom: null, cmin: -100, cmax: -40, suave: null, lienzo: null, g: null, fila: 0, linea: null };

/// Desplaza la cascada en horizontal `dx` columnas (+ derecha, − izquierda) para conservar la parte solapada al mover fc.
function desplazarCascada(dx) {
  if (!rf.lienzo || !dx) return;
  const w = rf.ancho, h = ALTO_CASCADA;
  if (Math.abs(dx) >= w) { cascadaNueva(rf.n, w); return; }
  const sx = dx < 0 ? -dx : 0, tx = dx > 0 ? dx : 0, sw = w - Math.abs(dx);
  const trozo = rf.g.getImageData(sx, 0, sw, h);
  rf.g.fillStyle = '#000004';
  rf.g.fillRect(0, 0, w, h);
  rf.g.putImageData(trozo, tx, 0);
}

/// La cascada: `n` bins por fila, en `ancho` columnas (menos que n en el barrido, que trae hasta 65536).
function cascadaNueva(n, ancho = n) {
  rf.n = n; rf.ancho = ancho;
  rf.lienzo = document.createElement('canvas');
  rf.lienzo.width = ancho; rf.lienzo.height = ALTO_CASCADA;
  rf.g = rf.lienzo.getContext('2d');
  const img = rf.g.createImageData(ancho, ALTO_CASCADA);
  new Uint32Array(img.data.buffer).fill(INFERNO[0]);
  rf.g.putImageData(img, 0, 0);
  rf.linea = rf.g.createImageData(ancho, 1);
  rf.fila = ALTO_CASCADA - 1;
}

function nuevoEspectro(buf) {
  const dv = new DataView(buf);
  const n = dv.getUint32(4, true), fc = dv.getFloat64(8, true), fs = dv.getFloat64(16, true);
  rf.cmin = dv.getFloat32(24, true); rf.cmax = dv.getFloat32(28, true);
  const crudo = new Int16Array(buf, 32, n), suave = new Int16Array(buf, 32 + 2 * n, n);
  // en el barrido, una pasada: la cascada, con el máximo de cada grupo de bins
  const fila = modo === 'barrido' ? columnasMax(crudo, 2048) : crudo;
  if (n !== rf.n || fs !== rf.fs || fila.length !== rf.ancho || modo !== rf.modo) {
    cascadaNueva(n, fila.length); rf.fc = fc; rf.fs = fs; rf.modo = modo;
    cursorRF.arrastrePendiente = null; rf.fcPedido = null;
  } else if (fc !== rf.fc) {
    if (modo === 'barrido') cascadaNueva(n, fila.length);
    else desplazarCascada(Math.round((rf.fc - fc) / fs * rf.ancho));
    rf.fc = fc;
    cursorRF.arrastrePendiente = null;
    if (rf.fcPedido !== null && Math.abs(fc - rf.fcPedido) < 1) rf.fcPedido = null;
  }
  guardarEspectro(n, fc, fs, crudo);   // para la ficha de una señal: si es continua o va a ráfagas
  if (modo === 'barrido') nuevaPasada(n, fc, fs, crudo, suave);
  const s = new Float32Array(n);
  for (let k = 0; k < n; k++) s[k] = suave[k] / 100;
  rf.suave = s;
  // una fila de la cascada, con la escala de este momento (como Cascada.meter)
  const u = new Uint32Array(rf.linea.data.buffer), esc = 255 / Math.max(1e-3, rf.cmax - rf.cmin);
  for (let k = 0; k < fila.length; k++) u[k] = INFERNO[clamp(Math.trunc((fila[k] / 100 - rf.cmin) * esc), 0, 255)];
  rf.g.putImageData(rf.linea, 0, rf.fila);
  rf.fila = (rf.fila - 1 + ALTO_CASCADA) % ALTO_CASCADA;
  sucio.rf = true;
}

/// Dibuja un anillo de filas (la escrita más reciente en `fila + 1`) con la más nueva arriba.
function dibujarAnillo(g, lienzo, fila, alto, r) {
  if (!lienzo) return;
  const primera = (fila + 1) % alto, arriba = alto - primera;
  g.imageSmoothingEnabled = true;
  const h1 = r.h * arriba / alto;
  g.drawImage(lienzo, 0, primera, lienzo.width, arriba, r.x, r.y, r.w, h1);
  if (primera > 0) g.drawImage(lienzo, 0, 0, lienzo.width, primera, r.x, r.y + h1, r.w, r.h - h1);
}

const cursorRF = { x: null, arrastre: 0, abajo: null, arrastrando: false, selX: null, arrastrePendiente: null };

function dibujarRF() {
  const lienzo = $('cRF');
  const [g, w, h] = preparar(lienzo);
  g.fillStyle = C.fondo; g.fillRect(0, 0, w, h);
  if (!estado || !estado.funcionando || !rf.n || !rf.fs) {
    let msg;
    if (!estado) {
      const s = Math.round((Date.now() - conexion.caida) / 1000);
      msg = conexion.sondas ? `Esperando a Sintonía: el servidor no contesta desde hace ${s} s (¿está lanzada?)` : 'Conectando con Sintonía…';
    } else if (estado.error) msg = 'Sin señal: ' + estado.error;
    else if (!estado.funcionando) msg = estado.deseada === 'parada' ? 'Fuente parada: arráncala desde el menú de la fuente' : 'Arrancando la fuente…';
    else msg = 'Esperando las primeras muestras…';
    texto(g, msg, w / 2, h / 2, C.texto2, `13px ${SANS}`, 'cc');
    return;
  }
  const dxArr = cursorRF.arrastrando ? cursorRF.arrastre
    : (cursorRF.arrastrePendiente && cursorRF.arrastrePendiente.fc === rf.fc && performance.now() - cursorRF.arrastrePendiente.t < 400 ? cursorRF.arrastrePendiente.px : 0);
  g.save();
  g.translate(dxArr, 0);
  const fs = rf.fs, fIni = rf.fc - fs / 2;
  const X = f => (f - fIni) / fs * w;
  // en el barrido, el espectro es lo principal (y no hay nombres de emisoras): más alto que la cascada
  const barr = estado.modo === 'barrido';
  const alturaNombres = barr ? ALTO_MAPA + 6 : 40, alturaBandas = 14, alturaEspectro = (h - alturaNombres - alturaBandas) * (barr ? 0.62 : 0.42);
  const rEsp = { x: 0, y: alturaNombres + alturaBandas, w, h: alturaEspectro };
  const rCas = { x: 0, y: rEsp.y + rEsp.h, w, h: h - rEsp.y - rEsp.h };
  dibujarAnillo(g, rf.lienzo, rf.fila, ALTO_CASCADA, rCas);
  const y0 = rf.cmin - 6, y1 = rf.cmax + 8;
  const marcasY = [];
  // sin la etiqueta de arriba si no cabe bajo la franja de las bandas
  for (let v = Math.ceil(y0 / 10) * 10; v < y1; v += 10) marcasY.push([v, (y1 - v) / (y1 - y0) * alturaEspectro > 12 ? `${v} dBFS` : '']);
  const marcasX = [];
  // el paso de las marcas, el más fino que deje unos 70 píxeles entre ellas (de 0,2 MHz a 1 GHz)
  const paso = [0.2, 0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000].find(p => fs / 1e6 / p <= w / 70) ?? 1000;
  for (let f = Math.ceil(fIni / 1e6 / paso) * paso; f * 1e6 < fIni + fs; f = Math.round((f + paso) * 1000) / 1000)
    marcasX.push([f * 1e6, paso < 1 ? f.toFixed(1) : f.toFixed(0)]);
  g.fillStyle = C.fondo; g.fillRect(rEsp.x, rEsp.y, rEsp.w, rEsp.h);
  reticula(g, rEsp, fIni, fIni + fs, y0, y1, marcasX, marcasY);
  zonaR(g, rCas, 'rf/cascada');
  zonaR(g, rEsp, estado.modo === 'barrido' ? 'rf/barrido' : 'rf/espectro');
  if (estado.modo === 'fm') zona(g, 0, 0, w, alturaNombres, 'rf/nombres');
  // las bandas conocidas que se ven, rotuladas en una franja sobre el espectro (las anchas debajo de las estrechas)
  const colorModo = { fm: C.suma, am: C.piloto, nfm: C.diferencia, adsb: C.canal };
  for (const b of (estado.bandas || []).slice().sort((p, q) => (q.h - q.d) - (p.h - p.d))) {
    const xa = Math.max(-dxArr, X(b.d)), xb = Math.min(w - dxArr, X(b.h));
    if (xb - xa < 2) continue;
    const c = colorModo[b.m] || [148, 161, 179], y = alturaNombres + 1, hb = alturaBandas - 3;
    g.fillStyle = col(c, 0.22); g.fillRect(xa, y, xb - xa, hb);
    g.fillStyle = col(c, 0.9); g.fillRect(xa, y, 1, hb); g.fillRect(xb - 1, y, 1, hb);
    g.font = `500 10px ${SANS}`;
    if (g.measureText(b.n).width + 8 < xb - xa) texto(g, b.n, (xa + xb) / 2, y + hb / 2 + 0.5, c, `500 10px ${SANS}`, 'mc');
    zona(g, xa + dxArr, y, xb - xa, hb, 'banda:' + b.n);
  }
  if (estado.modo === 'barrido') {
    dibujarTrazasBarrido(g, rEsp, y0, y1);
  } else {
  // canal sintonizado
  const fe = estado.frecuencia;
  const ancho = estado.modo === 'adsb' ? 2e6 : estado.modo === 'am' ? estado.am.ancho : estado.modo === 'nfm' ? estado.nfm.ancho
    : (emisora ? emisora.anchoCanal : estado.lab.anchoCanal);
  const xa = X(fe - ancho / 2), xb = X(fe + ancho / 2);
  g.fillStyle = col(C.canal, 0.13);
  g.fillRect(xa, rEsp.y, Math.max(1, xb - xa), h - rEsp.y);
  zona(g, xa - 2, rEsp.y, Math.max(1, xb - xa) + 4, rEsp.h, 'rf/canal');
  linea(g, X(fe), rEsp.y, X(fe), h, col(C.canal, 0.7), 1);
  serie(g, rf.suave, rEsp, y0, y1, C.canal, 1, col(C.canal, 0.10));
  // canales a la vista: en NFM los de la banda activa (salvo escáner de listas); en AM, el escáner
  const ea = estado.modo !== 'fm' && estado.escaner.ahora;
  const chBanda = estado.modo === 'nfm' && !estado.escaner.activo && estado.canales?.lista?.length ? estado.canales : null;
  if (chBanda) {
    const filasCh = [[], [], []];
    const ponerEtq = (nombre, px, color) => {
      g.font = F.eje10;
      const an = g.measureText(nombre).width;
      const der = px > w - 70;
      const x0 = der ? px - 5 - an : px + 5, x1 = x0 + an;
      for (let fila = 0; fila < 3; fila++) {
        if (filasCh[fila].every(([a, b]) => x0 > b + 6 || x1 < a - 6)) {
          texto(g, nombre, der ? px - 5 : px + 5, rEsp.y + 11 + fila * 12, color, F.eje10, der ? 'tr' : 'tl');
          filasCh[fila].push([x0, x1]);
          break;
        }
      }
    };
    const multi = chBanda.escuchando > 1;
    for (const ch of chBanda.lista) {
      if (!ch.enVentana) continue;
      const px = X(ch.f);
      if (px < 0 || px > w) continue;
      linea(g, px, rEsp.y + rEsp.h - 5, px, rEsp.y + rEsp.h, col(C.diferencia, ch.escuchando ? 0.75 : 0.35), 1);
      if (ch.escuchando && (multi || ch.abierto)) {
        const color = ch.abierto ? [70, 235, 134] : ch.activo ? C.diferencia : [190, 197, 209];
        linea(g, px, rEsp.y, px, h, col(color, ch.abierto ? 0.9 : 0.55), ch.abierto ? 1.4 : 1, [5, 4]);
        g.fillStyle = col(color, ch.abierto ? 0.95 : 0.75);
        g.beginPath(); g.moveTo(px - 4, rEsp.y); g.lineTo(px + 4, rEsp.y);
        g.lineTo(px, rEsp.y + 7); g.closePath(); g.fill();
        ponerEtq(ch.nombre, px, color);
      } else if (ch.activo) {
        linea(g, px, rEsp.y, px, rEsp.y + rEsp.h, col(C.diferencia, 0.5), 1, [3, 3]);
        ponerEtq(ch.nombre, px, C.diferencia);
      }
    }
  } else if (ea && ea.marcas && !(estado.modo === 'am' && estado.sondas?.activo)) {
    for (const f of ea.marcas) linea(g, X(f), rEsp.y + rEsp.h - 5, X(f), rEsp.y + rEsp.h, col(C.diferencia, 0.6), 1);
    for (const x of ea.activos || []) linea(g, X(x.f), rEsp.y, X(x.f), rEsp.y + rEsp.h, col(C.diferencia, 0.5), 1, [2, 2]);
  }
  }
  if (estado.modo === 'am') {
    const sondas = estado.sondas;
    const activos = new Set((sondas.ahora.activos || []).map(a => a.f));
    for (const f of sondas.marcas) {
      const px = X(f);
      if (px < 0 || px > w) continue;
      const color = activos.has(f) ? [70, 235, 134] : [190, 197, 209];
      linea(g, px, rEsp.y, px, h, col(color, 0.85), 1.4, [5, 4]);
      g.fillStyle = col(color);
      g.beginPath(); g.moveTo(px - 5, rEsp.y); g.lineTo(px + 5, rEsp.y);
      g.lineTo(px, rEsp.y + 8); g.closePath(); g.fill();
      const vecina = sondas.marcas.some(otra => otra !== f && Math.abs(X(otra) - px) < 70);
      if (!vecina || sondas.ahora.actual === f)
        texto(g, Fmt.mhz(f, 4), px + (px > w - 80 ? -6 : 6), rEsp.y + 11, color, F.numero, px > w - 80 ? 'tr' : 'tl');
    }
  }
  // nombres de las emisoras: cada uno en la primera de tres filas donde no pisa al anterior
  const finFila = [-1e9, -1e9, -1e9];
  for (const e of estado.emisoras) {
    const px = X(e.f);
    const nombre = e.nombre || Fmt.mhz(e.f);
    const an = nombre.length * 6.1 + 6;
    let fila = 0;
    while (fila < 2 && px - an / 2 < finFila[fila]) fila++;
    finFila[fila] = px + an / 2;
    texto(g, nombre, px, fila * 12, e.rds && e.nombre ? C.texto : C.texto2, `500 10px ${MONO}`, 'tc');
    linea(g, px, fila * 12 + 12, px, alturaNombres, C.borde, 1);
    if (e.estereo) { g.beginPath(); g.arc(px, alturaNombres - 2.5, 1.5, 0, 2 * Math.PI); g.fillStyle = col(C.piloto); g.fill(); }
  }
  g.restore();
  if (barr) {
    dibujarMapa(g, { x: 0, y: 0, w, h: ALTO_MAPA });
    if (estado.barrido.panorama)
      texto(g, 'Haciendo el mapa del espectro entero (una pasada de 1 a 6001 MHz)…', w / 2, rEsp.y + rEsp.h / 2, C.texto, `13px ${SANS}`, 'cc');
  }
  if (estado.modo === 'barrido' && cursorRF.arrastrando && cursorRF.selX !== null)
    dibujarSeleccionBarrido(g, { x: 0, y: rEsp.y, w, h: h - rEsp.y }, cursorRF.abajo, cursorRF.selX, fIni, fs, w);
  if (cursorRF.x !== null && !cursorRF.arrastrando) {
    const p = cursorRF.x;
    const f = fIni + p / w * fs;
    linea(g, p, rEsp.y, p, h, col([148, 161, 179], 0.6));
    let etq = Fmt.mhz(f, 3) + ' MHz';
    const kc = clamp(Math.floor(p / w * rf.n), 0, rf.n - 1);
    if (rf.suave) etq += '  ' + Fmt.n(rf.suave[kc], 1) + ' dBFS';
    if (estado.modo === 'barrido' && barrido.maximo && barrido.ver.maximo && barrido.maximo.length === rf.n)
      etq += ' · máx ' + Fmt.n(barrido.maximo[kc], 1);
    const derecha = p > w - 170;
    texto(g, etq, p + (derecha ? -6 : 6), rEsp.y + 4, C.texto, F.numero, derecha ? 'tr' : 'tl');
  }
}

const PASOS_ZOOM_FS = [2.4e6, 4.8e6, 8e6, 16e6, 20e6];

/// Acerca (factor < 1, baja fs) o aleja (factor > 1, sube fs) en FM, AM y NFM; agrupa clics rápidos en un solo rearranque.
function zoomRF(factor) {
  if (!estado || !estado.funcionando || estado.esFichero || estado.modo === 'adsb' || estado.modo === 'barrido') return;
  const disponibles = (estado.muestreos || PASOS_ZOOM_FS).filter(v => PASOS_ZOOM_FS.includes(v));
  const pasos = disponibles.length ? disponibles : (estado.muestreos || []);
  const actual = rf.fsPedido ?? (estado.fs || estado.fsPreferida);
  let nuevo = null;
  if (factor < 1) {
    for (let i = pasos.length - 1; i >= 0; i--) if (pasos[i] < actual - 1) { nuevo = pasos[i]; break; }
  } else {
    for (let i = 0; i < pasos.length; i++) if (pasos[i] > actual + 1) { nuevo = pasos[i]; break; }
  }
  if (nuevo === null) return;
  rf.fsPedido = nuevo;
  $('selFs').value = String(nuevo);
  clearTimeout(rf.tZoom);
  rf.tZoom = setTimeout(() => {
    const v = rf.fsPedido;
    rf.tZoom = null; rf.fsPedido = null;
    if (v && estado && estado.modo !== 'adsb' && estado.modo !== 'barrido') enviar({ c: 'fs', v });
  }, 250);
}

/// Desplaza la ventana de FM, AM o NFM una fracción de fs (0,5 = media ventana), acumulando clics seguidos.
function moverVentanaRF(fraccion) {
  if (!estado || !estado.funcionando || estado.esFichero || estado.modo === 'adsb' || estado.modo === 'barrido' || !rf.fs) return;
  const ahora = performance.now();
  const base = rf.fcPedido !== null && ahora - rf.tPedido < 1500 ? rf.fcPedido : rf.fc;
  const nuevo = Math.round(clamp(base + fraccion * rf.fs, 1e6, 6e9) / 1e5) * 1e5;
  if (Math.abs(nuevo - base) < 1) return;
  rf.fcPedido = nuevo; rf.tPedido = ahora;
  enviar({ c: 'mover', centro: nuevo });
}

// Conserva la frecuencia de la ráfaga histórica si todavía tenemos sus bins, aunque ya haya callado.
function marcarSonda(f, y, w, h) {
  const marcas = estado.sondas.marcas;
  const cerca = marcas.reduce((a, b) => Math.abs(b - f) < Math.abs(a - f) ? b : a, Infinity);
  if (Math.abs(cerca - f) < Math.min(4 * rf.fs / w, estado[estado.modo].paso / 2)) {
    enviar({ c: 'sonda', f: cerca });
    return;
  }
  const inicioCascada = 54 + (h - 54) * 0.42;
  if (historia.fc === rf.fc && historia.fs === rf.fs) {
    const edad = y >= inicioCascada ? Math.floor((y - inicioCascada) / (h - inicioCascada) * ALTO_CASCADA) : 0;
    const fila = historia.filas[historia.filas.length - 1 - edad];
    if (fila) {
      const bin = rf.fs / rf.n, k = Math.round((f - rf.fc + rf.fs / 2) / bin);
      const radio = Math.max(1, Math.ceil(1.5 * rf.n / w));
      let pico = clamp(k, 0, rf.n - 1);
      for (let i = Math.max(0, k - radio); i <= Math.min(rf.n - 1, k + radio); i++)
        if (fila[i] > fila[pico]) pico = i;
      const ord = Array.from(fila).sort((a, b) => a - b);
      if (fila[pico] > ord[Math.floor(ord.length / 2)] + 600)
        f = rf.fc - rf.fs / 2 + (pico + 0.5) * bin;
    }
  }
  // Las marcas siguen la señal que se ve (también PMR, cuya rejilla va desplazada).
  const res = estado.modo === 'am' ? amRes : nfmRes;
  const ppm = Number.isFinite(res?.ppmReloj) ? res.ppmReloj : 0;
  enviar({ c: 'sonda', f: Math.round(f / (1 - ppm * 1e-6) / 100) * 100 });
}

function preparaRF() {
  const mandos = $('mandosBarrido');
  if (mandos && !mandos.dataset.listo) {
    mandos.dataset.listo = '1';
    $('bCentrarBanda').onclick = () => {
      if (!estado || !estado.funcionando || estado.esFichero) return;
      rf.fcPedido = null;
      enviar({ c: 'centrar' });
    };
    for (const b of mandos.querySelectorAll('[data-b-zoom]')) b.onclick = () => {
      const f = Number(b.dataset.bZoom);
      if (estado && estado.modo === 'barrido') zoomBarrido(f);
      else zoomRF(f);
    };
    for (const b of mandos.querySelectorAll('[data-b-mover]')) b.onclick = () => {
      const f = Number(b.dataset.bMover);
      if (estado && estado.modo === 'barrido') moverBarrido(f);
      else moverVentanaRF(f);
    };
  }
  $('bVigilarSondas').onclick = () => {
    if (!estado || estado.modo !== 'am') return;
    enviar({ c: 'vigilar', v: !estado.sondas.activo });
  };
  const lienzo = $('cRF');
  const fx = e => e.clientX - lienzo.getBoundingClientRect().left;
  const fy = e => e.clientY - lienzo.getBoundingClientRect().top;
  lienzo.addEventListener('mousedown', e => {
    // en el barrido, la franja de arriba es el mapa: se arrastra la ventana o se centra con un clic
    if (estado && estado.modo === 'barrido' && mapaAbajo(fx(e), fy(e), lienzo.clientWidth)) { e.preventDefault(); return; }
    cursorRF.abajo = fx(e); cursorRF.arrastrando = false;
  });
  window.addEventListener('mousemove', e => {
    if (mapaMover(fx(e))) return;
    if (cursorRF.abajo !== null) {
      const d = fx(e) - cursorRF.abajo;
      if (!cursorRF.arrastrando && Math.abs(d) >= 6 && estado && estado.funcionando && !estado.esFichero && estado.modo !== 'adsb') cursorRF.arrastrando = true;
      // en el barrido, arrastrar marca el trozo que se acerca; en los demás modos, mueve la banda
      if (cursorRF.arrastrando && estado.modo === 'barrido') { cursorRF.selX = clamp(fx(e), 0, lienzo.clientWidth); sucio.rf = true; }
      else if (cursorRF.arrastrando) { cursorRF.arrastre = d; sucio.rf = true; }
    }
  });
  lienzo.addEventListener('mousemove', e => { cursorRF.x = fx(e); sucio.rf = true; });
  lienzo.addEventListener('mouseleave', () => { cursorRF.x = null; sucio.rf = true; });
  window.addEventListener('mouseup', e => {
    if (mapaArriba(fx(e))) return;
    if (cursorRF.abajo === null) return;
    const w = lienzo.clientWidth;
    if (cursorRF.arrastrando && estado && estado.modo === 'barrido') {
      const f0 = rf.fc - rf.fs / 2;
      if (rf.fs > 0 && w > 0 && cursorRF.selX !== null) acercarBarrido(f0 + cursorRF.abajo / w * rf.fs, f0 + cursorRF.selX / w * rf.fs);
    } else if (cursorRF.arrastrando) {
      // arrastrar mueve la banda: el HackRF se resintoniza al soltar
      if (rf.fs > 0 && w > 0) {
        const nuevo = Math.round(clamp(rf.fc - cursorRF.arrastre / w * rf.fs, 1e6, 6e9) / 1e5) * 1e5;
        if (Math.abs(nuevo - rf.fc) >= 1) {
          cursorRF.arrastrePendiente = { px: cursorRF.arrastre, fc: rf.fc, t: performance.now() };
          rf.fcPedido = nuevo; rf.tPedido = performance.now();
          enviar({ c: 'mover', centro: nuevo });
        }
      }
    } else if (e.target === lienzo && rf.fs > 0 && estado) {
      const f = rf.fc - rf.fs / 2 + fx(e) / w * rf.fs;
      if (e.shiftKey && estado.modo === 'am') {
        marcarSonda(f, fy(e), w, lienzo.clientHeight);
      } else if (e.altKey && estado.modo !== 'adsb' && estado.modo !== 'barrido') {
        // ⌥: sintonizar exacto (a 1 kHz en FM y a 100 Hz en AM y NFM), sin ficha
        const rejilla = estado.modo !== 'fm' ? 100 : 1000;
        enviar({ c: 'sintonizar', f: Math.round(Math.round(f / rejilla) * rejilla) });
      } else {
        // la ficha de la señal: sintoniza si es de este modo (en la rejilla del paso) y, si es de otro, ofrece escucharla
        const r = $('panelRF').getBoundingClientRect();
        clicEnSenal(e.clientX - r.left, e.clientY - r.top, f);
      }
    }
    cursorRF.abajo = null; cursorRF.arrastrando = false; cursorRF.arrastre = 0; cursorRF.selX = null; sucio.rf = true;
  });
}

// ---------------------------------------------------------------------------------------------- instantáneas de la emisora
const densidades = {};
const mpx = { lienzo: null, g: null, fila: 0, linea: null, ancho: 512, alto: 220 };
const textoUTF8 = new TextDecoder();

function densidad(id, datos, ancho, alto) {
  let d = densidades[id];
  if (!d || d.ancho !== ancho || d.alto !== alto) {
    const lienzo = document.createElement('canvas');
    lienzo.width = ancho; lienzo.height = alto;
    const g = lienzo.getContext('2d');
    const img = g.createImageData(ancho, alto);
    d = densidades[id] = { lienzo, g, img, u: new Uint32Array(img.data.buffer), ancho, alto };
  }
  const lut = LUT_DENSIDAD[id], u = d.u, total = ancho * alto, fondo = lut[0];
  let k = 0;
  for (let i = 0; i < datos.length && k < total;) {
    const b = datos[i++];
    if (b) u[k++] = lut[b];
    else { const n = datos[i++]; for (let j = 0; j < n && k < total; j++) u[k++] = fondo; }
  }
  while (k < total) u[k++] = fondo;
  d.g.putImageData(d.img, 0, 0);
}

function filasMPX(v, ancho, filas) {
  if (!mpx.lienzo) {
    mpx.lienzo = document.createElement('canvas');
    mpx.lienzo.width = mpx.ancho; mpx.lienzo.height = mpx.alto;
    mpx.g = mpx.lienzo.getContext('2d');
    const img = mpx.g.createImageData(mpx.ancho, mpx.alto);
    new Uint32Array(img.data.buffer).fill(INFERNO[0]);
    mpx.g.putImageData(img, 0, 0);
    mpx.linea = mpx.g.createImageData(mpx.ancho, 1);
    mpx.fila = mpx.alto - 1;
  }
  const u = new Uint32Array(mpx.linea.data.buffer), minDB = -95, maxDB = -15, esc = 255 / (maxDB - minDB);
  for (let f = 0; f < filas; f++) {
    const base = f * ancho;
    for (let c = 0; c < mpx.ancho; c++) {
      const a = Math.floor(c * ancho / mpx.ancho), b = Math.max(a + 1, Math.floor((c + 1) * ancho / mpx.ancho));
      let m = -400;
      for (let k = a; k < Math.min(b, ancho); k++) if (v[base + k] > m) m = v[base + k];
      u[c] = INFERNO[clamp(Math.trunc((m - minDB) * esc), 0, 255)];
    }
    mpx.g.putImageData(mpx.linea, 0, mpx.fila);
    mpx.fila = (mpx.fila - 1 + mpx.alto) % mpx.alto;
  }
}

/// Mensaje de un módulo: u8 5, u8 0, u16 largo del id, u32 largo del JSON, id, JSON y los bloques de siempre.
function nuevoModulo(buf) {
  const dv = new DataView(buf);
  const li = dv.getUint16(2, true), lj = dv.getUint32(4, true);
  const id = textoUTF8.decode(new Uint8Array(buf, 8, li));
  const j = JSON.parse(textoUTF8.decode(new Uint8Array(buf, 8 + li, lj)));
  let p = (8 + li + lj + 3) & ~3;
  while (p + 12 <= buf.byteLength) {
    const b = dv.getUint8(p), tipo = dv.getUint8(p + 1), ancho = dv.getUint16(p + 2, true), alto = dv.getUint16(p + 4, true);
    const n = dv.getUint32(p + 8, true);
    p += 12;
    if (tipo === 0) bloques[b] = { v: new Float32Array(buf, p, n / 4), ancho, alto };
    else if (tipo === 1) densidad(b, new Uint8Array(buf, p, n), ancho, alto);
    else bloques[b] = { u8: new Uint8Array(buf, p, n) };
    p = (p + n + 3) & ~3;
  }
  if (id === 'fm.mpx' && bloques[15]) { filasMPX(bloques[15].v, bloques[15].ancho, bloques[15].alto); delete bloques[15]; }
  if (id === 'fm.resumen') { emisora = j; pintarCabeceras(); }
  else if (id === 'am.resumen') { amRes = j; pintarCabecerasAM(); }
  else if (id === 'nfm.resumen') { nfmRes = j; pintarCabecerasNFM(); }
  else if (id === 'ysf.ojo') { ysfOjo = j; }
  else if (id === 'ysf.tramas') { ysfTramas = j; sucio.html = true; }
  else if (id === 'ysf.vocoder') { ysfVocoder = j; }
  else if (id.startsWith('adsb.')) alModuloADSB(id, j);
  else if (id === 'cadena') { cadenaDatos = j; sucio.html = true; }
  else if (id === 'barrido.panorama') { if (bloques[70]) nuevoPanorama(bloques[70].v, j); }
  else if (id === 'barrido.resumen') { barridoRes = j; pintarCabecerasBarrido(); sucio.html = true; }
  sucio.vista = true;
}

const serieDe = id => bloques[id] ? bloques[id].v : null;

// ---------------------------------------------------------------------------------------------- paneles de la emisora
function panelCanal(g, w, h, e) {
  const lado = Math.max(20, Math.min(h * 0.56, (w - 132) / 2));
  const iq = (r, d) => {
    imagen(g, d && d.lienzo, r);
    const esc = r.w / 3.8, cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    g.beginPath(); g.arc(cx, cy, esc, 0, 2 * Math.PI);
    g.strokeStyle = col([148, 161, 179], 0.35); g.lineWidth = 0.7; g.setLineDash([3, 3]); g.stroke(); g.setLineDash([]);
    linea(g, r.x, cy, r.x + r.w, cy, C.reticula, 0.5);
    linea(g, cx, r.y, cx, r.y + r.h, C.reticula, 0.5);
    marco(g, r);
  };
  iq({ x: 0, y: 0, w: lado, h: lado }, densidades[1]);
  zona(g, 0, 0, lado, lado + 12, 'fm.canal/iq.entrada');
  texto(g, 'entrada', lado / 2, lado + 2, C.texto2, F.eje10, 'tc');
  iq({ x: lado + 6, y: 0, w: lado, h: lado }, densidades[2]);
  zona(g, lado + 6, 0, lado, lado + 12, 'fm.canal/iq.salida');
  texto(g, e.cmaActivo ? 'salida del CMA' : 'CMA apagado', lado + 6 + lado / 2, lado + 2, e.cmaActivo ? C.canal : C.texto2, F.eje10, 'tc');
  const x = 2 * lado + 18;
  let y = 0;
  texto(g, 'J = E[(|y|²−1)²]', x, y, C.texto2, F.eje10); y += 16;
  medida(g, 'entrada', Fmt.n(e.costeAntes, 4), x, y); y += 16;
  medida(g, 'salida', Fmt.n(e.costeDespues, 4), x, y, C.canal); y += 22;
  medida(g, 'nivel', Fmt.n(e.nivelCanalDB, 1) + ' dBFS', x, y); y += 16;
  medida(g, 'desv. pico', Fmt.n(e.desviacionPico, 1) + ' kHz', x, y); y += 16;
  medida(g, 'filtro', Fmt.n(e.anchoCanal / 1000, 0) + ' kHz', x, y);
  const yb = lado + 18, hb = h - yb - 1, wb = (w - 6) / 2;
  if (hb < 20) return;
  // coeficientes |w_j|
  const coef = serieDe(10);
  const r1 = { x: 0, y: yb, w: wb, h: hb };
  zonaR(g, r1, 'fm.canal/w');
  if (coef && coef.length > 1) {
    const n = coef.length, tus = 1e6 / e.fsCanal;
    reticula(g, r1, -e.cmaCentro * tus, (n - 1 - e.cmaCentro) * tus, -40, 5,
      [[0, '0'], [25, '25'], [50, '50 µs']], [[0, '0 dB'], [-20, '−20'], [-40, '']]);
    texto(g, '|w_j|', r1.x + r1.w - 2, r1.y + 1, C.texto2, F.eje10, 'tr');
    for (let j = 0; j < n; j++) {
      const px = r1.x + j / (n - 1) * r1.w;
      const v = clamp(coef[j], -40, 5);
      const py = r1.y + r1.h - (v + 40) / 45 * r1.h;
      linea(g, px, r1.y + r1.h, px, py, col(C.canal, 0.8), 1.5);
      g.beginPath(); g.arc(px, py, 1.8, 0, 2 * Math.PI); g.fillStyle = col(C.canal); g.fill();
    }
  }
  // canal estimado 1/|W(f)|
  const r2 = { x: wb + 6, y: yb, w: wb, h: hb };
  zonaR(g, r2, 'fm.canal/canal');
  const mitad = e.fsCanal / 2 / 1000;
  reticula(g, r2, -mitad, mitad, -15, 10, [[-100, '−100'], [0, '0'], [100, '100 kHz']], [[0, '0 dB'], [-10, '−10']]);
  texto(g, '1/|W(f)|', r2.x + r2.w - 2, r2.y + 1, C.texto2, F.eje10, 'tr');
  const a = e.anchoCanal / 2 / 1000;
  const xa = r2.x + (-a + mitad) / (2 * mitad) * r2.w, xb = r2.x + (a + mitad) / (2 * mitad) * r2.w;
  g.fillStyle = col(C.canal, 0.06); g.fillRect(xa, r2.y, xb - xa, r2.h);
  serie(g, serieDe(11), r2, -15, 10, C.canal, 1.2);
}

function panelMPX(g, w, h, e) {
  const fmax = e.fsCanal / 2 / 1000;
  const rEsp = { x: 0, y: 0, w, h: h * 0.5 };
  const rCas = { x: 0, y: rEsp.h + 2, w, h: h - rEsp.h - 2 };
  dibujarAnillo(g, mpx.lienzo, mpx.fila, mpx.alto, rCas);
  zonaR(g, rEsp, 'fm.mpx/espectro');
  zonaR(g, rCas, 'fm.mpx/cascada');
  const X = khz => khz / fmax * w;
  for (const [a, b, c, nombre] of [[0.03, 15, C.suma, 'L+R'], [23, 53, C.diferencia, 'L−R'], [54.6, 59.4, C.rds, 'RDS']]) {
    g.fillStyle = col(c, 0.22); g.fillRect(X(a), rEsp.y, X(b) - X(a), 12);
    texto(g, nombre, X(a) + 3, rEsp.y, c, `500 9.5px ${SANS}`);
  }
  const rT = { x: 0, y: 14, w, h: rEsp.h - 14 };
  const marcasX = [];
  for (let f = 0; f <= fmax; f += 19) marcasX.push([f, `${f} kHz`]);
  reticula(g, rT, 0, fmax, -100, -10, marcasX, [[-20, '−20 dB'], [-40, '−40'], [-60, '−60'], [-80, '−80']]);
  for (const [f, c] of [[19, C.piloto], [38, C.diferencia], [57, C.rds]]) linea(g, X(f), 14, X(f), h, col(c, 0.45), 0.8, [2, 3]);
  serie(g, serieDe(14), rT, -100, -10, C.suma, 1, col(C.suma, 0.10));
}

function panelPiloto(g, w, h, e) {
  const filas = [
    [null, ['coherencia', Fmt.n(e.pilotoCoherencia, 3)]],
    [['f', Fmt.n(e.pilotoFrecuencia, 3) + ' Hz'], ['Δ', Fmt.s(e.pilotoFrecuencia - 19000, 3) + ' Hz']],
    [['inyección', Fmt.n(100 * e.pilotoAmplitud, 1) + ' % · ' + Fmt.n(75 * e.pilotoAmplitud, 1) + ' kHz'], ['jitter', Fmt.n(e.pilotoJitter, 2) + '° rms']],
    [['estéreo', Fmt.n(100 * e.mezclaEstereo, 0) + ' %'], ['Bn', Fmt.n(e.pllAnchoBanda, 0) + ' Hz · ζ 0,707']],
  ];
  // anchos de las dos columnas de medidas: el fasor se queda con lo que sobra (como el aspectRatio de SwiftUI)
  const anchoMedida = (m) => { g.font = F.etiqueta; const a = g.measureText(m[0]).width + 4; g.font = F.numero; return a + g.measureText(m[1]).width; };
  let c2 = 90, c3 = 0;
  for (const [a, b] of filas) { if (a) c2 = Math.max(c2, anchoMedida(a)); c3 = Math.max(c3, anchoMedida(b)); }
  c2 += 12;
  const lado = Math.max(60, Math.min(h, w - c2 - c3 - 8));
  // fasor z = LPF{x·e^{−jθ}}
  const cx = lado / 2, cy = lado / 2, rad = lado / 2 - 6;
  g.beginPath(); g.arc(cx, cy, rad, 0, 2 * Math.PI); g.strokeStyle = C.reticula; g.lineWidth = 1; g.stroke();
  linea(g, cx - rad, cy, cx + rad, cy, C.reticula, 0.5);
  linea(g, cx, cy - rad, cx, cy + rad, C.reticula, 0.5);
  const fr = serieDe(16), fi = serieDe(17);
  if (fr && fi && fr.length > 1) {
    const n = Math.min(fr.length, fi.length);
    for (let k = 0; k < n; k++) {
      g.beginPath(); g.arc(cx + fr[k] * rad, cy - fi[k] * rad, 1.2, 0, 2 * Math.PI);
      g.fillStyle = col(C.piloto, 0.08 + 0.6 * k / n); g.fill();
    }
    linea(g, cx, cy, cx + fr[n - 1] * rad, cy - fi[n - 1] * rad, C.piloto, 2);
  }
  texto(g, 'z = LPF{x·e^{−jθ}}', 2, 0, C.texto2);
  zona(g, 0, 0, lado, lado, 'fm.piloto/fasor');
  const x = lado + 8, an = w - x;
  const altoRejilla = 4 * 16;
  const rErr = { x, y: 0, w: an, h: Math.max(20, h - altoRejilla - 5) };
  const lim = e.pilotoEnganchado ? 20 : 180;
  reticula(g, rErr, 0, 2, -lim, lim, [[0, '−2 s'], [1, '−1 s'], [2, '']], [[lim * 0.5, `${lim / 2}°`], [0, '0°'], [-lim * 0.5, '']]);
  texto(g, 'error de fase', rErr.x + rErr.w - 2, rErr.y + 1, C.texto2, F.eje10, 'tr');
  serie(g, serieDe(18), rErr, -lim, lim, C.piloto, 1);
  zonaR(g, rErr, 'fm.piloto/error');
  let y = rErr.h + 6;
  for (const [a, b] of filas) {
    if (a) medida(g, a[0], a[1], x, y);
    else {
      luz(g, x, y + 2, e.pilotoEnganchado, C.piloto);
      texto(g, e.pilotoEnganchado ? 'enganchado' : 'buscando', x + 12, y, e.pilotoEnganchado ? C.texto : C.texto2, F.etiqueta);
      zona(g, x, y - 1, 90, 14, 'fm.estereo');
    }
    medida(g, b[0], b[1], x + c2, y);
    y += 16;
  }
}

function panelRelojes(g, w, h, e) {
  const lado = Math.max(20, Math.min(h - 22, w * 0.45));
  const xR = w - lado;
  // goniómetro
  const r = { x: xR, y: 0, w: lado, h: lado };
  imagen(g, densidades[6] && densidades[6].lienzo, r);
  zonaR(g, r, 'fm.relojes/gonio');
  linea(g, r.x + r.w / 2, r.y, r.x + r.w / 2, r.y + r.h, C.reticula, 0.5);
  linea(g, r.x, r.y, r.x + r.w, r.y + r.h, C.reticula, 0.5, [2, 3]);
  linea(g, r.x + r.w, r.y, r.x, r.y + r.h, C.reticula, 0.5, [2, 3]);
  texto(g, 'M', r.x + r.w / 2 + 3, r.y + 1);
  texto(g, 'L', r.x + 3, r.y + 1);
  texto(g, 'R', r.x + r.w - 3, r.y + 1, C.eje, F.eje10, 'tr');
  marco(g, r);
  // niveles L/R
  const rn = { x: xR, y: lado + 2, w: lado, h: 18 };
  zonaR(g, rn, 'fm.relojes/niveles');
  [['L', e.nivelL], ['R', e.nivelR]].forEach(([nombre, v], k) => {
    const y = rn.y + k * rn.h / 2 + 1, hh = rn.h / 2 - 3;
    const frac = clamp((v + 50) / 50, 0, 1);
    texto(g, nombre, rn.x, y - 1);
    g.fillStyle = col(C.audio, 0.7); g.fillRect(rn.x + 10, y, (rn.w - 10) * frac, hh);
    g.strokeStyle = C.borde; g.lineWidth = 0.5; g.strokeRect(rn.x + 10, y, rn.w - 10, hh);
  });
  // relojes
  const an = xR - 8;
  texto(g, 'Error del reloj del HackRF', 0, 0, C.texto2, F.etiqueta);
  const nRDS = estado ? estado.emisoras.filter(x => x.rds).length : 0;
  const filas = [
    ['portadora', Fmt.s(e.desvioPortadoraHz, 0) + ' Hz', e.ppmPortadora, C.canal],
    ['piloto', Fmt.s(e.pilotoFrecuencia - 19000, 3) + ' Hz', e.ppmPiloto, C.piloto],
    ['RDS', Fmt.s(e.tasaChip - 2375, 3) + ' Hz', e.ppmRDS, C.rds],
    ['banda', `${nRDS} portad.`, estado ? estado.ppmConsenso : null, C.texto],
  ];
  g.font = F.etiqueta;
  const c1 = Math.max(...filas.map(f => g.measureText(f[0]).width)) + 6;
  g.font = F.numero;
  const c2 = c1 + Math.max(...filas.map(f => g.measureText(f[1]).width)) + 6;
  let y = 19;
  for (const [que, valor, ppm, c] of filas) {
    texto(g, que, 0, y, c, F.etiqueta);
    texto(g, valor, c1, y + 0.5, C.texto2, F.numero);
    texto(g, Fmt.s(ppm, 1) + ' ppm', c2, y + 0.5, C.texto, F.numero);
    y += 16;
  }
  zona(g, 0, 0, an, y + 40, 'fm.relojes/tabla');
  parrafo(g, 'Mediana de las portadoras: ± ' + Fmt.n(estado ? estado.ppmDispersion : null, 1) +
    ' ppm (MAD). Piloto y RDS van con el reloj del codificador de cada emisora.', 0, y + 4, an, 13, C.texto2, `10px ${SANS}`, 3);
}

function constelacion(g, r, d) {
  imagen(g, d && d.lienzo, r);
  const esc = r.w / 4.4, cx = r.x + r.w / 2, cy = r.y + r.h / 2;
  linea(g, r.x, cy, r.x + r.w, cy, C.reticula, 0.5);
  linea(g, cx, r.y, cx, r.y + r.h, C.reticula, 0.5);
  for (const s of [-1, 1]) {
    g.beginPath(); g.arc(cx + s * esc, cy, 3, 0, 2 * Math.PI);
    g.strokeStyle = col([148, 161, 179], 0.6); g.lineWidth = 0.8; g.stroke();
  }
  marco(g, r);
}

function panelCostas(g, w, h, e) {
  const lado = Math.max(20, Math.min(h * 0.62, (w - 12) / 3));
  constelacion(g, { x: 0, y: 0, w: lado, h: lado }, densidades[3]);
  zona(g, 0, 0, lado, lado + 12, 'fm.costas/antes');
  texto(g, 'antes del Costas', lado / 2, lado + 2, C.texto2, F.eje10, 'tc');
  constelacion(g, { x: lado + 6, y: 0, w: lado, h: lado }, densidades[4]);
  zona(g, lado + 6, 0, lado, lado + 12, 'fm.costas/despues');
  texto(g, 'después', lado + 6 + lado / 2, lado + 2, C.rds, F.eje10, 'tc');
  const x = 2 * lado + 18;
  let y = 0;
  medida(g, 'mezcla', e.mezclaCoherente ? '3θ' : 'NCO libre', x, y); y += 16;
  medida(g, 'MER', Fmt.n(e.mer, 1) + ' dB', x, y); y += 16;
  medida(g, 'cos 2φ', Fmt.n(e.bloqueoCostas, 3), x, y); y += 18;
  texto(g, '∠RDS − ∠3·piloto', x, y, C.texto2, F.etiqueta);
  zona(g, x, y - 1, w - x, 50, 'fm.costas/relacion'); y += 15;
  texto(g, e.relacionFasePiloto === null ? '—' : Fmt.s(e.relacionFasePiloto, 1) + '°', x, y, C.rds, F.numeroGrande); y += 18;
  texto(g, 'norma: 0° o ±90°, ±10°', x, y, C.texto2, `10px ${SANS}`);
  const r = { x: 0, y: lado + 18, w, h: h - lado - 19 };
  if (r.h < 16) return;
  reticula(g, r, 0, 1, -180, 180, [], [[90, '90°'], [0, '0°'], [-90, '−90°']]);
  texto(g, 'fase del NCO del Costas', r.x + r.w - 2, r.y + 1, C.texto2, F.eje10, 'tr');
  zonaR(g, r, 'fm.costas/fase');
  serie(g, serieDe(21), r, -180, 180, C.rds, 1);
}

function panelGardner(g, w, h, e) {
  const anD = Math.min(190, w * 0.45);
  const r = { x: 0, y: 0, w: w - anD - 8, h };
  imagen(g, densidades[5] && densidades[5].lienzo, r);
  const x1 = r.x + r.w / 2;
  linea(g, x1, r.y, x1, r.y + r.h, col([148, 161, 179], 0.5), 0.7, [3, 3]);
  linea(g, r.x, r.y + r.h / 2, r.x + r.w, r.y + r.h / 2, C.reticula, 0.5);
  texto(g, '−T', r.x + 3, r.y + r.h - 13);
  texto(g, '0', x1 + 3, r.y + r.h - 13);
  texto(g, '+T', r.x + r.w - 3, r.y + r.h - 13, C.eje, F.eje10, 'tr');
  texto(g, 'ojo de chips (2375 Bd)', r.x + 3, r.y + 1, C.texto2);
  zonaR(g, r, 'fm.gardner/ojo');
  marco(g, r);
  const x = w - anD, hh = (h - 22) / 2;
  const r1 = { x, y: 0, w: anD, h: hh };
  reticula(g, r1, 0, 1, -2, 2, [], [[0, '0']]);
  texto(g, 'salida del detector', r1.x + r1.w - 2, r1.y + 1, C.texto2, F.eje10, 'tr');
  zonaR(g, r1, 'fm.gardner/detector');
  serie(g, serieDe(19), r1, -2, 2, col(C.rds, 0.85), 0.8);
  const r2 = { x, y: hh + 4, w: anD, h: hh };
  const ppm = serieDe(20);
  let m = 0;
  if (ppm && ppm.length) { for (const v of ppm) m += v; m /= ppm.length; }
  const lim = 400;
  reticula(g, r2, 0, 1, m - lim, m + lim, [], [[m, Fmt.s(m, 0) + ' ppm']]);
  texto(g, 'frecuencia de chip estimada', r2.x + r2.w - 2, r2.y + 1, C.texto2, F.eje10, 'tr');
  zonaR(g, r2, 'fm.gardner/periodo');
  serie(g, ppm, r2, m - lim, m + lim, C.rds, 1);
  const y = 2 * hh + 8;
  const a = medida(g, 'chip', Fmt.n(e.tasaChip, 3) + ' Bd', x, y);
  medida(g, 'bifase', Fmt.n(e.confianzaBifase, 2) + '×', x + a + 8, y);
}

function panelBloques(g, w, h, e) {
  const bits = bloques[22] ? bloques[22].u8 : new Uint8Array(0);
  const altoFila = 15;
  const filas = Math.max(1, Math.floor(h / altoFila));
  const marcas = e.marcas.slice(-filas);
  const n = bits.length;
  const anchoBit = Math.min(9, (w - 128 - 90) / 27);
  marcas.slice().reverse().forEach((m, k) => {
    const y = k * altoFila;
    const color = m[2] === 0 ? C.bien : (m[2] === 1 ? C.aviso : C.mal);
    texto(g, m[1], 0, y + 1, color, `600 10px ${MONO}`);
    let info = 0;
    for (let b = 0; b < 26; b++) {
      const local = n - 1 - (e.indiceBit - (m[0] + b));
      if (local < 0 || local >= n) continue;
      const v = bits[local];
      if (b < 16) info = (info << 1) | v;
      const x = 22 + b * anchoBit + (b >= 16 ? 4 : 0);
      const base = b < 16 ? [148, 161, 179] : C.rds;
      g.fillStyle = col(base, v === 1 ? 0.9 : 0.15);
      g.fillRect(x, y + 3, anchoBit - 1.5, altoFila - 6);
    }
    const xHex = 22 + 26 * anchoBit + 10;
    texto(g, m[2] === 2 ? 'síndrome ≠ ' + m[1] : (info & 0xFFFF).toString(16).toUpperCase().padStart(4, '0'), xHex, y + 1,
      m[2] === 2 ? C.mal : C.texto, F.numero);
  });
  if (!marcas.length) texto(g, 'buscando el sincronismo de bloque…', 4, 4, C.texto2, F.etiqueta);
  zona(g, 0, 0, w - 124, h, 'fm.bloques/bits');
  // grupos
  const r = { x: w - 120, y: 0, w: 120, h };
  const rec = e.rds.recuento;
  texto(g, `grupos (${e.rds.grupos})`, r.x, 0, C.texto2, F.etiqueta);
  zonaR(g, r, 'fm.bloques/grupos');
  const total = Math.max(1, ...rec.map(x => x[1]));
  const nf = Math.min(rec.length, Math.floor((h - 16) / 13));
  for (let k = 0; k < nf; k++) {
    const [tipo, cuenta] = rec[k];
    const y = 16 + k * 13;
    texto(g, tipo, r.x, y, C.texto, F.numero);
    const an = (r.w - 62) * cuenta / total;
    g.fillStyle = col(C.rds, 0.7); g.fillRect(r.x + 30, y + 2, Math.max(1, an), 8);
    texto(g, String(cuenta), r.x + 34 + an, y, C.texto2, F.eje10);
  }
}

function panelDatos(g, w, h, e) {
  const r = e.rds;
  let tam = 30;
  g.font = `600 ${tam}px ${MONO}`;
  const anchoPI = 110;
  while (tam > 15 && g.measureText(r.psVisible).width > w - anchoPI - 12) { tam -= 1; g.font = `600 ${tam}px ${MONO}`; }
  texto(g, r.psVisible, 0, 0, C.texto, `600 ${tam}px ${MONO}`);
  zona(g, 0, 0, g.measureText(r.psVisible).width, tam, 'fm.datos/ps');
  const xPI = Math.min(w - anchoPI, g.measureText(r.psVisible).width + 12);
  texto(g, 'PI ' + (r.pi || '—'), xPI, 4, C.texto, F.numeroGrande);
  texto(g, r.pty || '—', xPI, 21, C.texto2, F.etiqueta);
  zona(g, xPI, 0, anchoPI, 34, 'fm.datos/pi');
  let y = Math.max(tam, 34) + 8;
  const yRT = y;
  y += 17 * parrafo(g, r.rt || '—', 0, y, w, 17, C.texto, `13px ${MONO}`, 2) + 6;
  zona(g, 0, yRT, w, y - yRT - 4, 'fm.datos/rt');
  let x = 0;
  x += medida(g, 'TP', r.tp ? 'sí' : 'no', x, y) + 12;
  x += medida(g, 'TA', r.ta ? 'sí' : 'no', x, y) + 12;
  medida(g, 'hora', r.hora || '—', x, y);
  y += 20;
  if (r.afs.length) parrafo(g, 'AF  ' + r.afs.map(f => f.toFixed(1)).join('  '), 0, y, w, 14, C.texto2, F.numero, 2);
  zona(g, 0, y, w, 30, 'fm.datos/af');
}

/// Lo de la emisora que va en las cabeceras y en la barra (texto, no lienzo).
function pintarCabeceras() {
  const e = emisora;
  $('tPS').textContent = e && e.rds.nombre ? e.rds.nombre : '········';
  $('luzEstereo').classList.toggle('on', !!(e && e.pilotoEnganchado));
  $('luzRDS').classList.toggle('on', !!(e && e.rds.sincronizado));
  if (modo === 'fm' || !modo) $('tNivel').textContent = e ? Fmt.n(e.nivelCanalDB, 0) + ' dBFS' : '— dBFS';
  const hay = id => document.getElementById(id);
  if (hay('tDesvPico')) $('tDesvPico').textContent = e ? Fmt.n(e.desviacionPico, 1) + ' kHz' : '—';
  if (e && hay('tBLER')) {
    const b = e.rds.bler;
    const t = $('tBLER');
    t.textContent = Fmt.n(100 * b, 1) + ' %';
    t.style.color = b < 0.05 ? C.bien : (b < 0.3 ? C.aviso : C.mal);
    $('tCorregidos').textContent = `${e.rds.corregidos} (${e.rds.bitsCorregidos} bits)`;
  }
  if (hay('luzSincro')) {
    $('luzSincro').classList.toggle('on', !!(e && e.rds.sincronizado));
    $('tSincro').textContent = e && e.rds.sincronizado ? 'sincronizado' : 'sin sincronismo';
  }
}

/// Lo de la AM que va en la barra.
function pintarCabecerasAM() {
  const a = amRes;
  $('luzPortadora').classList.toggle('on', !!(a && a.enganchado));
  $('tDetector').textContent = a ? (a.silenciado ? 'silenciado' : (a.usandoSincrono ? 'síncrono' : 'envolvente')) +
    (a.cnrDB !== null ? ` · C/N ${Fmt.n(a.cnrDB, 0)} dB` : '') : '—';
  if (modo === 'am') $('tNivel').textContent = a ? Fmt.n(a.nivelDB, 0) + ' dBFS' : '— dBFS';
  if (document.querySelector('[data-mod="mejora"]')) sucio.html = true;
}

/// Lo de la FM estrecha que va en la barra.
function pintarCabecerasNFM() {
  const a = nfmRes, ch = estado?.canales;
  const multi = !!(ch && ch.escuchando > 1);
  const abierto = ch?.silencio ? false : multi ? ch.abiertos > 0 : !!(a && a.abierto);
  $('luzAbierto').classList.toggle('on', abierto);
  $('tSubtono').textContent = a ? (a.subtono ? `subtono ${Fmt.n(a.subtono, 1)} Hz · ` : '') + `quieting ${Fmt.n(a.quieting, 0)} dB` : '—';
  if (document.querySelector('[data-mod="mejora"]')) sucio.html = true;
  const bC4 = $('bC4FMBadge');
  if (bC4) {
    const c4Ch = (ch?.lista || []).find(x => x.c4fm);
    if (a && a.ysfActivo) {
      const ruta = a.ysfOrigen ? `${a.ysfOrigen}${a.ysfRepetidor ? ' → ' + a.ysfRepetidor : ''}` : a.ysfModo;
      bC4.textContent = `C4FM · ${ruta}${a.ysfAudio ? '' : ' (crudo)'}`;
      bC4.classList.toggle('crudo', !a.ysfAudio);
      bC4.hidden = false;
    } else if (c4Ch) {
      bC4.textContent = `C4FM · ${c4Ch.nombre}${c4Ch.indicativo ? ' · ' + c4Ch.indicativo : ''}`;
      bC4.classList.remove('crudo');
      bC4.hidden = false;
    } else {
      bC4.hidden = true;
    }
  }
  if (modo === 'nfm') $('tNivel').textContent = a ? Fmt.n(a.nivelDB, 0) + ' dBFS' : '— dBFS';
}

// ---------------------------------------------------------------------------------------------- módulos de la banda FM y comunes
const ordenTabla = { campo: 'f', asc: true };
const esc = s => String(s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const medidaHTML = (etq, val, color, clave = etq) =>
  `<span class="medida" data-ayuda="${clave}"><span class="etq">${etq}</span><span class="num"${color ? ` style="color:${color}"` : ''}>${val}</span></span>`;

function pintarTabla(el) {
  const tabla = el.querySelector('table');
  if (!estado) { tabla.tBodies[0].innerHTML = ''; return; }
  const es = estado.emisoras.slice();
  const { campo, asc } = ordenTabla;
  es.sort((a, b) => {
    const x = a[campo], y = b[campo];
    const r = typeof x === 'string' ? x.localeCompare(y) : (x ?? -Infinity) - (y ?? -Infinity);
    return asc ? r : -r;
  });
  el.querySelector('.titulo').textContent = `Todas las emisoras a la vez · ${es.length} monitores (${es.filter(e => e.rds).length} con RDS)`;
  const filas = es.map(e => {
    const bler = !e.rds ? C.texto2 : (e.bler < 0.05 ? C.bien : (e.bler < 0.3 ? C.aviso : C.mal));
    let fase = C.texto2;
    if (e.fasePiloto !== null) { const a = Math.abs(e.fasePiloto); fase = Math.min(a, Math.abs(a - 90)) <= 10 ? C.bien : C.aviso; }
    const sint = Math.abs(e.f - estado.frecuencia) < 50000;
    return `<tr data-f="${Math.round(e.f / 1000) * 1000}"${sint ? ' class="sintonizada"' : ''}>` +
      `<td class="n f">${Fmt.mhz(e.f)}</td><td class="n">${Fmt.n(e.sobreSuelo, 0)}</td>` +
      `<td class="ps">${esc(e.nombre || '—')}</td><td class="n" style="color:${C.texto2}">${e.pi || '—'}</td>` +
      `<td>${esc(e.pty)}</td><td><span class="luz${e.estereo ? ' on' : ''}" style="--c:var(--piloto)"></span></td>` +
      `<td class="n" style="color:${bler}">${e.rds ? Fmt.n(100 * e.bler, 0) + ' %' : '—'}</td>` +
      `<td class="n">${Fmt.n(e.mer, 1)}</td><td class="n">${Fmt.s(e.desvioHz, 0)} Hz · ${Fmt.s(e.ppm, 1)}</td>` +
      `<td class="n">${e.pilotoHz === null ? '—' : Fmt.n(e.pilotoHz, 2)}</td>` +
      `<td class="n" style="color:${fase}">${e.fasePiloto === null ? '—' : Fmt.s(e.fasePiloto, 0) + '°'}</td>` +
      `<td class="rt">${esc(e.rt)}</td></tr>`;
  });
  tabla.tBodies[0].innerHTML = filas.join('');
  for (const th of tabla.tHead.rows[0].cells) th.classList.toggle('activo', th.dataset.campo === campo);
}

function prepararTabla(el) {
  const tabla = el.querySelector('table');
  for (const th of tabla.tHead.rows[0].cells) {
    if (!th.dataset.campo) continue;
    th.addEventListener('click', () => {
      if (ordenTabla.campo === th.dataset.campo) ordenTabla.asc = !ordenTabla.asc;
      else { ordenTabla.campo = th.dataset.campo; ordenTabla.asc = true; }
      pintarTabla(el);
    });
  }
  tabla.tBodies[0].addEventListener('dblclick', e => {
    const tr = e.target.closest('tr');
    if (tr) enviar({ c: 'sintonizar', f: Number(tr.dataset.f) });
  });
}

function pintarFrontal(el) {
  if (!estado) return;
  const f = estado.frontal;
  el.querySelector('.medidas').innerHTML =
    medidaHTML('ADC pico', Fmt.n(f.picoADC, 0) + '/128', f.picoADC >= 127 ? C.mal : null) +
    medidaHTML('rms', Fmt.n(20 * Math.log10(Math.max(f.rmsADC, 1e-3) / 128), 1) + ' dBFS') +
    medidaHTML('recorte', Fmt.n(100 * f.recorte, 4) + ' %', f.recorte > 1e-5 ? C.aviso : null) +
    medidaHTML('continua', Fmt.n(1000 * f.dcI, 1) + ', ' + Fmt.n(1000 * f.dcQ, 1) + ' ‰') +
    medidaHTML('ν̂', Fmt.s(f.nuR * 1000, 2) + Fmt.s(f.nuI * 1000, 2) + 'j ‰') +
    medidaHTML('IRR', Fmt.n(f.irrAntes, 1) + ' → ' + Fmt.n(f.irrDespues, 1) + ' dB') +
    `<span class="medida doble" data-ayuda="ganancia"><span class="etq">ganancia</span><span class="num">LNA ${estado.lna} · VGA ${estado.vga} dB${estado.amp ? ' · amp' : ''}</span></span>`;
}

function pintarSistema(el) {
  if (!estado) return;
  const f = estado.frontal, fm = estado.modo === 'fm';
  el.querySelector('.medidas').innerHTML =
    medidaHTML(fm ? 'hilo emisora' : 'hilo A', Fmt.n(100 * f.cargaA, 0) + ' %') +
    (fm ? medidaHTML('hilo banda', Fmt.n(100 * f.cargaB, 0) + ' %') : medidaHTML('fs', Fmt.n(estado.fs / 1e6, 1) + ' Msps', null, 'sistema/fs')) +
    medidaHTML('desbord. USB', String(f.usb) + (f.usbMax > 0 ? ` (≤${Math.round(f.usbMax / 2)} m.)` : ''), f.usb > 0 ? C.mal : null) +
    medidaHTML('perdidas en DSP', String(Math.round(f.perdidas / 2)), f.perdidas > 0 ? C.aviso : null) +
    medidaHTML('huecos de audio', String(audio.vacios)) + medidaHTML('latencia audio', audio.activo ? Fmt.n(1000 * audio.latencia(), 0) + ' ms' : '—') +
    medidaHTML('señal', Fmt.n(f.tiempoSenal, 0) + ' s') + medidaHTML('navegadores', String(estado.clientes)) +
    (fm ? `<span class="medida doble" data-ayuda="reloj (consenso)"><span class="etq">reloj (consenso)</span><span class="num">${Fmt.s(estado.ppmConsenso, 1)} ± ${Fmt.n(estado.ppmDispersion, 1)} ppm</span></span>`
      : `<span class="medida doble" data-ayuda="reloj (aprendido en AM y NFM)"><span class="etq">reloj (aprendido en AM y NFM)</span><span class="num">${Fmt.s((modo === 'nfm' ? nfmRes : amRes) ? (modo === 'nfm' ? nfmRes : amRes).ppmReloj : estado.am.ppmReloj, 2)} ppm</span></span>`);
}

function panelBanco(g, w, h) {
  const p = estado.pfb;
  const t = document.querySelector('[data-mod="banco"] .num');
  if (t) t.textContent = p.M > 0 ? `M = ${p.M} · D = ${p.M / 2} · K = ${p.K}` : 'no disponible a esta fs';
  const r = { x: 0, y: 0, w, h };
  reticula(g, r, 0, 400, -90, 5, [[0, ''], [100, '100'], [200, '200'], [300, '300 kHz']], [[0, '0 dB'], [-6, ''], [-30, '−30'], [-60, '−60']]);
  zonaR(g, r, 'banco/respuesta');
  if (p.M > 0) {
    texto(g, `prototipo: L = ${p.M * p.K} coef. · ${Fmt.n(p.atenuacion, 0)} dB · canal a ${Fmt.n(p.fsCanal / 1000, 0)} kHz`,
      r.w - 2, 1, C.texto2, F.eje10, 'tr');
    serie(g, p.respuesta, r, -90, 5, C.canal, 1.2);
  }
}

// ---------------------------------------------------------------------------------------------- módulos de la AM
/// Espectro del canal (±fs/2 del punto de mezcla): la portadora, el filtro del canal centrado en ella y la nominal.
function panelAMCanal(g, w, h, a) {
  const v = serieDe(40);
  const lado = 150, r = { x: 0, y: 0, w: w - lado - 10, h };
  const mitad = a.fsCanal / 2 / 1000;
  const marcas = [];
  for (let k = -20; k <= 20; k += 5) if (Math.abs(k) < mitad) marcas.push([k, k === 0 ? '0' : (k > 0 ? '+' : '−') + Math.abs(k) + (k === 20 ? ' kHz' : '')]);
  reticula(g, r, -mitad, mitad, -130, -10, marcas, [[-20, '−20 dBFS'], [-50, '−50'], [-80, '−80'], [-110, '−110']]);
  zonaR(g, r, 'am.canal/espectro');
  const X = khz => r.x + (khz + mitad) / (2 * mitad) * r.w;
  const fp = (a.desvioHz + a.residuoHz) / 1000, an = a.ancho / 2000;
  g.fillStyle = col(C.canal, 0.10); g.fillRect(X(fp - an), r.y, X(fp + an) - X(fp - an), r.h);
  linea(g, X(a.residuoHz / 1000), r.y, X(a.residuoHz / 1000), r.y + r.h, C.eje, 0.8, [2, 3]);
  if (a.hayPortadora) linea(g, X(fp), r.y, X(fp), r.y + r.h, col(C.piloto, 0.8), 1);
  if (v) serie(g, v, r, -130, -10, C.canal, 1, col(C.canal, 0.10));
  texto(g, 'nominal', X(a.residuoHz / 1000) + 3, r.y + 1, C.eje);
  const x = r.w + 10;
  let y = 0;
  medida(g, 'nivel', Fmt.n(a.nivelDB, 1) + ' dBFS', x, y); y += 16;
  medida(g, 'C/N', a.cnrDB === null ? '—' : Fmt.n(a.cnrDB, 1) + ' dB', x, y, C.canal); y += 16;
  medida(g, 'filtro', '±' + Fmt.n(a.ancho / 2000, 1) + ' kHz', x, y); y += 22;
  texto(g, 'canalizador', x, y, C.texto2, F.etiqueta);
  zona(g, x, y - 1, lado, 46, PANEL + '/canalizador'); y += 15;
  texto(g, `↓${a.d1} (${a.coef1} coef.)`, x, y, C.texto, F.numero); y += 14;
  texto(g, `↓5 (${a.coef2} coef.)`, x, y, C.texto, F.numero); y += 14;
  texto(g, `a ${Fmt.n(a.fsCanal / 1000, 2)} kHz`, x, y, C.texto, F.numero); y += 20;
  parrafo(g, 'El filtro del canal va detrás del PLL, centrado donde está de verdad la portadora.', x, y, lado, 13, C.texto2, `10px ${SANS}`, 4);
}

/// Constelación con la portadora en 1 (una raya 1 ± m sobre el eje real si está enganchada) y error de fase del PLL.
function panelAMPortadora(g, w, h, a) {
  const lado = Math.max(40, Math.min(h - 18, w * 0.45));
  const r = { x: 0, y: 0, w: lado, h: lado };
  imagen(g, densidades[41] && densidades[41].lienzo, r);
  const esc = r.w / 4.4, cx = r.x + r.w / 2, cy = r.y + r.h / 2;
  linea(g, r.x, cy, r.x + r.w, cy, C.reticula, 0.5);
  linea(g, cx, r.y, cx, r.y + r.h, C.reticula, 0.5);
  g.beginPath(); g.arc(cx + esc, cy, 3, 0, 2 * Math.PI); g.strokeStyle = col([148, 161, 179], 0.6); g.lineWidth = 0.8; g.stroke();
  marco(g, r);
  texto(g, 'y / A tras el PLL', lado / 2, lado + 2, C.texto2, F.eje10, 'tc');
  zona(g, 0, 0, lado, lado + 12, 'am.portadora/constelacion');
  const x = lado + 10, an = w - x;
  const rErr = { x, y: 0, w: an, h: Math.max(20, h - 5 * 16 - 6) };
  const lim = a.enganchado ? 30 : 180;
  reticula(g, rErr, 0, 3, -lim, lim, [[0, '−3 s'], [1, '−2 s'], [2, '−1 s']], [[lim / 2, `${lim / 2}°`], [0, '0°'], [-lim / 2, '']]);
  texto(g, 'error de fase', rErr.x + rErr.w - 2, rErr.y + 1, C.texto2, F.eje10, 'tr');
  serie(g, serieDe(42), rErr, -lim, lim, C.piloto, 1);
  zonaR(g, rErr, 'am.portadora/error');
  let y = rErr.h + 6;
  luz(g, x, y + 2, a.enganchado, C.piloto);
  texto(g, a.enganchado ? 'enganchado' : (a.hayPortadora ? 'buscando' : 'sin portadora'), x + 12, y, a.enganchado ? C.texto : C.texto2, F.etiqueta);
  zona(g, x, y - 1, 110, 14, 'am.portadora/estado');
  y += 16;
  medida(g, 'Δf', Fmt.s(a.desvioHz, 1) + ' Hz', x, y); y += 16;
  medida(g, 'reloj', Fmt.s(a.ppm, 2) + ' ppm', x, y); y += 16;
  medida(g, 'coherencia', Fmt.n(a.coherencia, 3), x, y); y += 16;
  medida(g, 'Bn', Fmt.n(a.bn, 0) + ' Hz · ζ 0,707', x, y);
}

/// Espectro del audio detectado e índice de modulación.
function panelAMAudio(g, w, h, a) {
  const fmax = a.fsCanal / 2 / 1000;
  const rT = { x: 0, y: 0, w, h: h - 40 };
  const marcas = [];
  for (let f = 0; f <= fmax; f += 2) marcas.push([f, f % 4 === 0 ? `${f}${f === 0 ? '' : ''}` : '']);
  marcas.push([fmax, '']);
  reticula(g, rT, 0, Math.min(fmax, 12), -110, 0, marcas.filter(m => m[0] <= 12).map(m => [m[0], m[0] === 12 ? '12 kHz' : m[1]]),
    [[-20, '−20 dB'], [-50, '−50'], [-80, '−80']]);
  zonaR(g, rT, 'am.audio/espectro');
  const v = serieDe(43);
  if (v) {
    const n = Math.min(v.length, Math.round(v.length * 12 / fmax));
    serie(g, v, rT, -110, 0, C.audio, 1, col(C.audio, 0.10), 0, n);
  }
  const corte = a.ancho / 2000;
  if (corte < 12) linea(g, corte / 12 * rT.w, 0, corte / 12 * rT.w, rT.h, col(C.canal, 0.6), 0.8, [2, 3]);
  let y = rT.h + 6;
  const frac = clamp(a.indicePico, 0, 1.2) / 1.2;
  texto(g, 'm pico', 0, y, C.texto2, F.etiqueta);
  zona(g, 0, y - 1, w, 13, 'am.audio/m');
  g.fillStyle = col(a.indicePico > 1 ? C.mal : C.audio, 0.7); g.fillRect(48, y + 1, (w - 140) * frac, 9);
  g.strokeStyle = C.borde; g.lineWidth = 0.5; g.strokeRect(48, y + 1, w - 140, 9);
  linea(g, 48 + (w - 140) / 1.2, y - 1, 48 + (w - 140) / 1.2, y + 12, C.eje, 0.8);
  texto(g, Fmt.n(100 * a.indicePico, 0) + ' %', w - 86, y, C.texto, F.numero);
  y += 16;
  let x = medida(g, 'audio', Fmt.n(a.nivelAudioDB, 1) + ' dB', 0, y) + 12;
  x += medida(g, 'detector', a.usandoSincrono ? 'síncrono' : 'envolvente', x, y) + 12;
  medida(g, 'silenciador', a.umbral === null ? 'no' : (a.silenciado ? 'cerrado' : 'abierto') + ` (${Fmt.n(a.umbral, 0)} dBFS)`, x, y, a.silenciado ? C.aviso : C.texto);
}

/// Deriva: desvío de la portadora y nivel del canal en los últimos 30 s.
function panelAMDeriva(g, w, h, a) {
  const hh = (h - 6) / 2;
  const d = serieDe(44), n = serieDe(45);
  const r1 = { x: 0, y: 0, w, h: hh };
  let m = a.desvioHz;
  if (d && d.length) { m = 0; for (const v of d) m += v; m /= d.length; }
  const lim = Math.max(50, Math.ceil(Math.abs(a.desvioHz - m) / 50) * 50 + 50);
  reticula(g, r1, 0, 30, m - lim, m + lim, [[0, '−30 s'], [10, '−20 s'], [20, '−10 s']], [[m, Fmt.s(m, 0) + ' Hz']]);
  texto(g, 'desvío de la portadora', r1.w - 2, 1, C.texto2, F.eje10, 'tr');
  zonaR(g, r1, 'am.deriva/desvio');
  if (d) serie(g, d, { x: r1.x + r1.w * (1 - d.length / 300), y: r1.y, w: r1.w * d.length / 300, h: r1.h }, m - lim, m + lim, C.piloto, 1);
  const r2 = { x: 0, y: hh + 6, w, h: hh };
  reticula(g, r2, 0, 30, -120, 0, [], [[-20, '−20 dBFS'], [-60, '−60'], [-100, '−100']]);
  texto(g, 'nivel del canal', r2.x + r2.w - 2, r2.y + 1, C.texto2, F.eje10, 'tr');
  zonaR(g, r2, 'am.deriva/nivel');
  if (a.umbral !== null) {
    const py = r2.y + r2.h - (a.umbral + 120) / 120 * r2.h;
    linea(g, r2.x, py, r2.x + r2.w, py, col(C.aviso, 0.7), 0.8, [3, 3]);
  }
  if (n) serie(g, n, { x: r2.x + r2.w * (1 - n.length / 300), y: r2.y, w: r2.w * n.length / 300, h: r2.h }, -120, 0, C.canal, 1);
}

// ---------------------------------------------------------------------------------------------- módulos de la FM estrecha
/// Espectro del canal: la portadora estimada, el filtro centrado en ella y la frecuencia nominal.
function panelNFMCanal(g, w, h, a) {
  const v = serieDe(50);
  const lado = 150, r = { x: 0, y: 0, w: w - lado - 10, h };
  const mitad = a.fsCanal / 2 / 1000;
  const marcas = [];
  for (let k = -20; k <= 20; k += 5) if (Math.abs(k) < mitad) marcas.push([k, k === 0 ? '0' : (k > 0 ? '+' : '−') + Math.abs(k) + (k === 20 ? ' kHz' : '')]);
  reticula(g, r, -mitad, mitad, -130, -10, marcas, [[-20, '−20 dBFS'], [-50, '−50'], [-80, '−80'], [-110, '−110']]);
  zonaR(g, r, 'nfm.canal/espectro');
  const X = khz => r.x + (khz + mitad) / (2 * mitad) * r.w;
  const fp = (a.desvioHz + a.residuoHz) / 1000, an = a.ancho / 2000;
  g.fillStyle = col(C.diferencia, 0.10); g.fillRect(X(fp - an), r.y, X(fp + an) - X(fp - an), r.h);
  linea(g, X(a.residuoHz / 1000), r.y, X(a.residuoHz / 1000), r.y + r.h, C.eje, 0.8, [2, 3]);
  if (a.abierto) linea(g, X(fp), r.y, X(fp), r.y + r.h, col(C.diferencia, 0.8), 1);
  if (v) serie(g, v, r, -130, -10, C.diferencia, 1, col(C.diferencia, 0.10));
  texto(g, 'nominal', X(a.residuoHz / 1000) + 3, r.y + 1, C.eje);
  const x = r.w + 10;
  let y = 0;
  medida(g, 'nivel', Fmt.n(a.nivelDB, 1) + ' dBFS', x, y); y += 16;
  medida(g, 'filtro', '±' + Fmt.n(a.ancho / 2000, 2) + ' kHz', x, y); y += 16;
  medida(g, 'desv. nominal', Fmt.n(a.desviacion / 1000, 1) + ' kHz', x, y); y += 16;
  medida(g, 'Δf', Fmt.s(a.desvioHz, 0) + ' Hz', x, y, C.diferencia); y += 16;
  medida(g, 'reloj', Fmt.s(a.ppm, 2) + ' ppm', x, y); y += 22;
  texto(g, 'canalizador', x, y, C.texto2, F.etiqueta);
  zona(g, x, y - 1, lado, 46, PANEL + '/canalizador'); y += 15;
  texto(g, `↓${a.d1} (${a.coef1} coef.)`, x, y, C.texto, F.numero); y += 14;
  texto(g, `↓5 (${a.coef2} coef.)`, x, y, C.texto, F.numero); y += 20;
  parrafo(g, 'AFC: con el silenciador abierto, la media del discriminador corrige el NCO.', x, y, lado, 13, C.texto2, `10px ${SANS}`, 4);
}

/// Espectro de la salida del discriminador: subtono, voz y la banda de ruido que mira el silenciador.
function panelNFMDiscriminador(g, w, h, a) {
  const fmax = a.fsCanal / 2 / 1000;
  const r = { x: 0, y: 0, w, h: h - 40 };
  const X = khz => r.x + khz / fmax * r.w;
  const fr = Math.max(6, a.ancho / 2000 + 0.5);
  for (const [x0, x1, c, n] of [[0, 0.3, C.piloto, ''], [0.3, 3, C.audio, 'subtono · voz'], [fr, fmax, C.mal, 'ruido (silenciador)']]) {
    g.fillStyle = col(c, 0.18); g.fillRect(X(x0), r.y, Math.max(2, X(x1) - X(x0)), 12);
    if (n) texto(g, n, X(x0) + 3, r.y, c, `500 9.5px ${SANS}`);
  }
  const rT = { x: 0, y: 14, w, h: r.h - 14 };
  const marcas = [];
  for (let f = 0; f <= fmax; f += 4) marcas.push([f, f === 0 ? '0' : `${f}${f === 20 ? ' kHz' : ''}`]);
  reticula(g, rT, 0, fmax, -110, 0, marcas, [[-20, '−20 dB'], [-50, '−50'], [-80, '−80']]);
  serie(g, serieDe(51), rT, -110, 0, C.diferencia, 1, col(C.diferencia, 0.10));
  zona(g, 0, 0, w, r.h, 'nfm.discriminador/espectro');
  let y = r.h + 6;
  let x = medida(g, 'desv. pico', Fmt.n(a.desvPicoHz / 1000, 2) + ' kHz', 0, y) + 12;
  x += medida(g, 'quieting', Fmt.n(a.quieting, 1) + ' dB', x, y, a.abierto ? C.diferencia : C.texto) + 12;
  medida(g, 'silenc.', a.umbral === null ? 'no' : `${a.abierto ? 'abierto' : 'cerrado'} · ${Fmt.n(a.umbral, 0)} dB`, x, y, a.abierto ? C.texto : C.aviso);
  y += 16;
  x = medida(g, 'audio', Fmt.n(a.nivelAudioDB, 1) + ' dB', 0, y) + 12;
  medida(g, 'ruido', Fmt.n(a.ruidoDB, 1) + ' dB (sin señal ' + Fmt.n(a.ruidoRefDB, 1) + ')', x, y);
}

/// Banco de Goertzel de los subtonos CTCSS.
function panelNFMSubtono(g, w, h, a) {
  const v = serieDe(52);
  const r = { x: 0, y: 0, w, h: h - 22 };
  reticula(g, r, 0, 1, -70, 0, [], [[-10, '−10 dB'], [-30, '−30'], [-50, '−50']]);
  if (v) {
    const n = v.length, an = r.w / n;
    for (let k = 0; k < n; k++) {
      const val = clamp(v[k], -70, 0), py = r.y + r.h - (val + 70) / 70 * r.h;
      const es = a.subtono && Math.abs(TONOS[k] - a.subtono) < 0.05;
      g.fillStyle = col(es ? C.piloto : C.texto2, es ? 0.95 : 0.45);
      g.fillRect(r.x + k * an + 0.5, py, Math.max(1, an - 1), r.y + r.h - py);
    }
    for (const k of [0, 12, 24, 36, 51]) texto(g, String(TONOS[k]), r.x + k * an, r.y + r.h - 12, C.eje);
  }
  texto(g, '52 subtonos, de 67 a 254 Hz · 0 dB = la desviación nominal', r.x + r.w - 2, 1, C.texto2, F.eje10, 'tr');
  zonaR(g, r, 'nfm.subtono/barras');
  const y = r.h + 6;
  const x = medida(g, 'subtono', a.subtono ? Fmt.n(a.subtono, 1) + ' Hz' : '—', 0, y, a.subtono ? C.piloto : C.texto2) + 14;
  medida(g, 'desviación', a.subtono ? Fmt.n(a.desvSubtonoHz, 0) + ' Hz' : '—', x, y);
}
const TONOS = [67.0, 69.3, 71.9, 74.4, 77.0, 79.7, 82.5, 85.4, 88.5, 91.5, 94.8, 97.4, 100.0, 103.5, 107.2, 110.9, 114.8,
  118.8, 123.0, 127.3, 131.8, 136.5, 141.3, 146.2, 151.4, 156.7, 159.8, 162.2, 165.5, 167.9, 171.3, 173.8, 177.3, 179.9,
  183.5, 186.2, 189.9, 192.8, 196.6, 199.5, 203.5, 206.5, 210.7, 213.8, 218.1, 221.3, 225.7, 229.1, 233.6, 241.8, 250.3, 254.1];

/// Deriva: desvío de la portadora y quieting en los últimos 30 s.
function panelNFMDeriva(g, w, h, a) {
  const hh = (h - 6) / 2;
  const d = serieDe(53), q = serieDe(54);
  const r1 = { x: 0, y: 0, w, h: hh };
  let m = a.desvioHz;
  if (d && d.length) { m = 0; for (const v of d) m += v; m /= d.length; }
  const lim = Math.max(200, Math.ceil(Math.abs(a.desvioHz - m) / 100) * 100 + 200);
  reticula(g, r1, 0, 30, m - lim, m + lim, [[0, '−30 s'], [10, '−20 s'], [20, '−10 s']], [[m, Fmt.s(m, 0) + ' Hz']]);
  texto(g, 'desvío de la portadora (AFC)', r1.w - 2, 1, C.texto2, F.eje10, 'tr');
  zonaR(g, r1, 'nfm.deriva/desvio');
  if (d) serie(g, d, { x: r1.x + r1.w * (1 - d.length / 300), y: r1.y, w: r1.w * d.length / 300, h: r1.h }, m - lim, m + lim, C.diferencia, 1);
  const r2 = { x: 0, y: hh + 6, w, h: hh };
  reticula(g, r2, 0, 30, -5, 60, [], [[0, '0 dB'], [20, '20'], [40, '40']]);
  texto(g, 'quieting: ruido sin señal − ruido', r2.x + r2.w - 2, r2.y + 1, C.texto2, F.eje10, 'tr');
  zonaR(g, r2, 'nfm.deriva/quieting');
  if (a.umbral !== null) {
    const py = r2.y + r2.h - (a.umbral + 5) / 65 * r2.h;
    linea(g, r2.x, py, r2.x + r2.w, py, col(C.aviso, 0.7), 0.8, [3, 3]);
  }
  if (q) serie(g, q, { x: r2.x + r2.w * (1 - q.length / 300), y: r2.y, w: r2.w * q.length / 300, h: r2.h }, -5, 60, C.canal, 1);
}

// ---------------------------------------------------------------------------------------------- escáner (AM y FM estrecha)
const fmtF = f => f < 30e6 ? Fmt.n(f / 1000, f % 1000 ? 1 : 0) + ' kHz' : Fmt.mhz(f, f % 1000 ? (f % 10 ? 4 : 5) : 3);

function pintarBandasModo() {
  const seg = $('segBanda'), res = $('tResumenBanda');
  if (!seg || !estado || estado.modo !== 'nfm') return;
  const bandas = estado.bandasModo || [];
  const clave = bandas.map(b => b.id).join(',');
  if (seg.dataset.clave !== clave) {
    seg.innerHTML = bandas.map(b =>
      `<button data-banda="${esc(b.id)}" data-ayuda="banda.${esc(b.id)}">${esc(b.corto)}<span class="rango">${esc(b.rango)}</span></button>`
    ).join('');
    seg.dataset.clave = clave;
  }
  const v0 = estado.fc - estado.fs / 2, v1 = estado.fc + estado.fs / 2;
  let activa = null;
  for (const btn of seg.children) {
    const b = bandas.find(x => x.id === btn.dataset.banda);
    const es = b && b.id === estado.bandaId;
    if (es) activa = b;
    btn.classList.toggle('activo', !!es);
    btn.disabled = !!(estado.esFichero && estado.funcionando && b && (b.hasta < v0 || b.desde > v1));
  }
  res.textContent = activa ? activa.resumen : 'Fuera de las bandas de NFM · elige una banda para volver';
}

const ICO_ALTAVOZ = '<svg viewBox="0 0 16 16" width="13" height="13" aria-hidden="true">' +
  '<path d="M2 6h2.8L8.5 3v10L4.8 10H2z" fill="currentColor"/>' +
  '<path class="ondas" d="M10.8 5.2a3.8 3.8 0 0 1 0 5.6M12.6 3.5a6.2 6.2 0 0 1 0 9" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round"/></svg>';

// ---------------------------------------------------------------------------------------------- módulos C4FM / YSF
/// Diagrama de ojo 4-FSK (2 símbolos a 4800 Bd) + histograma vertical de los 4 niveles + medidas de sincronismo.
function panelYSFOjo(g, w, h) {
  const y = ysfOjo;
  const d = densidades[80];
  const hist = serieDe(81);
  const lado = 148, gap = 8;
  const wHist = Math.max(44, Math.min(76, (w - lado - 2 * gap) * 0.20));
  const wOjo = Math.max(80, w - lado - wHist - 2 * gap);
  const rOjo = { x: 0, y: 0, w: wOjo, h };
  const rHist = { x: wOjo + gap, y: 0, w: wHist, h };
  const Y = u => rOjo.y + (4.5 - u) / 9.0 * rOjo.h;

  // Ojo 4-FSK
  imagen(g, d && d.lienzo, rOjo);
  const niveles = [[3, '+3 · 01'], [1, '+1 · 00'], [-1, '−1 · 10'], [-3, '−3 · 11']];
  for (const [u, etq] of niveles) {
    const py = Y(u);
    linea(g, rOjo.x, py, rOjo.x + rOjo.w, py, col(C.canal, 0.24), 0.7, [3, 3]);
    texto(g, etq, rOjo.x + 4, py - 2, col(C.texto2, 0.85), F.eje10, 'bl');
  }
  for (const xFrac of [0.25, 0.75]) {
    const px = rOjo.x + xFrac * rOjo.w;
    linea(g, px, rOjo.y, px, rOjo.y + rOjo.h, col(C.piloto, 0.45), 0.8, [2, 3]);
  }
  marco(g, rOjo);
  texto(g, 'ojo 4-FSK · 4800 Bd (2 símbolos)', rOjo.x + 4, rOjo.y + 3, C.texto2, F.eje10, 'tl');
  if (!y || !y.tramas) {
    texto(g, 'Esperando sincronismo 0xD471C9634D…', rOjo.x + rOjo.w / 2, rOjo.y + rOjo.h / 2, C.texto2, `11px ${SANS}`, 'cc');
  }
  zonaR(g, rOjo, 'ysf.ojo/ojo');

  // Histograma vertical de símbolos (alineado al eje Y del ojo)
  g.fillStyle = C.fondo; g.fillRect(rHist.x, rHist.y, rHist.w, rHist.h);
  for (const [u] of niveles) {
    const py = Y(u);
    linea(g, rHist.x, py, rHist.x + rHist.w, py, col(C.canal, 0.20), 0.6, [2, 3]);
  }
  if (hist && hist.length > 0) {
    let mx = 0;
    for (let i = 0; i < hist.length; i++) if (hist[i] > mx) mx = hist[i];
    if (mx > 0) {
      const dh = rHist.h / hist.length;
      g.fillStyle = col(C.canal, 0.85);
      for (let i = 0; i < hist.length; i++) {
        const bw = (hist[i] / mx) * (rHist.w - 4);
        if (bw < 0.5) continue;
        const py = rHist.y + rHist.h - (i + 1) * dh;
        g.fillRect(rHist.x + 1, py, bw, Math.max(1, dh - 0.5));
      }
    }
  }
  marco(g, rHist);
  texto(g, 'niveles', rHist.x + rHist.w / 2, rHist.y + 3, C.texto2, F.eje10, 'tc');
  zonaR(g, rHist, 'ysf.ojo/histograma');

  // Medidas a la derecha
  const x = rHist.x + rHist.w + gap;
  let py = 0;
  const est = !y ? '—' : y.bloqueado ? (y.audio ? 'voz C4FM' : 'sync (crudo)') : y.activo ? 'cola voz' : 'buscando';
  medida(g, 'estado', est, x, py, y && y.bloqueado ? C.bien : C.texto2); py += 16;
  medida(g, 'modo', y && y.tramas ? y.modo : '—', x, py, C.canal); py += 16;
  medida(g, 'sync r', y && y.tramas ? Fmt.n(y.corr, 3) : '—', x, py, y && y.corr > 0.85 ? C.bien : C.texto); py += 16;
  medida(g, 'MER', y && y.tramas ? Fmt.n(y.mer, 1) + ' dB' : '—', x, py, C.canal); py += 16;
  medida(g, 'tasa', y && y.tramas ? Fmt.n(y.baud, 1) + ' Bd' : '4800 Bd', x, py); py += 16;
  medida(g, 'paso', y && y.tramas ? Fmt.n(y.pasoHz, 0) + ' Hz' : '900 Hz', x, py); py += 16;
  medida(g, 'Δf sync', y && y.tramas ? Fmt.s(y.desvioHz, 0) + ' Hz' : '—', x, py); py += 16;
  medida(g, 'tramas', y ? `${y.tramasOK} OK` + (y.tramasMal ? ` / ${y.tramasMal}` : '') : '0', x, py, y && y.tramasMal ? C.aviso : C.texto);
}

/// Vocoder MBE (AMBE+2 / IMBE): espectro armónico M_l coloreado por sonoridad v_l y contorno de tono f0 (4 s).
function panelYSFVocoder(g, w, h) {
  const v = ysfVocoder;
  const lado = 148, gap = 8;
  const wg = Math.max(80, w - lado - gap);
  const hEsp = Math.floor((h - 8) * 0.54);
  const hF0 = h - hEsp - 8;
  const rEsp = { x: 0, y: 0, w: wg, h: hEsp };
  const rF0 = { x: 0, y: hEsp + 8, w: wg, h: hF0 };

  reticula(g, rEsp, 0, 4, 0, 1, [[1, '1 kHz'], [2, '2 kHz'], [3, '3 kHz']], [[0.5, '−25 dB']]);
  texto(g, 'armónicos MBE (cian: sonoro · ámbar: sordo)', rEsp.x + 4, rEsp.y + 2, C.texto2, F.eje10, 'tl');
  if (v && v.L > 0 && v.amplitudes && v.amplitudes.length) {
    const L = v.L;
    const f0 = v.f0 > 0 ? v.f0 : (4000 / Math.max(1, L + 1));
    const anchoBarra = Math.max(2, Math.min(7, (rEsp.w / Math.max(12, L)) * 0.62));
    for (let l = 0; l < L; l++) {
      const fKHz = ((l + 1) * f0) / 1000;
      if (fKHz > 4.0) break;
      const amp = clamp(v.amplitudes[l] || 0, 0, 1);
      const px = rEsp.x + (fKHz / 4.0) * rEsp.w;
      const bh = amp * (rEsp.h - 14);
      const sonoro = v.voicing && v.voicing[l];
      g.fillStyle = col(sonoro ? C.canal : C.piloto, sonoro ? 0.90 : 0.72);
      g.fillRect(px - anchoBarra / 2, rEsp.y + rEsp.h - bh, anchoBarra, bh);
    }
  } else {
    texto(g, 'Sin subtrama de voz MBE activa', rEsp.x + rEsp.w / 2, rEsp.y + rEsp.h / 2, C.texto2, `10.5px ${SANS}`, 'cc');
  }
  zonaR(g, rEsp, 'ysf.vocoder/armonicos');

  reticula(g, rF0, 0, 4, 50, 400, [[1, '−3 s'], [2, '−2 s'], [3, '−1 s']], [[100, '100'], [200, '200'], [300, '300 Hz']]);
  texto(g, 'contorno de tono f₀ (Hz)', rF0.x + 4, rF0.y + 2, C.texto2, F.eje10, 'tl');
  const hf = v && v.histF0;
  if (hf && hf.length > 1) {
    const nMax = 200;
    const x0 = rF0.x + rF0.w * (1 - hf.length / nMax);
    const dx = (rF0.w * hf.length / nMax) / Math.max(1, hf.length - 1);
    g.strokeStyle = col(C.canal, 0.9);
    g.lineWidth = 1.4;
    let trazando = false;
    g.beginPath();
    for (let i = 0; i < hf.length; i++) {
      const f = hf[i];
      if (f >= 50 && f <= 400) {
        const px = x0 + i * dx;
        const py = rF0.y + rF0.h - ((f - 50) / 350) * rF0.h;
        if (!trazando) { g.moveTo(px, py); trazando = true; }
        else g.lineTo(px, py);
      } else {
        trazando = false;
      }
    }
    g.stroke();
    g.fillStyle = col(C.canal, 1);
    for (let i = 0; i < hf.length; i++) {
      const f = hf[i];
      if (f >= 50 && f <= 400) {
        const px = x0 + i * dx;
        const py = rF0.y + rF0.h - ((f - 50) / 350) * rF0.h;
        g.fillRect(px - 1, py - 1, 2.2, 2.2);
      }
    }
  }
  zonaR(g, rF0, 'ysf.vocoder/f0');

  const x = rEsp.w + gap;
  let py = 0;
  const codec = !v || !v.bloquesVoz ? '—' : v.modo === 'Voice-FR' ? 'IMBE 4400' : v.modo === 'V/D-1' ? 'AMBE 3600' : 'AMBE+2 2450';
  medida(g, 'códec', codec, x, py, C.piloto); py += 16;
  medida(g, 'tono f₀', v && v.f0 > 0 ? Fmt.n(v.f0, 1) + ' Hz' : (v && v.activo ? 'sordo' : '—'), x, py, v && v.f0 > 0 ? C.canal : C.texto2); py += 16;
  medida(g, 'armónicos L', v && v.L ? String(v.L) : '—', x, py); py += 16;
  medida(g, 'sonoridad', v && v.L ? Fmt.n(100 * v.sonora, 0) + ' %' : '—', x, py); py += 16;
  medida(g, 'FEC bloque', v && v.bloquesVoz ? `${v.err1} err` : '—', x, py, v && v.err1 > 4 ? C.aviso : C.bien); py += 16;
  medida(g, 'bloques voz', v ? String(v.bloquesVoz) : '0', x, py); py += 16;
  medida(g, 'tasa voz', '8 kHz · 20 ms', x, py, C.texto2);
}

/// Panel HTML de YSF: tarjeta de QSO en curso, historial de llamadas y tabla de últimas tramas.
function pintarYSFTramas(el) {
  const caja = el.querySelector('.ysfMod');
  if (!caja) return;
  const y = ysfTramas;
  if (!y || (!y.tramasOK && !y.tramasMal && (!y.llamadas || !y.llamadas.length))) {
    const vacio = '<div class="ysfVacio"><b>Esperando transmisión C4FM / YSF</b>' +
      '<span>Sintoniza un repetidor digital Yaesu System Fusion (p. ej. R5 · 145,725 MHz) o abre una grabación IQ. ' +
      'Al detectar el sincronismo <code>0xD471C9634D</code> y validar FICH (Viterbi + Golay + CRC-16), la voz AMBE+2/IMBE sustituye automáticamente al sonido 4-FSK.</span></div>';
    if (caja.dataset.clave !== 'vacio') { caja.innerHTML = vacio; caja.dataset.clave = 'vacio'; }
    return;
  }
  const rep = y.downlink || y.uplink || '—';
  const clave = `${y.activo}|${y.bloqueado}|${y.audio}|${y.origen}|${rep}|${y.destino}|${y.radioId}|${y.modo}|${y.fiTxt}|${y.fn}|${y.tramasOK}|${y.tramasMal}|${y.dchOK}|${y.llamadas.length}`;
  if (caja.dataset.clave === clave) return;
  caja.dataset.clave = clave;

  const estCls = y.bloqueado ? 'vivo' : (y.activo ? 'cola' : '');
  const estTxt = y.bloqueado ? (y.audio ? 'EN DIRECTO · VOZ' : 'EN DIRECTO · CRUDO') : (y.activo ? 'TERMINANDO' : 'ÚLTIMO QSO');
  const badges = [
    `<span class="ysfPill modo">${esc(y.modo)}</span>`,
    y.voip ? '<span class="ysfPill voip">VoIP / Red</span>' : '',
    `<span class="ysfPill">DG-ID ${String(y.dgId).padStart(2, '0')}</span>`,
    y.radioId ? `<span class="ysfPill">ID ${esc(y.radioId)}</span>` : '',
  ].filter(Boolean).join('');

  const llamadasHTML = y.llamadas && y.llamadas.length ? `
    <div class="ysfSec">Transmisiones recientes</div>
    <table class="ysfTabla">
      <thead><tr><th>Origen</th><th>Repetidor</th><th>Modo</th><th>DG</th><th class="der">Dur.</th><th class="der">Tramas</th></tr></thead>
      <tbody>${y.llamadas.slice(0, 6).map(ll =>
        `<tr class="${ll.enCurso ? 'enCurso' : ''}">` +
        `<td class="num"><b>${esc(ll.origen || '—')}</b></td>` +
        `<td class="num">${esc(ll.downlink || ll.uplink || '—')}</td>` +
        `<td>${esc(ll.modo)}${ll.voip ? ' · red' : ''}</td>` +
        `<td class="num">${String(ll.dgId).padStart(2, '0')}</td>` +
        `<td class="num der">${Fmt.n(ll.duracion, 1)} s</td>` +
        `<td class="num der">${ll.tramas}</td></tr>`
      ).join('')}</tbody>
    </table>` : '';

  const tramasHTML = y.tramas && y.tramas.length ? `
    <div class="ysfSec">Últimas tramas (100 ms · 480 dibits)</div>
    <div class="ysfScroll"><table class="ysfTabla">
      <thead><tr><th>#</th><th>FI</th><th>Modo</th><th>FN</th><th class="der">r</th><th class="der">Vit</th><th class="der">Golay</th><th class="der">VCH</th><th>CRC</th></tr></thead>
      <tbody>${y.tramas.slice(0, 18).map(tr =>
        `<tr><td class="num">${tr.num}</td><td class="num">${esc(tr.fi)}</td><td>${esc(tr.dt)}</td>` +
        `<td class="num">${tr.fn}/${tr.ft}</td><td class="num der">${Fmt.n(tr.corr, 3)}</td>` +
        `<td class="num der">${tr.vitMet}</td><td class="num der">${tr.golayErr}</td>` +
        `<td class="num der">${tr.vchErr}</td>` +
        `<td class="${tr.crcOk ? 'ok' : 'ko'}">${tr.crcOk ? '✓' : '✕'}</td></tr>`
      ).join('')}</tbody>
    </table></div>` : '';

  caja.innerHTML = `
    <div class="ysfTarjeta ${estCls}">
      <div class="ysfCab">
        <div class="ysfRuta"><span class="ysfInd">${esc(y.origen || '—')}</span><span class="ysfFlecha">→</span><span class="ysfRep">${esc(rep)}</span></div>
        <span class="ysfEst ${estCls}">${estTxt}</span>
      </div>
      <div class="ysfPills">${badges}</div>
      <div class="ysfMeta">
        <div><span>Destino</span><b class="num">${esc(y.destino || 'ALL')}</b></div>
        <div><span>Bajada (D/L)</span><b class="num">${esc(y.downlink || '—')}</b></div>
        <div><span>Subida (U/L)</span><b class="num">${esc(y.uplink || '—')}</b></div>
        <div><span>Llamada</span><b>${esc(y.cmTxt)}</b></div>
        <div><span>FICH</span><b class="num">${y.tramasOK} OK${y.tramasMal ? ` / ${y.tramasMal} mal` : ''} · Vit ${y.vitMet} · Golay ${y.golayErr}</b></div>
        <div><span>DCH / Voz</span><b class="num">DCH ${y.dchOK} OK · ${y.bloquesVoz} blq (${y.erroresVoz} err)</b></div>
      </div>
    </div>
    ${llamadasHTML}
    ${tramasHTML}`;
}

function pintarMejora(el) {
  if (!estado || !estado.mejora) return;
  const m = estado.mejora;
  const res = modo === 'nfm' ? nfmRes : amRes;
  const enYsf = !!(modo === 'nfm' && res && res.ysfAudio);
  const activo = !!(res && res.mejoraActivo);
  const bDec = el.querySelector('[data-mejora-bool="declicker"]');
  if (bDec) bDec.disabled = modo !== 'nfm';

  const est = el.querySelector('.estadoMejora');
  if (est) {
    if (enYsf) est.textContent = 'Bypass · voz digital C4FM';
    else if (m.reductor === 'ninguno' && !(modo === 'nfm' && m.declicker) && !m.agc) est.textContent = 'Sin procesado adicional';
    else if (activo) est.textContent = 'Analógico · activo';
    else est.textContent = 'En espera (silenciador)';
  }

  const med = el.querySelector('.medidas');
  if (med) {
    const celdas = [];
    if (m.reductor !== 'ninguno') {
      const txt = activo && !enYsf ? `${Fmt.n(res.mejoraAten, 1)} dB` : '—';
      celdas.push(`<span class="medida" data-ayuda="mejora.aten"><span class="etq">atenuación</span><span class="num">${txt}</span></span>`);
    }
    if (m.reductor === 'rnnoise') {
      const txt = activo && !enYsf ? `${Math.round((res.mejoraVad || 0) * 100)} %` : '—';
      celdas.push(`<span class="medida" data-ayuda="mejora.vad"><span class="etq">voz (VAD)</span><span class="num">${txt}</span></span>`);
    }
    if (m.declicker && modo === 'nfm') {
      const txt = activo && !enYsf ? `${Fmt.n(res.mejoraClics, 1)} /s` : '—';
      celdas.push(`<span class="medida" data-ayuda="mejora.clics"><span class="etq">clics FM</span><span class="num">${txt}</span></span>`);
    }
    if (m.agc) {
      const g = res ? res.mejoraAgcDB : 0;
      const txt = activo && !enYsf ? `${g >= 0 ? '+' : ''}${Fmt.n(g, 1)} dB` : '—';
      celdas.push(`<span class="medida" data-ayuda="mejora.agcDB"><span class="etq">AGC voz</span><span class="num">${txt}</span></span>`);
    }
    med.innerHTML = celdas.join('');
  }
}

function pintarCanalesBanda(el) {
  if (!estado) return;
  const c = estado.canales || { banda: '', escuchando: 0, abiertos: 0, silencio: false, lista: [] };
  const bm = (estado.bandasModo || []).find(b => b.id === c.banda);
  const tit = el.querySelector('.cab .titulo');
  if (tit) tit.textContent = bm ? `Canales · ${bm.corto}` : 'Canales';
  const lista = c.lista || [];
  const visibles = lista.filter(x => x.enVentana).length;
  const escVis = lista.filter(x => x.enVentana && x.escuchando).length;
  const bTodos = el.querySelector('[data-canales-todos="1"]');
  const bNing = el.querySelector('[data-canales-todos="0"]');
  bTodos.disabled = !lista.length || visibles === 0;
  bTodos.classList.toggle('on', visibles > 0 && escVis === visibles && !estado.escaner.activo);
  bNing.disabled = !lista.length || (c.escuchando === 0 && !c.silencio);
  bNing.classList.toggle('on', !!c.silencio);
  const u = el.querySelector('[data-orden="escanerUmbral"]');
  if (document.activeElement !== u) u.value = String(estado.escaner.umbral);
  const info = el.querySelector('.info');
  if (!lista.length) {
    info.textContent = 'Frecuencia fuera de las bandas de NFM: elige una banda arriba para ver sus canales.';
  } else if (estado.escaner.activo) {
    info.textContent = `${lista.length} canales · escáner de listas en marcha (pestaña Receptor)`;
  } else if (c.silencio) {
    info.textContent = `${lista.length} canales · audio silenciado · activa los que quieras escuchar`;
  } else if (c.escuchando > 1) {
    const hab = c.abiertos ? `${c.abiertos} hablando` : 'en espera (silenciador cerrado)';
    info.textContent = `${c.escuchando} canales activos a la vez · ${hab} · clic en el nombre para inspeccionar`;
  } else {
    info.textContent = `${lista.length} canales · ${visibles} a la vista · pulsa el altavoz para sumar varios a la vez`;
  }
  const subcab = el.querySelector('.canalesSubcab');
  const caja = el.querySelector('.canalesLista');
  subcab.hidden = c.banda !== 'pmr446';
  caja.classList.toggle('dosCols', lista.length > 0);
  caja.classList.toggle('pmr', c.banda === 'pmr446');
  const clave = `${c.banda}:${lista.map(x => `${x.i}:${x.f}:${x.nombre}:${x.propio ? 1 : 0}`).join(",")}`;
  // No sustituir los botones mientras el ratón está encima: el estado llega cuatro veces por segundo.
  if (caja.dataset.clave !== clave) {
    if (!lista.length) {
      const bs = estado.bandasModo || [];
      caja.innerHTML = `<div class="canalesAtajos">${bs.map(b => `<button data-ir-banda="${esc(b.id)}"><b>${esc(b.corto)}</b><span>${esc(b.rango)}</span></button>`).join('')}</div>`;
    } else {
      const conDet = c.banda === 'marina';
      caja.innerHTML = lista.map(ch =>
        `<div class="canalFila${ch.propio ? ' propio' : ''}" data-i="${ch.i}">` +
        `<button class="canalEsc" data-canal-activo="${ch.i}" data-ayuda="canales.activar" aria-label="Activar escucha">${ICO_ALTAVOZ}</button>` +
        `<button class="canalIr" data-canal-enfocar="${ch.i}" data-ayuda="canales.fila" title="${esc(ch.detalle || '')}">` +
        `<span class="cnom">${esc(ch.nombre)}<span class="c4tag" hidden></span>${conDet && ch.detalle ? `<span class="cdet">${esc(ch.detalle)}</span>` : ''}</span>` +
        `<span class="cfrec num">${fmtF(ch.f)}</span>` +
        `<span class="cmed"><span class="cbarra"></span></span>` +
        `<span class="cval num"></span></button>` +
        (ch.propio ? `<button class="canalQuitar" data-canal-quitar="${ch.i}" data-ayuda="canales.quitar" title="Quitar canal">×</button>` : '') +
        `</div>`
      ).join('');
    }
    caja.dataset.clave = clave;
  }
  const barAdd = el.querySelector('.canalesAnadir');
  if (barAdd) {
    const esAf = c.banda === '2m' || c.banda === '70cm';
    barAdd.hidden = !esAf;
    if (esAf) {
      const ya = lista.some(ch => Math.abs(ch.f - estado.frecuencia) < 500);
      const enB = bm && estado.frecuencia >= bm.desde && estado.frecuencia <= bm.hasta;
      const inpF = barAdd.querySelector('.canalInFrec');
      const ult = Number(barAdd.dataset.ultimaF || '0');
      if (inpF && Math.abs(estado.frecuencia - ult) >= 100) {
        barAdd.dataset.ultimaF = String(estado.frecuencia);
        if (document.activeElement !== inpF) {
          inpF.value = (enB && !ya)
            ? (estado.frecuencia / 1e6).toFixed(estado.frecuencia % 1000 ? 4 : 3)
            : '';
        }
      }
    }
  }
  if (!lista.length) return;
  for (let k = 0; k < lista.length; k++) {
    const ch = lista[k], fila = caja.children[k];
    if (!fila) break;
    const sint = Math.abs(estado.frecuencia - ch.f) < 500;
    const enDC = !ch.enVentana && Math.abs(ch.f - estado.fc) < 25e3;
    fila.classList.toggle('sintonizado', sint);
    fila.classList.toggle('escuchando', !!ch.escuchando);
    fila.classList.toggle('abierto', !!ch.abierto);
    fila.classList.toggle('c4fm', !!ch.c4fm);
    fila.classList.toggle('activo', !!ch.activo);
    fila.classList.toggle('fuera', !ch.enVentana);
    const c4t = fila.querySelector('.c4tag');
    if (c4t) {
      c4t.hidden = !ch.c4fm;
      c4t.textContent = ch.indicativo ? `C4FM ${ch.indicativo}` : 'C4FM';
    }
    const bEsc = fila.querySelector('.canalEsc');
    bEsc.setAttribute('aria-pressed', ch.escuchando ? 'true' : 'false');
    bEsc.title = ch.escuchando ? 'Quitar este canal de la escucha' : 'Añadir este canal a la escucha';
    const barra = fila.querySelector('.cbarra');
    const val = fila.querySelector('.cval');
    if (ch.enVentana && typeof ch.nivel === 'number') {
      const pct = clamp(ch.nivel * 3.5, ch.nivel > 0.5 ? 4 : 0, 100);
      barra.style.width = `${pct}%`;
      val.textContent = (ch.nivel >= 0 ? '+' : '−') + Fmt.n(Math.abs(ch.nivel), 0) + ' dB';
    } else {
      barra.style.width = '0%';
      val.textContent = enDC ? 'DC' : 'fuera';
    }
  }
}

function pintarSondas(el) {
  if (!estado) return;
  const s = estado.sondas, a = s.ahora;
  const boton = el.querySelector('[data-vigilar]');
  boton.classList.toggle('on', s.activo);
  boton.textContent = s.activo ? '■ Parar vigilancia' : '▶ Vigilar';
  boton.disabled = !s.marcas.length;
  const u = el.querySelector('[data-orden="escanerUmbral"]');
  if (document.activeElement !== u) u.value = String(estado.escaner.umbral);
  const activos = new Map((a.activos || []).map(x => [x.f, x.nivel]));
  const visibles = new Set(a.enVentana || []);
  el.querySelector('.info').textContent = s.marcas.length
    ? `${s.marcas.length} sondas · ${visibles.size} vigilables en esta ventana`
    : 'Mayús + clic en una señal del waterfall para añadir una sonda.';
  const lista = el.querySelector('.activos');
  const clave = s.marcas.join(',');
  // No sustituir los botones mientras el ratón está encima: el estado llega cuatro veces por segundo.
  if (lista.dataset.marcas !== clave) {
    lista.innerHTML = s.marcas.map(f =>
      `<div class="sondaFila"><span class="num">${fmtF(f)}</span><span class="secundario"></span>` +
      `<button data-sonda-quitar="${f}" title="Quitar sonda">×</button></div>`).join('');
    lista.dataset.marcas = clave;
  }
  for (const fila of lista.children) {
    const f = Number(fila.querySelector('[data-sonda-quitar]').dataset.sondaQuitar);
    fila.firstElementChild.classList.toggle('sondaActiva', activos.has(f));
    fila.children[1].textContent = activos.has(f) ? Fmt.n(activos.get(f), 0) + ' dB' :
      visibles.has(f) ? 'en espera' : 'fuera de recepción';
  }
}

function pintarEscaner(el) {
  if (!estado) return;
  const e = estado.escaner, a = e.ahora || {};
  const sel = el.querySelector('[data-esc-lista]');
  const nombres = e.listas.map(l => l.nombre).join('\n');
  if (sel.dataset.nombres !== nombres) {
    sel.innerHTML = e.listas.map(l => `<option value="${esc(l.nombre)}">${esc(l.nombre)}${l.deSerie ? '' : ` (${l.canales})`}</option>`).join('');
    sel.dataset.nombres = nombres;
  }
  if (document.activeElement !== sel) sel.value = e.lista;
  el.querySelector('[data-esc-activo]').classList.toggle('on', e.activo);
  el.querySelector('[data-esc-activo]').textContent = e.activo ? '■ parar' : '▶ escanear';
  const u = el.querySelector('select[data-orden="escanerUmbral"]');
  if (document.activeElement !== u) u.value = String(e.umbral);
  const act = el.querySelector('.actual');
  if (a.actual) {
    act.querySelector('.f').textContent = fmtF(a.actual.f);
    act.querySelector('.nombre').textContent = a.actual.nombre || '';
    act.querySelector('.nivel').textContent = Fmt.n(a.actual.nivel, 0) + ' dB';
  } else {
    act.querySelector('.f').textContent = e.activo ? 'vigilando…' : '—';
    act.querySelector('.nombre').textContent = '';
    act.querySelector('.nivel').textContent = '';
  }
  act.querySelector('[data-esc-excluir]').disabled = !a.actual;
  el.querySelector('.info').textContent = a.canales === undefined ? 'sin lista' :
    `${a.canales} canales · ventana ${a.ventana + 1} de ${a.ventanas} · ${a.enVentana} a la vista` +
    (a.excluidos ? ` · ${a.excluidos} excluidos` : '');
  el.querySelector('[data-esc-readmitir]').disabled = !a.excluidos;
  const lista = (a.activos || []).map(x =>
    `<button data-f="${x.f}"${a.actual && a.actual.i === x.i ? ' class="actual"' : ''}>` +
    `<span class="num">${fmtF(x.f)}</span><span class="barra" style="width:${clamp(x.nivel * 2, 4, 100)}%"></span>` +
    `<span class="num">${Fmt.n(x.nivel, 0)} dB</span></button>`).join('');
  el.querySelector('.activos').innerHTML = lista || '<span class="vacio">ningún canal activo</span>';
}

// Diálogo de las listas
function abrirListas() {
  if (!estado) return;
  const sel = $('selListaEd');
  sel.innerHTML = estado.escaner.listas.map(l => `<option value="${esc(l.nombre)}">${esc(l.nombre)}${l.deSerie ? ' · de serie' : ''}</option>`).join('');
  sel.value = estado.escaner.lista;
  $('tListaError').textContent = '';
  $('dlgListas').hidden = false;
  enviar({ c: 'lista', nombre: sel.value });
}

function mostrarLista(o) {
  if ($('dlgListas').hidden) return;
  $('txtLista').value = o.texto;
  $('nomLista').value = o.deSerie ? '' : o.nombre;
  $('nomLista').placeholder = o.deSerie ? 'nombre para guardarla como propia' : 'nombre de la lista';
  $('bBorrarLista').disabled = o.deSerie;
  $('tListaInfo').textContent = `${o.canales} canales` + (o.deSerie ? ' · de serie' : '');
  $('tListaError').textContent = o.error || '';
}

function prepararListas() {
  $('bCerrarListas').onclick = () => { $('dlgListas').hidden = true; };
  $('selListaEd').onchange = e => enviar({ c: 'lista', nombre: e.target.value });
  $('bGuardarLista').onclick = () => {
    const nombre = $('nomLista').value.trim();
    if (!nombre) { $('tListaError').textContent = 'Falta el nombre'; return; }
    if (estado && estado.escaner.listas.some(l => l.deSerie && l.nombre === nombre)) { $('tListaError').textContent = 'Ese nombre es de una lista de serie'; return; }
    enviar({ c: 'listaGuardar', nombre, texto: $('txtLista').value });
    setTimeout(() => {
      const sel = $('selListaEd');
      if (estado) sel.innerHTML = estado.escaner.listas.map(l => `<option value="${esc(l.nombre)}">${esc(l.nombre)}${l.deSerie ? ' · de serie' : ''}</option>`).join('');
      sel.value = nombre;
      enviar({ c: 'lista', nombre });
    }, 600);
  };
  $('bBorrarLista').onclick = () => {
    const nombre = $('selListaEd').value;
    if (!confirm(`¿Borrar la lista «${nombre}»?`)) return;
    enviar({ c: 'listaBorrar', nombre });
    setTimeout(abrirListas, 600);
  };
}

// ---------------------------------------------------------------------------------------------- catálogo de módulos
// Cada módulo es un panel ligado a un bloque del procesado: `datos` son los módulos del servidor que necesita (además
// del resumen del modo), `ancho` y `alto`, las celdas que ocupa en la rejilla de 4 columnas, y `cab`, sus controles.
const opciones = (lista, fmt) => lista.map(([v, t]) => `<option value="${v}">${t}</option>`).join('');
const MODULOS = {
  'fm.canal': { modo: 'fm', titulo: 'Canal · CMA', color: 'var(--canal)', datos: ['fm.canal'], dibujar: panelCanal,
    cab: `<select data-orden="ancho" data-lab-valor="anchoCanal" data-ayuda="fm.ancho">${opciones([[200000, '200 kHz'], [150000, '150 kHz'], [100000, '100 kHz'], [60000, '60 kHz']])}</select>
      <select data-orden="ruido" data-lab-valor="ruido" data-ayuda="fm.ruido"><option value="">sin ruido</option>${opciones([30, 20, 15, 10, 6, 3].map(v => [v, `SNR ${v} dB`]))}</select>
      <button class="interruptor" data-lab="cma" data-orden="cma" data-ayuda="fm.cma">CMA</button>` },
  'fm.mpx': { modo: 'fm', titulo: 'MPX', color: 'var(--suma)', datos: ['fm.mpx'], dibujar: panelMPX,
    cab: `<span class="medida" data-ayuda="fm.desvpico"><span class="etq">Δf pico</span><span class="num" id="tDesvPico">—</span></span>` },
  'fm.piloto': { modo: 'fm', titulo: 'Piloto · PLL', color: 'var(--piloto)', datos: ['fm.piloto'], dibujar: panelPiloto,
    cab: `<span class="etq">Bn</span><select data-orden="bn" data-lab-valor="bnPLL" data-ayuda="fm.bn">${opciones([1, 3, 10, 30, 100].map(v => [v, `${v} Hz`]))}</select>` },
  'fm.relojes': { modo: 'fm', titulo: 'Relojes · audio', color: 'var(--audio)', datos: ['fm.relojes'], dibujar: panelRelojes,
    cab: `<button class="interruptor" data-lab="desenfasis" data-orden="desenfasis" data-ayuda="fm.desenfasis">desénfasis 50 µs</button>
      <button class="interruptor" data-lab="mono" data-orden="mono" data-ayuda="fm.mono">mono</button>` },
  'fm.costas': { modo: 'fm', titulo: 'RDS · Costas', color: 'var(--rds)', datos: ['fm.costas'], dibujar: panelCostas,
    cab: `<button class="interruptor" data-lab="conPiloto" data-orden="piloto" data-ayuda="fm.piloto3">3×piloto</button>
      <button class="interruptor" data-lab="costas" data-orden="costas" data-ayuda="fm.costas">Costas</button>` },
  'fm.gardner': { modo: 'fm', titulo: 'RDS · Gardner', color: 'var(--rds)', datos: ['fm.gardner'], dibujar: panelGardner,
    cab: `<button class="interruptor" data-lab="adaptado" data-orden="adaptado" data-ayuda="fm.adaptado">filtro adaptado</button>
      <button class="interruptor" data-lab="gardner" data-orden="gardner" data-ayuda="fm.gardner">Gardner</button>` },
  'fm.bloques': { modo: 'fm', titulo: 'RDS · bloques', color: 'var(--rds)', datos: ['fm.bloques'], dibujar: panelBloques,
    cab: `<span class="medida" data-ayuda="fm.bler"><span class="etq">BLER</span><span class="num" id="tBLER">—</span></span>
      <span class="medida" data-ayuda="fm.corregidos"><span class="etq">corregidos</span><span class="num" id="tCorregidos">—</span></span>` },
  'fm.datos': { modo: 'fm', titulo: 'RDS · datos', color: 'var(--rds)', datos: [], dibujar: panelDatos,
    cab: `<span class="luz" id="luzSincro" data-ayuda="fm.sincro"></span><span class="etq" id="tSincro" data-ayuda="fm.sincro">sin sincronismo</span>` },
  'fm.banda': { modo: 'fm', titulo: 'Todas las emisoras a la vez', color: 'var(--canal)', datos: [], ancho: 3, alto: 3,
    clase: 'tabla', html: `<div class="desplazable"><table id="tabla"><thead><tr>
      <th data-campo="f" class="activo" data-ayuda="tabla.MHz">MHz</th><th data-campo="sobreSuelo" data-ayuda="tabla.dB">dB</th><th data-campo="nombre" data-ayuda="tabla.PS">PS</th><th data-ayuda="tabla.PI">PI</th><th data-ayuda="tabla.PTY">PTY</th><th data-ayuda="tabla.St">St</th>
      <th data-campo="bler" data-ayuda="tabla.BLER">BLER</th><th data-ayuda="tabla.MER">MER</th><th data-campo="desvioHz" data-ayuda="tabla.Δf portadora">Δf portadora</th><th data-ayuda="tabla.piloto">piloto</th><th data-ayuda="tabla.∠RDS−3θ">∠RDS−3θ</th><th data-ayuda="tabla.RadioTexto">RadioTexto</th>
      </tr></thead><tbody></tbody></table></div>`, pintar: pintarTabla, preparar: prepararTabla,
    cab: `<button class="interruptor" data-lab="bandaActiva" data-orden="bandaActiva" data-ayuda="fm.bandaActiva">monitores activos</button>
      <span class="etq">doble clic para sintonizar</span>` },
  'banco': { modo: 'fm', titulo: 'Banco polifásico WOLA', color: 'var(--canal)', datos: [], dibujar: panelBanco, sinEmisora: true, ancho: 2,
    cab: `<span class="num secundario"></span>` },
  'am.canal': { modo: 'am', titulo: 'Canal · filtro', color: 'var(--canal)', datos: ['am.canal'], dibujar: panelAMCanal, ancho: 2,
    cab: `<select data-orden="amAncho" data-am-valor="ancho" data-ayuda="am.ancho"></select>
      <select data-orden="amSilenciador" data-am-valor="silenciador" data-ayuda="am.silenciador"><option value="">sin silenciador</option>${opciones([-100, -90, -80, -70, -60, -50, -40, -30, -20].map(v => [v, `silenciador ${v} dBFS`]))}</select>` },
  'am.portadora': { modo: 'am', titulo: 'Portadora · PLL', color: 'var(--piloto)', datos: ['am.portadora'], dibujar: panelAMPortadora,
    cab: `<span class="etq">Bn</span><select data-orden="amBn" data-am-valor="bn" data-ayuda="am.bn">${opciones([5, 10, 30, 100].map(v => [v, `${v} Hz`]))}</select>` },
  'am.audio': { modo: 'am', titulo: 'Detector · audio', color: 'var(--audio)', datos: ['am.audio'], dibujar: panelAMAudio,
    cab: `<button class="interruptor" data-am="sincrono" data-orden="amSincrono" data-ayuda="am.sincrono">síncrono</button>` },
  'am.deriva': { modo: 'am', titulo: 'Deriva · 30 s', color: 'var(--piloto)', datos: ['am.deriva'], dibujar: panelAMDeriva, ancho: 2 },
  'nfm.canal': { modo: 'nfm', titulo: 'Canal · AFC', color: 'var(--diferencia)', datos: ['nfm.canal'], dibujar: panelNFMCanal, ancho: 2,
    cab: `<select data-orden="nfmAncho" data-nfm-valor="ancho" data-ayuda="nfm.ancho"></select>
      <select data-orden="nfmSilenciador" data-nfm-valor="silenciador" data-ayuda="nfm.silenciador"><option value="">sin silenciador</option>${opciones([2, 3, 4, 5, 6, 8, 10, 12].map(v => [v, `silenciador ${v} dB`]))}</select>
      <button class="interruptor" data-nfm="c4fm" data-orden="nfmC4fm" data-ayuda="nfm.c4fm">C4FM</button>` },
  'nfm.discriminador': { modo: 'nfm', titulo: 'Discriminador · silenciador', color: 'var(--diferencia)', datos: ['nfm.discriminador'], dibujar: panelNFMDiscriminador,
    cab: `<button class="interruptor" data-nfm="desenfasis" data-orden="nfmDesenfasis" data-ayuda="nfm.desenfasis">desénfasis</button>` },
  'nfm.subtono': { modo: 'nfm', titulo: 'Subtono · CTCSS', color: 'var(--piloto)', datos: ['nfm.subtono'], dibujar: panelNFMSubtono },
  'nfm.deriva': { modo: 'nfm', titulo: 'Deriva · 30 s', color: 'var(--diferencia)', datos: ['nfm.deriva'], dibujar: panelNFMDeriva, ancho: 2 },
  'ysf.ojo': { modo: 'nfm', titulo: 'C4FM · Ojo 4-FSK y sincronismo', color: 'var(--canal)', datos: ['ysf.ojo'], dibujar: panelYSFOjo, ancho: 2,
    cab: `<button class="interruptor" data-nfm="c4fm" data-orden="nfmC4fm" data-ayuda="nfm.c4fm">decodificar voz</button>` },
  'ysf.tramas': { modo: 'nfm', titulo: 'C4FM / YSF · Indicativos y tramas', color: 'var(--canal)', datos: ['ysf.tramas'], ancho: 2, alto: 2,
    pintar: pintarYSFTramas, html: '<div class="ysfMod"></div>' },
  'ysf.vocoder': { modo: 'nfm', titulo: 'Vocoder AMBE+2 / IMBE (MBE)', color: 'var(--piloto)', datos: ['ysf.vocoder'], dibujar: panelYSFVocoder, ancho: 2 },
  'mejora': { modo: 'estrecho', titulo: 'Enhancement', color: 'var(--audio)', datos: [], ancho: 2, pintar: pintarMejora,
    html: `<div class="mejoraMod">
      <div class="fila">
        <span class="etq" data-ayuda="mejora.reductor">reductor</span>
        <div class="grupo">
          <button class="interruptor" data-mejora-reductor="ninguno" data-ayuda="mejora.ninguno">Apagado</button>
          <button class="interruptor" data-mejora-reductor="espectral" data-ayuda="mejora.espectral">Espectral (MMSE)</button>
          <button class="interruptor" data-mejora-reductor="rnnoise" data-ayuda="mejora.rnnoise">RNNoise (RNN)</button>
        </div>
        <span class="hueco"></span>
        <span class="etq" data-ayuda="mejora.nivel">nivel</span>
        <select data-orden="mejoraNivel" data-mejora-valor="nivel" data-ayuda="mejora.nivel">
          <option value="suave">Suave</option><option value="medio">Medio</option><option value="fuerte">Fuerte</option>
        </select>
      </div>
      <div class="fila">
        <button class="interruptor" data-mejora-bool="declicker" data-orden="mejoraDeclicker" data-ayuda="mejora.declicker">De-clicker FM</button>
        <button class="interruptor" data-mejora-bool="agc" data-orden="mejoraAgc" data-ayuda="mejora.agc">AGC voz</button>
        <span class="hueco"></span>
        <span class="estadoMejora secundario" data-ayuda="mejora.estado"></span>
      </div>
      <div class="medidas"></div>
    </div>` },
  'nfm.canales': { modo: 'nfm', titulo: 'Canales', color: 'var(--diferencia)', datos: [], ancho: 2, alto: 2, pintar: pintarCanalesBanda,
    html: `<div class="canalesMod"><div class="fila">` +
      `<button class="interruptor" data-canales-todos="1" data-ayuda="canales.todos">Todos</button>` +
      `<button class="interruptor" data-canales-todos="0" data-ayuda="canales.ninguno">Ninguno</button>` +
      `<span class="hueco"></span><span class="etq" data-ayuda="esc.umbral">actividad</span>` +
      `<select data-orden="escanerUmbral" data-ayuda="esc.umbral">${opciones([6, 8, 10, 12, 15, 20].map(v => [v, `${v} dB`]))}</select></div>` +
      `<div class="info secundario"></div>` +
      `<div class="canalesSubcab" hidden><span>Canales 1–8 · clásicos</span><span>Canales 9–16 · ampliados</span></div>` +
      `<div class="canalesLista"></div>` +
      `<div class="canalesAnadir" hidden>` +
        `<input type="text" class="canalInFrec" placeholder="MHz (ej. 144.500)" data-ayuda="canales.anadirFrec">` +
        `<input type="text" class="canalInNom" placeholder="nombre (opcional)" data-ayuda="canales.anadirNom">` +
        `<button class="interruptor" data-canal-anadir="1" data-ayuda="canales.anadir">+ Añadir</button>` +
        `</div></div>` },
  'sondas': { modo: 'am', titulo: 'Sondas', color: 'var(--diferencia)', datos: [], alto: 1, pintar: pintarSondas,
    html: `<div class="esc"><div class="fila"><button class="interruptor" data-vigilar data-ayuda="sondas.vigilar">▶ Vigilar</button>
      <span class="etq">Mayús + clic para marcar</span></div>
      <div class="fila"><span class="etq" data-ayuda="esc.umbral">activo si destaca</span><select data-orden="escanerUmbral" data-ayuda="esc.umbral">${opciones([6, 8, 10, 12, 15, 20].map(v => [v, `${v} dB`]))}</select></div>
      <div class="info secundario"></div><div class="activos"></div></div>` },
  'escaner': { modo: 'estrecho', titulo: 'Escáner', color: 'var(--diferencia)', datos: [], alto: 2, pintar: pintarEscaner,
    html: `<div class="esc">
      <div class="fila"><select data-esc-lista data-ayuda="esc.lista"></select><button class="interruptor" data-esc-activo data-ayuda="esc.activo">▶ escanear</button></div>
      <div class="fila"><span class="etq" data-ayuda="esc.umbral">activo si destaca</span><select data-orden="escanerUmbral" data-ayuda="esc.umbral">${opciones([6, 8, 10, 12, 15, 20].map(v => [v, `${v} dB`]))}</select></div>
      <div class="actual" data-ayuda="esc.actual"><span class="f num">—</span><span class="nombre"></span><span class="nivel num"></span><button data-esc-excluir data-ayuda="esc.excluir">excluir</button></div>
      <div class="info secundario" data-ayuda="esc.info"></div>
      <div class="activos" data-ayuda="esc.activos"></div>
      <div class="fila"><button data-esc-editar data-ayuda="esc.editar">editar listas…</button><button data-esc-readmitir data-ayuda="esc.readmitir">readmitir excluidos</button></div>
    </div>` },
  'adsb.mapa': { modo: 'adsb', titulo: 'Mapa', color: 'var(--suma)', datos: ['adsb.aviones'], dibujar: panelADSBMapa, ancho: 2, alto: 2,
    preparar: prepararMapa,
    cab: `<select data-mapa-fondo data-ayuda="adsb.fondo"><option value="dibujado">dibujado</option><option value="osm">OpenStreetMap</option></select>
      <button class="interruptor" data-mapa-trazas data-ayuda="adsb.trazas">trazas</button>
      <button class="interruptor" data-mapa-centrar data-ayuda="adsb.centrar">centrar</button>
      <button class="interruptor" data-mapa-receptor data-ayuda="adsb.receptor">receptor…</button>` },
  'adsb.lista': { modo: 'adsb', titulo: 'Aviones', color: 'var(--suma)', datos: ['adsb.aviones'], ancho: 2, clase: 'tabla',
    html: `<div class="desplazable"><table class="tablaADSB"><thead><tr></tr></thead><tbody></tbody></table></div>`,
    pintar: pintarListaADSB, preparar: prepararListaADSB, cab: `<span class="etq">clic: elegir · cabecera: ordenar</span>` },
  'adsb.detalle': { modo: 'adsb', titulo: 'Avión elegido', color: 'var(--suma)', datos: ['adsb.aviones'], ancho: 2,
    html: `<div class="ficha"></div>`, pintar: pintarDetalleADSB },
  'adsb.cpr': { modo: 'adsb', titulo: 'Posición · CPR', color: 'var(--diferencia)', datos: ['adsb.aviones'], dibujar: panelADSBCPR, ancho: 2 },
  'adsb.pulsos': { modo: 'adsb', titulo: 'Pulsos · PPM · CRC', color: 'var(--canal)', datos: ['adsb.pulsos'], dibujar: panelADSBPulsos, ancho: 4,
    preparar: p => {
      const b = p.querySelector('[data-adsb-congelar]');
      b.classList.toggle('on', adsb.congelar);
      b.onclick = () => { adsb.congelar = !adsb.congelar; b.classList.toggle('on', adsb.congelar); };
    },
    cab: `<button class="interruptor" data-adsb-congelar data-ayuda="adsb.congelar">congelar</button>` },
  'adsb.mensajes': { modo: 'adsb', titulo: 'Mensajes', color: 'var(--canal)', datos: ['adsb.mensajes', 'adsb.aviones'], ancho: 4,
    html: `<div class="lista mensajesADSB"></div>`, pintar: pintarMensajesADSB, preparar: prepararMensajesADSB,
    cab: `<select data-adsb-filtro data-ayuda="adsb.filtro"><option value="todos">todos</option><option value="adsb">ADS-B (DF17/18)</option>
      <option value="radar">respuestas a radar (DF0/4/5/11/16)</option><option value="commb">Comm-B (DF20/21)</option><option value="posicion">posiciones</option></select>
      <button class="interruptor" data-adsb-pausa data-ayuda="adsb.pausa">pausa</button>` },
  'adsb.trafico': { modo: 'adsb', titulo: 'Tráfico · 60 s', color: 'var(--canal)', datos: ['adsb.trafico'], dibujar: panelADSBTrafico, ancho: 2,
    cab: `<span class="etq" data-ayuda="adsb.umbral">umbral</span><select data-orden="adsbUmbral" data-adsb-valor="umbral" data-ayuda="adsb.umbral">${opciones([4, 5, 6, 8, 10, 12].map(v => [v, `${v} dB`]))}</select>` },
  'barrido.control': { modo: 'barrido', titulo: 'Barrido', color: 'var(--canal)', datos: ['barrido.resumen'],
    pintar: pintarControlBarrido, preparar: prepararControlBarrido,
    html: `<div class="barridoCtl">
      <div class="fila"><span class="etq" data-ayuda="barrido.rango">de</span><input data-b-desde size="5" data-ayuda="barrido.rango"><span class="etq">a</span><input data-b-hasta size="5" data-ayuda="barrido.rango"><span class="etq">MHz</span><button data-b-ir data-ayuda="barrido.rango">ir</button></div>
      <div class="fila"><button data-b-zoom="2" data-ayuda="barrido.alejar">−</button><button data-b-zoom="0.5" data-ayuda="barrido.acercar">+</button><button data-b-mover="-0.5" data-ayuda="barrido.mover">◀</button><button data-b-mover="0.5" data-ayuda="barrido.mover">▶</button><button data-b-mapa data-ayuda="barrido.mapa">rehacer el mapa</button><span class="num secundario" data-b-anchos data-ayuda="barrido.anchos"></span></div>
      <div class="fila"><select data-b-puntos data-ayuda="barrido.resolucion"></select></div>
      <div class="fila"><button class="interruptor" data-b-traza="actual" data-ayuda="barrido.actual">actual</button><button class="interruptor" data-b-traza="media" data-ayuda="barrido.media">media</button><select data-b-nmedia data-ayuda="barrido.nmedia">${opciones([4, 10, 30].map(v => [v, `de ${v}`]))}</select></div>
      <div class="fila"><button class="interruptor" data-b-traza="maximo" data-ayuda="barrido.maximo">máximo retenido</button><button data-b-borrar data-ayuda="barrido.borrar">borrar máximo</button></div>
      <div class="medidas"></div>
      <p class="nota">Arrastra sobre el espectro para acercar un trozo; clic en una señal para saber qué es.</p>
    </div>` },
  'barrido.bandas': { modo: 'barrido', titulo: 'Bandas a la vista', color: 'var(--suma)', datos: ['barrido.resumen'], ancho: 2, clase: 'tabla',
    html: `<div class="desplazable"><table class="tablaADSB"><thead><tr><th data-ayuda="barrido.bandas.banda">banda</th><th data-ayuda="barrido.bandas.mhz">MHz</th>
      <th data-ayuda="barrido.bandas.max">máx dBFS</th><th data-ayuda="barrido.bandas.sobre">sobre el ruido</th><th data-ayuda="barrido.bandas.ocupada">ocupada</th><th></th></tr></thead><tbody></tbody></table></div>`,
    pintar: pintarBandasBarrido, preparar: prepararBandasBarrido, cab: `<span class="etq">clic: acercar la banda</span>` },
  'cadena': { modo: '*', titulo: 'Cadena de procesado', color: 'var(--canal)', datos: ['cadena'], ancho: 2, alto: 2,
    pintar: pintarCadena, preparar: prepararCadena,
    html: `<div class="cadena"><div class="diagrama"></div><div class="detalle"><div class="texto"></div><canvas></canvas></div></div>`,
    cab: `<span class="etq" data-cadena-estado data-ayuda="cadena.estado"></span><button data-cadena-reparar data-ayuda="cadena.reparar">reparar todo</button>` },
  'escenas': { modo: 'fm-am', titulo: 'Qué oír aquí', color: 'var(--diferencia)', datos: [], pintar: pintarEscenas, preparar: prepararEscenas,
    html: `<div class="escenas"></div>` },
  'frontal': { modo: '*', sinBarrido: true, titulo: 'Frontal del HackRF', color: 'var(--canal)', datos: [], pintar: pintarFrontal,
    html: `<div class="medidas"></div><p class="nota">ν̂ = E[x²] / 2E|x|²: la banda es circular salvo por el desequilibrio, así que y = x − ν̂·x* lo anula en primer orden.</p>`,
    cab: `<button class="interruptor" data-lab="corregirIQ" data-orden="iq" data-ayuda="iq">corregir IQ</button>` },
  'sistema': { modo: '*', titulo: 'Tiempo real', color: 'var(--texto2)', datos: [], pintar: pintarSistema, html: `<div class="medidas"></div>` },
};

// Vistas de serie de cada modo (pestañas), cada una con sus módulos en orden.
const VISTAS_SERIE = {
  // La primera pestaña de cada modo, «Escuchar», con lo justo; las demás, de laboratorio.
  fm: [{ nombre: 'Escuchar', modulos: ['fm.banda', 'escenas', 'fm.datos'] },
    { nombre: 'Emisora', modulos: ['fm.canal', 'fm.mpx', 'fm.piloto', 'fm.relojes', 'fm.costas', 'fm.gardner', 'fm.bloques', 'fm.datos'] },
    { nombre: 'Banda', modulos: ['banco', 'frontal', 'sistema'] },
    { nombre: 'Cadena', cadena: true, modulos: ['cadena', 'fm.canal'] }],   // la tabla, sólo en «Escuchar»
  am: [{ nombre: 'Escuchar', modulos: ['escenas', 'sondas', 'mejora', 'am.canal', 'am.audio', 'am.portadora'] },
    { nombre: 'Receptor', modulos: ['am.canal', 'am.portadora', 'escaner', 'am.audio', 'am.deriva'] },
    { nombre: 'Frontal', modulos: ['frontal', 'sistema'] },
    { nombre: 'Cadena', cadena: true, modulos: ['cadena', 'am.canal'] }],
  nfm: [{ nombre: 'Escuchar', modulos: ['nfm.canales', 'mejora', 'nfm.canal', 'nfm.subtono', 'nfm.discriminador'] },
    { nombre: 'Receptor', modulos: ['nfm.canal', 'nfm.discriminador', 'escaner', 'nfm.subtono', 'nfm.deriva'] },
    { nombre: 'C4FM', modulos: ['ysf.ojo', 'ysf.tramas', 'ysf.vocoder'] },
    { nombre: 'Frontal', modulos: ['frontal', 'sistema'] },
    { nombre: 'Cadena', cadena: true, modulos: ['cadena', 'nfm.canal'] }],
  adsb: [{ nombre: 'Tráfico', modulos: ['adsb.mapa', 'adsb.lista', 'adsb.detalle'] },
    { nombre: 'Señal', modulos: ['adsb.pulsos', 'adsb.cpr', 'adsb.trafico'] },
    { nombre: 'Mensajes', modulos: ['adsb.mensajes', 'adsb.detalle', 'adsb.trafico'] },
    { nombre: 'Frontal', modulos: ['frontal', 'sistema'] },
    { nombre: 'Cadena', cadena: true, modulos: ['cadena', 'adsb.pulsos'] }],
  barrido: [{ nombre: 'Barrido', modulos: ['barrido.control', 'barrido.bandas', 'sistema'] },
    { nombre: 'Cadena', cadena: true, modulos: ['cadena', 'barrido.control'] }],
};
const AYUDA = {
  fm: 'Clic en una señal: sintonizarla y ver qué es (⌥ exacto) · lupas o + −: acercar y alejar (fs) · ◀ ▶ o arrastrar: mover la banda · ← → ±100 kHz',
  am: 'Clic: sintonizar (⌥ exacto) · Mayús + clic: sonda · lupas o + −: acercar y alejar (fs) · ◀ ▶ o arrastrar: mover banda · ← → un paso',
  nfm: 'Clic: sintonizar (⌥ exacto) · lupas o + −: acercar y alejar (fs) · ◀ ▶ o arrastrar: mover banda · ← → un paso',
  adsb: 'Clic en una señal: qué es · mapa: arrastrar, rueda para acercar, clic en un avión para elegirlo · lista y mensajes: clic para elegir',
  barrido: 'Mapa de arriba: arrastrar la ventana o clic para llevarla ahí · lupas o + −: acercar y alejar · ◀ ▶ o ← →: media ventana · arrastrar en el espectro: acercar ese trozo',
};

// Las vistas de cada modo, como las haya dejado este navegador (se recuerdan aquí, no en el servidor).
let vistas = JSON.parse(JSON.stringify(VISTAS_SERIE));
try {
  const v = JSON.parse(localStorage.getItem('sintonia.vistas.2') || 'null');
  if (v) for (const m of Object.keys(VISTAS_SERIE)) {
    if (Array.isArray(v[m]) && v[m].length === VISTAS_SERIE[m].length)
      vistas[m] = v[m].map((x, k) => ({ nombre: VISTAS_SERIE[m][k].nombre, cadena: VISTAS_SERIE[m][k].cadena,
        modulos: (x.modulos || []).filter(id => MODULOS[id]) }));
  }
} catch (_) {}
const vistaActiva = Object.fromEntries(Object.keys(VISTAS_SERIE).map(m => [m, 0]));
const guardarVistas = () => { try { localStorage.setItem('sintonia.vistas.2', JSON.stringify(vistas)); } catch (_) {} };
// Incorpora cambios de módulos una sola vez a las vistas guardadas en el navegador.
try {
  if (!localStorage.getItem('sintonia.sondas.1')) {
    const ms = vistas.am[0].modulos;
    if (!ms.includes('sondas')) {
      const i = ms.indexOf('escaner');
      if (i >= 0) ms.splice(i, 1, 'sondas');
      else ms.unshift('sondas');
    }
    guardarVistas();
    localStorage.setItem('sintonia.sondas.1', '1');
  }
  if (!localStorage.getItem('sintonia.nfmCanales.1')) {
    const ms = vistas.nfm[0].modulos;
    const i = ms.indexOf('escenas');
    if (i >= 0) ms.splice(i, 1, 'nfm.canales');
    else if (!ms.includes('nfm.canales')) ms.unshift('nfm.canales');
    guardarVistas();
    localStorage.setItem('sintonia.nfmCanales.1', '1');
  }
  if (!localStorage.getItem('sintonia.mejora.1')) {
    const am0 = vistas.am[0].modulos;
    if (!am0.includes('mejora')) {
      const i = am0.indexOf('am.canal');
      if (i >= 0) am0.splice(i, 0, 'mejora'); else am0.push('mejora');
    }
    const nfm0 = vistas.nfm[0].modulos;
    if (!nfm0.includes('mejora')) {
      const i = nfm0.indexOf('nfm.canal');
      if (i >= 0) nfm0.splice(i, 0, 'mejora'); else nfm0.push('mejora');
    }
    guardarVistas();
    localStorage.setItem('sintonia.mejora.1', '1');
  }
  // Las sondas pasan a ser sólo de AM: se retiran de cualquier pestaña de NFM.
  let limpioNFM = false;
  for (const v of vistas.nfm) {
    const antes = v.modulos.length;
    v.modulos = v.modulos.filter(id => id !== 'sondas');
    if (v.modulos.length !== antes) limpioNFM = true;
  }
  if (limpioNFM) guardarVistas();
} catch (_) {}

const vistaDe = m => vistas[m][vistaActiva[m]];

/// Dice al servidor qué módulos tiene a la vista este navegador: sólo se calculan y se mandan esos.
function suscribir() {
  if (!modo) { enviar({ c: 'modulos', v: '' }); return; }
  const ids = new Set([modo + '.resumen']);
  if (modo === 'barrido') ids.add('barrido.panorama');   // el mapa de la barra, con cualquier vista
  for (const id of vistaDe(modo).modulos) for (const d of MODULOS[id].datos) ids.add(d);
  enviar({ c: 'modulos', v: [...ids].join(',') });
}

const deEsteModo = m => m.modo === modo || (m.modo === '*' && !(m.sinBarrido && modo === 'barrido')) ||
  (m.modo === 'fm-am' && (modo === 'fm' || modo === 'am')) ||
  (m.modo === 'estrecho' && (modo === 'am' || modo === 'nfm')) || (m.modo === 'radio' && !!modo && modo !== 'adsb' && modo !== 'barrido');

/// Monta la rejilla de la vista activa del modo: cada módulo con su cabecera, sus controles y su lienzo o su HTML.
function construirVista() {
  const main = $('vista');
  main.classList.remove('ampliado');
  if (!modo) { main.innerHTML = ''; return; }
  const v = vistaDe(modo);
  let celdas = 0;
  main.innerHTML = v.modulos.map((id, k) => {
    // en la pestaña «Cadena», el panel del bloque elegido va al lado del diagrama, con su altura y dos columnas
    const m = MODULOS[id], lateral = v.cadena && k > 0 && id !== 'cadena';
    const an = lateral ? 2 : m.ancho || 1, al = lateral ? 2 : m.alto || 1;
    celdas += an * al;
    return `<div class="panel${m.clase ? ' ' + m.clase : ''}" data-mod="${id}" style="grid-column: span ${an}; grid-row: span ${al}">
      <div class="cab"><span class="punto" style="background:${m.color}"></span><span class="titulo" data-ayuda="mod:${id}">${m.titulo}</span><span class="hueco"></span>${m.cab || ''}
        <span class="edicion"><button data-mover="-1" data-ayuda="mod.antes">◀</button><button data-mover="1" data-ayuda="mod.despues">▶</button><button data-quitar data-ayuda="mod.quitar">✕</button></span></div>
      ${m.html ? `<div class="cuerpo">${m.html}</div>` : '<canvas></canvas>'}</div>`;
  }).join('') || '<div class="vacio">Sin módulos en esta vista: «✎ módulos» y añádelos.</div>';
  main.style.gridTemplateRows = `repeat(${Math.max(1, Math.ceil(celdas / 4))}, minmax(0, 1fr))`;
  for (const p of main.querySelectorAll('.panel')) { const m = MODULOS[p.dataset.mod]; if (m.preparar) m.preparar(p); }
  $('segVistas').innerHTML = vistas[modo].map((x, k) => `<button data-vista="${k}"${k === vistaActiva[modo] ? ' class="activo"' : ''}>${x.nombre}</button>`).join('');
  $('segVistas').hidden = vistas[modo].length < 2;
  $('tAyuda').textContent = AYUDA[modo];
  const disponibles = Object.keys(MODULOS).filter(id => deEsteModo(MODULOS[id]) && !v.modulos.includes(id));
  $('selAnadir').innerHTML = '<option value="">+ añadir módulo…</option>' + disponibles.map(id => `<option value="${id}">${MODULOS[id].titulo}</option>`).join('');
  $('selAnadir').disabled = !disponibles.length;
  pintarControles();
  pintarCabeceras();
  suscribir();
  sucio.vista = sucio.html = true;
}

function editarVista(cambio) {
  cambio(vistaDe(modo).modulos);
  guardarVistas();
  construirVista();
}

function dibujarVista() {
  for (const p of document.querySelectorAll('#vista .panel')) {
    if (p.offsetParent === null) continue;
    const m = MODULOS[p.dataset.mod];
    if (!m.dibujar) continue;
    const [g, w, h] = preparar(p.querySelector('canvas'));
    if (!estado || !estado.funcionando) continue;
    const datos = m.sinEmisora ? true : (modo === 'am' ? amRes : modo === 'nfm' ? nfmRes : modo === 'adsb' ? adsbRes : modo === 'barrido' ? barridoRes : emisora);
    if (!datos) continue;
    PANEL = p.dataset.mod;
    try { m.dibujar(g, w, h, datos); } catch (err) { console.error(p.dataset.mod, err); }
    PANEL = '';
  }
}

function pintarHTML() {
  for (const p of document.querySelectorAll('#vista .panel')) {
    const m = MODULOS[p.dataset.mod];
    if (m.pintar) try { m.pintar(p); } catch (err) { console.error(p.dataset.mod, err); }
  }
}

// ---------------------------------------------------------------------------------------------- barra y controles
const fmtPaso = p => p < 1000 ? `${p} Hz` : (Math.abs(p - 25000 / 3) < 1 ? '8,33 kHz' : `${Fmt.n(p / 1000, p % 1000 ? (p % 100 ? 2 : 1) : 0).replace('.', ',')} kHz`);

/// Frecuencia del dial: la AM por debajo de 30 MHz va en kHz.
function pintarFrecuencia(s) {
  if (!s) { $('tFrec').textContent = '—'; return; }
  if (s.modo === 'barrido') { $('tFrec').textContent = `${s.barrido.desde}–${s.barrido.hasta}`; $('tUd').textContent = 'MHz'; return; }
  const f = s.frecuencia, enKHz = s.modo !== 'fm' && f < 30e6;
  $('tFrec').textContent = enKHz ? Fmt.n(f / 1000, f % 1000 ? 1 : 0) : Fmt.mhz(f, f % 1000 ? (f % 10 ? 4 : 5) : 3);
  $('tUd').textContent = enKHz ? 'kHz' : 'MHz';

}

/// Lo que dicen los controles de los módulos (interruptores y desplegables), según el estado.
function pintarControles() {
  const s = estado;
  for (const b of document.querySelectorAll('[data-lab]')) b.classList.toggle('on', !!(s && s.lab[b.dataset.lab]));
  for (const b of document.querySelectorAll('[data-am]')) b.classList.toggle('on', !!(s && s.am[b.dataset.am]));
  for (const b of document.querySelectorAll('[data-nfm]')) b.classList.toggle('on', !!(s && s.nfm[b.dataset.nfm]));
  for (const b of document.querySelectorAll('[data-mejora-reductor]'))
    b.classList.toggle('on', !!(s && s.mejora && s.mejora.reductor === b.dataset.mejoraReductor));
  for (const b of document.querySelectorAll('[data-mejora-bool]'))
    b.classList.toggle('on', !!(s && s.mejora && s.mejora[b.dataset.mejoraBool]));
  if (!s) return;
  for (const sel of document.querySelectorAll('select[data-lab-valor]')) {
    const v = s.lab[sel.dataset.labValor];
    sel.value = v === null ? '' : String(v);
  }
  for (const sel of document.querySelectorAll('select[data-am-valor]')) {
    if (sel.dataset.orden === 'amAncho' && sel.options.length !== s.am.anchos.length)
      sel.innerHTML = s.am.anchos.map(v => `<option value="${v}">±${Fmt.n(v / 2000, 1)} kHz</option>`).join('');
    const v = s.am[sel.dataset.amValor];
    sel.value = v === null ? '' : String(v);
  }
  for (const sel of document.querySelectorAll('select[data-adsb-valor]')) if (s.adsb) sel.value = String(s.adsb[sel.dataset.adsbValor]);
  for (const sel of document.querySelectorAll('select[data-mejora-valor]')) if (s.mejora) sel.value = String(s.mejora[sel.dataset.mejoraValor]);
  for (const sel of document.querySelectorAll('select[data-nfm-valor]')) {
    if (sel.dataset.orden === 'nfmAncho' && sel.options.length !== s.nfm.anchos.length)
      sel.innerHTML = s.nfm.anchos.map(v => `<option value="${v}">±${Fmt.n(v / 2000, 2)} kHz</option>`).join('');
    const v = s.nfm[sel.dataset.nfmValor];
    sel.value = v === null ? '' : String(v);
  }
}

function pintarEstado() {
  const s = estado;
  const bSondas = $('bVigilarSondas');
  bSondas.disabled = !s || s.modo !== 'am' || !s.sondas.marcas.length;
  bSondas.classList.toggle('on', !!(s && s.modo === 'am' && s.sondas.activo));
  bSondas.textContent = s?.modo === 'am' && s.sondas.activo ? '■ Parar vigilancia' :
    `▶ Vigilar sondas (${s?.modo === 'am' ? s.sondas.marcas.length : 0})`;
  const nuevo = s ? s.modo : null;
  if (nuevo !== modo) {
    modo = nuevo;
    clearTimeout(rf.tZoom); rf.tZoom = null; rf.fsPedido = null;
    emisora = null; amRes = null; nfmRes = null; ysfOjo = null; ysfTramas = null; ysfVocoder = null;
    olvidarADSB();
    olvidarBarrido();
    cadenaDatos = null;
    for (const k of Object.keys(bloques)) delete bloques[k];
    for (const m of ['fm', 'am', 'nfm', 'adsb', 'barrido']) document.body.classList.toggle('modo-' + m, (modo || 'fm') === m);
    construirVista();
    pintarCabeceras();
    pintarCabecerasAM();
    pintarCabecerasNFM();
    pintarCabecerasADSB();
    pintarCabecerasBarrido();
  }
  document.body.classList.toggle('es-fichero', !!(s && s.esFichero));
  for (const b of document.querySelectorAll('#segModo button')) b.classList.toggle('activo', !!s && b.dataset.modo === s.modo);
  if (cambio.a && s && s.modo === cambio.a && (s.funcionando || s.error || s.deseada === 'parada' || Date.now() - cambio.t > 8000)) {
    cambio.a = null;
    $('cambiando').hidden = true;
  }
  $('tFuente').textContent = s ? s.fuente : 'Sin conexión';
  $('luzFuente').classList.toggle('on', !!(s && s.funcionando));
  const selFs = $('selFs');
  const claveFs = s ? s.muestreos.join(',') + '|' + s.fsRecomendada : '';
  if (s && selFs.dataset.clave !== claveFs) {
    selFs.innerHTML = s.muestreos.map(v => `<option value="${v}">${Fmt.n(v / 1e6, 1)} Msps${v === s.fsRecomendada ? ' · recomendada' : ''}</option>`).join('');
    selFs.dataset.clave = claveFs;
  }
  if (s && !rf.tZoom) selFs.value = String(s.esFichero && s.fs ? s.fs : s.fsPreferida);
  selFs.disabled = !s || s.esFichero;
  pintarFrecuencia(s);
  $('tBanda').textContent = s && s.banda && s.modo !== 'barrido' ? s.banda : '';
  pintarBandasModo();
  $('tDipolo').textContent = s && s.modo ? textoDipolo(s.frecuencia) : '';
  pintarADC(s);
  const selPaso = $('selPaso');
  if (s && selPaso.options.length !== s.am.pasos.length)
    selPaso.innerHTML = s.am.pasos.map(v => `<option value="${v}">paso ${fmtPaso(v)}</option>`).join('');
  if (s && s.modo !== 'fm') selPaso.value = String(s.am.pasos.find(v => Math.abs(v - s[s.modo].paso) < 0.5) ?? '');
  const sinGanancias = !s || s.esFichero;
  for (const id of ['selLNA', 'vgaMenos', 'vgaMas', 'chkAmp', 'chkAuto']) $(id).disabled = sinGanancias;
  if (s) {
    $('selLNA').value = String(s.lna);
    $('tVGA').textContent = String(s.vga);
    $('chkAmp').checked = s.amp;
    $('chkAuto').checked = s.gananciaAuto;
  }
  const bG = $('bGrabar');
  bG.disabled = !s || !s.funcionando;
  bG.classList.toggle('grabando', !!(s && s.grabando));
  $('iGrabar').textContent = s && s.grabando ? '⏹' : '⏺';
  $('tGrabar').textContent = s && s.grabando ? `grabando ${Fmt.n(s.segundosGrabados, 0)} s` : 'Grabar IQ';
  $('aviso').hidden = !(s && s.error);
  if (s && s.error) $('tAviso').textContent = s.error;
  $('avisoUSB').hidden = !(s && s.frontal.usbRecientes > 0);
  pintarControles();
  if (!s) { pintarCabeceras(); pintarCabecerasAM(); pintarCabecerasNFM(); pintarCabecerasADSB(); }
}

const cambio = { a: null, t: 0 };

function preparaControles() {
  $('selLNA').innerHTML = [0, 8, 16, 24, 32, 40].map(v => `<option value="${v}">${v}</option>`).join('');
  $('bMenos').onclick = () => enviar({ c: 'paso', v: -1 });
  $('bMas').onclick = () => enviar({ c: 'paso', v: 1 });
  $('selFs').onchange = e => { clearTimeout(rf.tZoom); rf.tZoom = null; rf.fsPedido = null; enviar({ c: 'fs', v: Number(e.target.value) }); };
  $('selPaso').onchange = e => estado && enviar({ c: estado.modo + 'Paso', v: Number(e.target.value) });
  prepararListas();
  prepararReceptor();
  prepararFicha();
  const ganancias = cambios => estado && enviar(Object.assign({ c: 'ganancias', lna: estado.lna, vga: estado.vga, amp: estado.amp }, cambios));
  $('selLNA').onchange = e => ganancias({ lna: Number(e.target.value) });
  $('vgaMenos').onclick = () => estado && ganancias({ vga: clamp(estado.vga - 2, 0, 62) });
  $('vgaMas').onclick = () => estado && ganancias({ vga: clamp(estado.vga + 2, 0, 62) });
  $('chkAmp').onchange = e => ganancias({ amp: e.target.checked });
  $('chkAuto').onchange = e => enviar({ c: 'auto', v: e.target.checked });
  $('bGrabar').onclick = () => enviar({ c: 'grabar' });
  $('bC4FMBadge').onclick = () => {
    if (modo !== 'nfm') return;
    const i = vistas.nfm.findIndex(v => v.nombre === 'C4FM');
    if (i >= 0) { vistaActiva.nfm = i; construirVista(); }
  };
  // modo: común a todos los navegadores; mientras el servidor cambia, un aviso
  for (const b of document.querySelectorAll('#segModo button')) {
    b.addEventListener('click', () => {
      if (!estado) return;
      if (estado.modo === b.dataset.modo) {
        if (b.dataset.modo !== 'adsb' && b.dataset.modo !== 'barrido') enviar({ c: 'modo', v: b.dataset.modo });
        return;
      }
      cambio.a = b.dataset.modo; cambio.t = Date.now();
      $('tCambiando').textContent = `Cambiando a ${b.textContent}: se para la fuente y se vuelve a arrancar…`;
      $('cambiando').hidden = false;
      enviar({ c: 'modo', v: b.dataset.modo });
    });
  }
  $('segBanda').addEventListener('click', e => {
    const b = e.target.closest('button[data-banda]');
    if (b && !b.disabled && estado) enviar({ c: 'banda', id: b.dataset.banda });
  });
  // controles de los módulos (se montan y desmontan con la vista: por delegación)
  const main = $('vista');
  main.addEventListener('click', e => {
    const b = e.target.closest('button');
    if (!b || !estado) return;
    if (b.dataset.lab !== undefined) enviar({ c: b.dataset.orden, v: !estado.lab[b.dataset.lab] });
    else if (b.dataset.am !== undefined) enviar({ c: b.dataset.orden, v: !estado.am[b.dataset.am] });
    else if (b.dataset.nfm !== undefined) enviar({ c: b.dataset.orden, v: !estado.nfm[b.dataset.nfm] });
    else if (b.dataset.mejoraReductor !== undefined) enviar({ c: 'mejoraReductor', v: b.dataset.mejoraReductor });
    else if (b.dataset.mejoraBool !== undefined && estado.mejora) enviar({ c: b.dataset.orden, v: !estado.mejora[b.dataset.mejoraBool] });
    else if (b.dataset.canalActivo !== undefined) enviar({ c: 'canalActivo', i: Number(b.dataset.canalActivo) });
    else if (b.dataset.canalesTodos !== undefined) enviar({ c: 'canalesTodos', v: b.dataset.canalesTodos === '1' });
    else if (b.dataset.canalEnfocar !== undefined) enviar({ c: 'canalEnfocar', i: Number(b.dataset.canalEnfocar) });
    else if (b.dataset.canalQuitar !== undefined) enviar({ c: 'canalQuitar', i: Number(b.dataset.canalQuitar) });
    else if (b.dataset.canalAnadir !== undefined) {
      const box = b.closest('.canalesAnadir');
      const fTxt = (box.querySelector('.canalInFrec').value || '').trim().replace(',', '.');
      const fMHz = Number(fTxt);
      const nom = (box.querySelector('.canalInNom').value || '').trim();
      if (Number.isFinite(fMHz) && fMHz > 0) {
        enviar({ c: 'canalAnadir', f: Math.round(fMHz * 1e6), nombre: nom });
        box.querySelector('.canalInFrec').value = '';
        box.querySelector('.canalInNom').value = '';
      }
    }
    else if (b.dataset.irBanda !== undefined) enviar({ c: 'banda', id: b.dataset.irBanda });
    else if (b.dataset.vigilar !== undefined) enviar({ c: 'vigilar', v: !estado.sondas.activo });
    else if (b.dataset.sondaQuitar !== undefined) enviar({ c: 'sonda', f: Number(b.dataset.sondaQuitar), v: false });
    else if (b.dataset.escActivo !== undefined) enviar({ c: 'escaner', v: !estado.escaner.activo });
    else if (b.dataset.escExcluir !== undefined) enviar({ c: 'escanerExcluir' });
    else if (b.dataset.escReadmitir !== undefined) enviar({ c: 'escanerReadmitir' });
    else if (b.dataset.escEditar !== undefined) abrirListas();
    else if (b.dataset.f !== undefined) enviar({ c: 'sintonizar', f: Number(b.dataset.f) });
    else if (b.dataset.quitar !== undefined) {
      const id = b.closest('.panel').dataset.mod;
      editarVista(l => l.splice(l.indexOf(id), 1));
    } else if (b.dataset.mover !== undefined) {
      const id = b.closest('.panel').dataset.mod, d = Number(b.dataset.mover);
      editarVista(l => { const i = l.indexOf(id), j = i + d; if (j >= 0 && j < l.length) [l[i], l[j]] = [l[j], l[i]]; });
    }
  });
  main.addEventListener('keydown', e => {
    if (e.key === 'Enter' && e.target.matches('.canalInFrec, .canalInNom')) {
      const btn = e.target.closest('.canalesAnadir')?.querySelector('[data-canal-anadir]');
      if (btn) btn.click();
    }
  });
  main.addEventListener('change', e => {
    if (e.target.matches('[data-esc-lista]')) { enviar({ c: 'escanerLista', nombre: e.target.value }); return; }
    const s = e.target.closest('select[data-orden]');
    if (s) enviar({ c: s.dataset.orden, v: s.dataset.mejoraValor !== undefined ? s.value : (s.value === '' ? null : Number(s.value)) });
  });
  // doble clic en un panel: ampliar
  main.addEventListener('dblclick', e => {
    const p = e.target.closest('.panel');
    if (!p || e.target.closest('.cab') || p.classList.contains('tabla')) return;
    const ya = p.classList.contains('grande');
    for (const x of main.querySelectorAll('.panel')) x.classList.remove('grande');
    main.classList.toggle('ampliado', !ya);
    if (!ya) p.classList.add('grande');
    sucio.vista = true;
  });
  // vistas y edición
  $('segVistas').addEventListener('click', e => {
    const b = e.target.closest('button');
    if (!b || !modo) return;
    vistaActiva[modo] = Number(b.dataset.vista);
    construirVista();
  });
  $('bEditar').onclick = () => { document.body.classList.toggle('editando'); sucio.html = sucio.vista = true; };
  $('selAnadir').onchange = e => { const id = e.target.value; if (id) editarVista(l => l.push(id)); };
  $('bRestablecer').onclick = () => {
    if (!modo) return;
    vistas[modo] = JSON.parse(JSON.stringify(VISTAS_SERIE[modo]));
    vistaActiva[modo] = 0;
    guardarVistas();
    construirVista();
  };
  // menú de la fuente
  const menu = $('menuFuente');
  $('bFuente').onclick = e => { e.stopPropagation(); menu.hidden = !menu.hidden; };
  document.addEventListener('click', () => { menu.hidden = true; });
  for (const b of menu.querySelectorAll('button')) {
    b.addEventListener('click', () => {
      const a = b.dataset.accion;
      if (a === 'grabaciones') pedirGrabaciones();
      else enviar({ c: a });
    });
  }
  $('bReintentar').onclick = () => enviar({ c: 'hackrf' });
  $('bAbrir').onclick = pedirGrabaciones;
  $('bCerrarDlg').onclick = () => { $('dlgGrabaciones').hidden = true; };
  // teclado: ← → un paso
  document.addEventListener('keydown', e => {
    if (e.target.closest && e.target.closest('input, select, textarea')) return;
    if (e.metaKey || e.ctrlKey) return;
    // en el barrido: ← → desplazan medio rango, + y − acercan y alejan
    if (estado && estado.modo === 'barrido') {
      const accion = { ArrowLeft: () => moverBarrido(-0.5), ArrowRight: () => moverBarrido(0.5), '+': () => zoomBarrido(0.5),
        '=': () => zoomBarrido(0.5), '-': () => zoomBarrido(2) }[e.key];
      if (accion) { accion(); e.preventDefault(); }
      return;
    }
    if (e.key === 'ArrowLeft') { enviar({ c: 'paso', v: -1 }); e.preventDefault(); }
    else if (e.key === 'ArrowRight') { enviar({ c: 'paso', v: 1 }); e.preventDefault(); }
    else if (e.key === '+' || e.key === '=') { zoomRF(0.5); e.preventDefault(); }
    else if (e.key === '-') { zoomRF(2); e.preventDefault(); }
  });
  // audio
  $('bAudio').onclick = () => audio.alternar();
  const vol = $('volumen');
  try { const v = localStorage.getItem('sintonia.volumen'); if (v !== null) vol.value = v; } catch (_) {}
  vol.oninput = () => {
    audio.volumen(Number(vol.value));
    try { localStorage.setItem('sintonia.volumen', vol.value); } catch (_) {}
  };
}

function pedirGrabaciones() {
  $('listaGrabaciones').innerHTML = '<div class="vacio">Buscando…</div>';
  $('dlgGrabaciones').hidden = false;
  enviar({ c: 'grabaciones' });
}

function mostrarGrabaciones(lista) {
  const caja = $('listaGrabaciones');
  if (!lista.length) {
    caja.innerHTML = '<div class="vacio">No hay grabaciones. Se hacen con «Grabar IQ» y se guardan en el servidor.</div>';
    return;
  }
  caja.innerHTML = lista.map(g =>
    `<button data-nombre="${esc(g.nombre)}"><span class="num">${esc(g.nombre)}</span><span class="num">${Fmt.mhz(g.fc, 1)} MHz</span>` +
    `<span class="num">${Fmt.n(g.fs / 1e6, 1)} Msps</span><span class="num">${Fmt.n(g.segundos, 0)} s</span>` +
    `<span class="num">${Fmt.n(g.mb, 0)} MB</span></button>`).join('');
  for (const b of caja.querySelectorAll('button')) {
    b.addEventListener('click', () => { enviar({ c: 'abrir', nombre: b.dataset.nombre }); $('dlgGrabaciones').hidden = true; });
  }
}

// ---------------------------------------------------------------------------------------------- audio
// El servidor manda bloques de PCM estéreo a la tasa del canal de audio (fs₂/5, ~48 kHz con el reloj del HackRF).
// Se guardan en un anillo y un ScriptProcessorNode los saca remuestreando (Lagrange cúbico) a la tasa de la tarjeta,
// con una corrección de ±500 ppm como mucho que mantiene el anillo cerca de su nivel objetivo: absorbe la deriva
// entre los dos relojes sin saltos. (AudioWorklet exigiría HTTPS; en la red de casa la página va por HTTP.)
const audio = {
  activo: false, ctx: null, nodo: null, gan: null,
  cap: 1 << 17, L: new Float32Array(1 << 17), R: new Float32Array(1 << 17),
  escritos: 0, pos: 0, fsIn: 48000, cebando: true, vacios: 0, objetivo: 0.25,

  alternar() { this.activo ? this.parar() : this.arrancar(); },
  arrancar() {
    try {
      this.ctx = new AudioContext();
      this.nodo = this.ctx.createScriptProcessor(4096, 0, 2);
      this.nodo.onaudioprocess = e => this.procesar(e);
      this.gan = this.ctx.createGain();
      this.gan.gain.value = Number($('volumen').value);
      this.nodo.connect(this.gan).connect(this.ctx.destination);
      this.ctx.resume();
    } catch (err) {
      console.error(err);
      return;
    }
    this.escritos = 0; this.pos = 0; this.cebando = true;
    this.activo = true;
    enviar({ c: 'audio', v: true });
    $('bAudio').textContent = '■ Silenciar';
    $('bAudio').classList.add('activo');
  },
  parar() {
    enviar({ c: 'audio', v: false });
    this.activo = false;
    if (this.ctx) this.ctx.close();
    this.ctx = this.nodo = this.gan = null;
    $('bAudio').textContent = '▶ Escuchar';
    $('bAudio').classList.remove('activo');
  },
  volumen(v) { if (this.gan) this.gan.gain.value = v; },
  relleno() { return this.escritos - this.pos; },
  latencia() { return this.ctx ? this.relleno() / this.fsIn + 2 * 4096 / this.ctx.sampleRate : 0; },
  meter(buf) {
    if (!this.activo) return;
    this.fsIn = new DataView(buf).getFloat32(4, true);
    const s = new Int16Array(buf, 8);
    const n = s.length >> 1, m = this.cap - 1;
    for (let k = 0; k < n; k++) {
      const i = (this.escritos + k) & m;
      this.L[i] = s[2 * k] / 32767;
      this.R[i] = s[2 * k + 1] / 32767;
    }
    this.escritos += n;
    // si se acumula demasiado (la pestaña estuvo parada), se salta al nivel objetivo
    if (this.relleno() > 1.0 * this.fsIn) this.pos = this.escritos - this.objetivo * this.fsIn;
  },
  procesar(e) {
    const oL = e.outputBuffer.getChannelData(0), oR = e.outputBuffer.getChannelData(1);
    const n = oL.length;
    if (this.cebando) {
      if (this.relleno() >= this.objetivo * this.fsIn) this.cebando = false;
      else { oL.fill(0); oR.fill(0); return; }
    }
    const errorRel = (this.relleno() / this.fsIn - this.objetivo) / this.objetivo;
    const correccion = clamp(1e-3 * errorRel, -5e-4, 5e-4);
    const paso = this.fsIn / this.ctx.sampleRate * (1 + correccion);
    const m = this.cap - 1, L = this.L, R = this.R;
    let pos = this.pos;
    for (let k = 0; k < n; k++) {
      const i = Math.floor(pos);
      if (i + 2 >= this.escritos) {
        for (let j = k; j < n; j++) { oL[j] = 0; oR[j] = 0; }
        this.vacios++;
        this.cebando = true;
        break;
      }
      const mu = pos - i;
      const a = (i - 1) & m, b = i & m, c = (i + 1) & m, d = (i + 2) & m;
      oL[k] = lagrange(L[a], L[b], L[c], L[d], mu);
      oR[k] = lagrange(R[a], R[b], R[c], R[d], mu);
      pos += paso;
    }
    this.pos = pos;
  },
};
function lagrange(am, a0, a1, a2, mu) {
  const c3 = -am / 6 + a0 / 2 - a1 / 2 + a2 / 6, c2 = am / 2 - a0 + a1 / 2, c1 = -am / 3 - a0 / 2 + a1 - a2 / 6;
  return ((c3 * mu + c2) * mu + c1) * mu + a0;
}

// ---------------------------------------------------------------------------------------------- bucle de dibujo
let ultimoHTML = 0;
function cuadro(t) {
  if (sucio.rf) { sucio.rf = false; dibujarRF(); }
  if (sucio.vista) { sucio.vista = false; dibujarVista(); }
  if (sucio.html && t - ultimoHTML > 200) { sucio.html = false; ultimoHTML = t; pintarHTML(); }
  requestAnimationFrame(cuadro);
}

window.addEventListener('resize', () => { sucio.rf = sucio.vista = sucio.html = true; });
preparaControles();
preparaRF();
prepararMandosBarrido();
preparaAyudas();
pintarEstado();
conectar();
requestAnimationFrame(cuadro);
