'use strict';
// Sintonía: los módulos del modo ADS-B (mapa, lista, ficha del avión, CPR, pulsos, mensajes y tráfico). Usa las
// primitivas y el estado de app.js, que se carga después: aquí sólo hay funciones que se llaman al dibujar.
//
// La posición del receptor la escribe cada uno en su navegador y se queda en su localStorage; se le manda al servidor
// al conectar, que la usa sólo en memoria para la CPR. Las distancias y los rumbos desde el receptor se calculan aquí.

let adsbRes = null;   // escalares del ADS-B (módulo adsb.resumen)
const adsb = {
  aviones: [],        // la última lista del servidor
  t: 0,               // su tiempo de señal
  trazas: new Map(),  // icao → [[lat, lon], …] (las guarda este navegador mientras está abierto)
  mensajes: [],       // los últimos 300, el más nuevo al final
  ultimoN: 0,
  pulsos: null,       // JSON de la última captura
  seleccion: null,    // icao elegido en este navegador
  pausa: false, filtro: 'todos', congelar: false,
  orden: { campo: 'nivel', asc: false },
};

// ---------------------------------------------------------------------------------------------- receptor y mapa
const leerLS = (k, d) => { try { const v = JSON.parse(localStorage.getItem(k) || 'null'); return v ?? d; } catch (_) { return d; } };
const guardarLS = (k, v) => { try { localStorage.setItem(k, JSON.stringify(v)); } catch (_) {} };
let receptor = leerLS('sintonia.receptor', null);   // {lat, lon} o null
const mapa = Object.assign({ lat: 40.2, lon: -3.7, z: 6.3, fondo: 'dibujado', trazas: true }, leerLS('sintonia.mapa', {}));
const guardarMapa = () => guardarLS('sintonia.mapa', { lat: mapa.lat, lon: mapa.lon, z: mapa.z, fondo: mapa.fondo, trazas: mapa.trazas });

function mandarReceptor() {
  if (receptor && Number.isFinite(receptor.lat) && Number.isFinite(receptor.lon)) enviar({ c: 'adsbReceptor', lat: receptor.lat, lon: receptor.lon });
  else enviar({ c: 'adsbReceptor' });
}

function distanciaKm(la1, lo1, la2, lo2) {
  const r = Math.PI / 180, a = Math.sin((la2 - la1) * r / 2), b = Math.sin((lo2 - lo1) * r / 2);
  return 2 * 6371 * Math.asin(Math.min(1, Math.sqrt(a * a + Math.cos(la1 * r) * Math.cos(la2 * r) * b * b)));
}
function rumboDesde(la1, lo1, la2, lo2) {
  const r = Math.PI / 180, y = Math.sin((lo2 - lo1) * r) * Math.cos(la2 * r);
  const x = Math.cos(la1 * r) * Math.sin(la2 * r) - Math.sin(la1 * r) * Math.cos(la2 * r) * Math.cos((lo2 - lo1) * r);
  return (Math.atan2(y, x) / r + 360) % 360;
}

// Proyección de Mercator (la de las teselas): x e y en [0, 1) del mundo entero; a zoom z, el mundo mide 256·2^z px.
const mX = lon => (lon + 180) / 360;
const mY = lat => { const f = lat * Math.PI / 180; return (1 - Math.log(Math.tan(f) + 1 / Math.cos(f)) / Math.PI) / 2; };
const iX = x => x * 360 - 180;
const iY = y => Math.atan(Math.sinh(Math.PI * (1 - 2 * y))) * 180 / Math.PI;

// Teselas de OpenStreetMap (sólo las que se ven; las últimas 400, en memoria del navegador)
const teselas = new Map();
function tesela(z, x, y) {
  const k = `${z}/${x}/${y}`;
  let t = teselas.get(k);
  if (!t) {
    const img = new Image();
    t = { img, ok: false };
    img.onload = () => { t.ok = true; sucio.vista = true; };
    img.src = `https://tile.openstreetmap.org/${k}.png`;
    teselas.set(k, t);
    if (teselas.size > 400) teselas.delete(teselas.keys().next().value);
  }
  return t;
}

/// Color por altitud: naranja abajo, verde, azul y magenta arriba (40 000 ft); gris en tierra.
function colorAltitud(a) {
  if (a.tierra) return [148, 161, 179];
  const ft = a.alt ?? a.altGNSS;
  if (ft === undefined) return [219, 227, 237];
  const p = [C.piloto, C.diferencia, C.suma, C.rds], x = clamp(ft / 40000, 0, 1) * 3;
  const i = Math.min(2, Math.floor(x)), f = x - i, c0 = p[i], c1 = p[i + 1];
  return [0, 1, 2].map(k => Math.round(c0[k] + f * (c1[k] - c0[k])));
}
const AVION = [[0, -7], [1.2, -2], [6.5, 1.2], [6.5, 2.4], [1.2, 1], [0.9, 4.6], [2.7, 6], [2.7, 6.9], [0, 6.2],
  [-2.7, 6.9], [-2.7, 6], [-0.9, 4.6], [-1.2, 1], [-6.5, 2.4], [-6.5, 1.2], [-1.2, -2]];
const nombreAvion = a => a.vuelo || a.icao;
const fl = ft => ft === undefined ? '' : (ft >= 6000 ? 'FL' + String(Math.round(ft / 100)).padStart(3, '0') : ft + ' ft');

function lineaMapa(g, puntos, P, color, grosor) {
  g.strokeStyle = col(color); g.lineWidth = grosor; g.setLineDash([]);
  for (const l of puntos) {
    g.beginPath();
    for (let k = 0; k < l.length; k += 2) {
      const [x, y] = P(l[k + 1] / 1000, l[k] / 1000);
      if (k === 0) g.moveTo(x, y); else g.lineTo(x, y);
    }
    g.stroke();
  }
}

function panelADSBMapa(g, w, h) {
  const lienzo = g.canvas;
  const esc = 256 * 2 ** mapa.z, cx = mX(mapa.lon) * esc, cy = mY(mapa.lat) * esc;
  const P = (lat, lon) => [w / 2 + mX(lon) * esc - cx, h / 2 + mY(lat) * esc - cy];
  g.save();
  g.beginPath(); g.rect(0, 0, w, h); g.clip();
  g.fillStyle = C.fondo; g.fillRect(0, 0, w, h);
  if (mapa.fondo === 'osm') {
    const zt = clamp(Math.round(mapa.z), 1, 18), k = 2 ** (mapa.z - zt), lado = 256 * k, n = 2 ** zt;
    const x0 = (cx - w / 2) / lado, y0 = (cy - h / 2) / lado;
    g.imageSmoothingEnabled = true;
    for (let ty = Math.floor(y0); ty < Math.ceil(y0 + h / lado); ty++) {
      if (ty < 0 || ty >= n) continue;
      for (let tx = Math.floor(x0); tx < Math.ceil(x0 + w / lado); tx++) {
        const t = tesela(zt, ((tx % n) + n) % n, ty);
        if (t.ok) g.drawImage(t.img, (tx - x0) * lado, (ty - y0) * lado, lado + 0.5, lado + 0.5);
      }
    }
    g.fillStyle = 'rgba(11,13,16,0.45)'; g.fillRect(0, 0, w, h);
  } else if (typeof MAPA !== 'undefined') {
    if (mapa.z >= 6.5) lineaMapa(g, MAPA.provincias, P, C.reticula, 0.6);
    lineaMapa(g, MAPA.fronteras, P, C.eje, 0.9);
    lineaMapa(g, MAPA.costa, P, [148, 161, 179], 1);
    const minPob = mapa.z >= 8 ? 1e5 : mapa.z >= 7 ? 3e5 : 8e5;
    for (const [lo, la, nom, pob] of MAPA.ciudades) {
      if (pob < minPob) continue;
      const [x, y] = P(la / 1000, lo / 1000);
      if (x < -50 || x > w + 50 || y < -20 || y > h + 20) continue;
      g.fillStyle = C.eje; g.fillRect(x - 1.5, y - 1.5, 3, 3);
      texto(g, nom, x + 4, y, C.eje, `10px ${SANS}`, 'ml');
    }
    if (mapa.z >= 6.5) for (const [lo, la, cod] of MAPA.aeropuertos) {
      const [x, y] = P(la / 1000, lo / 1000);
      g.strokeStyle = col(C.texto2); g.lineWidth = 1; g.strokeRect(x - 3, y - 3, 6, 6);
      if (mapa.z >= 7.5) texto(g, cod, x + 5, y + 5, C.texto2, `9.5px ${MONO}`, 'tl');
    }
  }
  // receptor y círculos de distancia (de este navegador)
  if (receptor) {
    const [rx, ry] = P(receptor.lat, receptor.lon);
    const kmPx = esc / (40075 * Math.cos(receptor.lat * Math.PI / 180));
    for (const km of [25, 50, 100, 150, 200, 300]) {
      const r = km * kmPx;
      if (r < 25 || r > 3 * Math.max(w, h)) continue;
      g.beginPath(); g.arc(rx, ry, r, 0, 2 * Math.PI);
      g.strokeStyle = col(C.canal, 0.35); g.lineWidth = 0.8; g.setLineDash([4, 4]); g.stroke(); g.setLineDash([]);
      texto(g, km + ' km', rx + r * 0.71 + 2, ry - r * 0.71, col(C.canal, 0.7), `9.5px ${MONO}`, 'bl');
    }
    g.beginPath(); g.arc(rx, ry, 4, 0, 2 * Math.PI); g.fillStyle = col(C.canal); g.fill();
    zona(g, rx - 6, ry - 6, 12, 12, 'adsb.mapa/receptor');
  }
  // trazas
  if (mapa.trazas) for (const [icao, tr] of adsb.trazas) {
    const a = adsb.aviones.find(x => x.icao === icao);
    if (!a || tr.length < 2) continue;
    g.beginPath();
    tr.forEach(([la, lo], k) => { const [x, y] = P(la, lo); if (k === 0) g.moveTo(x, y); else g.lineTo(x, y); });
    g.strokeStyle = col(colorAltitud(a), icao === adsb.seleccion ? 0.9 : 0.45); g.lineWidth = icao === adsb.seleccion ? 1.6 : 1; g.stroke();
  }
  // aviones
  const puntos = [];
  for (const a of adsb.aviones) {
    if (a.lat === undefined || a.edadPos > 60) continue;
    const [x, y] = P(a.lat, a.lon);
    if (x < -20 || x > w + 20 || y < -20 || y > h + 20) continue;
    puntos.push({ icao: a.icao, x, y });
    const c = colorAltitud(a), sel = a.icao === adsb.seleccion, viejo = a.edadPos > 15;
    const rumbo = a.rumbo ?? a.rumboMag ?? a.derrotaB;
    g.save(); g.translate(x, y);
    if (rumbo !== undefined) {
      g.rotate(rumbo * Math.PI / 180);
      g.beginPath(); AVION.forEach(([px, py], k) => k ? g.lineTo(px * 1.3, py * 1.3) : g.moveTo(px * 1.3, py * 1.3)); g.closePath();
    } else {
      g.beginPath(); g.arc(0, 0, 4.5, 0, 2 * Math.PI);
    }
    g.fillStyle = col(c, viejo ? 0.35 : 0.95); g.fill();
    g.strokeStyle = sel ? C.texto : 'rgba(0,0,0,0.6)'; g.lineWidth = sel ? 1.5 : 0.8; g.stroke();
    g.restore();
    if (sel) { g.beginPath(); g.arc(x, y, 13, 0, 2 * Math.PI); g.strokeStyle = C.texto; g.lineWidth = 1; g.stroke(); }
    const emerg = a.emergencia || ['7500', '7600', '7700'].includes(a.squawk);
    texto(g, nombreAvion(a), x + 11, y - 9, emerg ? C.mal : (sel ? C.texto : C.texto2), `500 10px ${MONO}`, 'tl');
    const alt = a.tierra ? 'tierra' : fl(a.alt ?? a.altGNSS);
    texto(g, alt + (a.gs !== undefined ? ' · ' + Math.round(a.gs) : ''), x + 11, y + 2, col(c, 0.9), `9.5px ${MONO}`, 'tl');
  }
  lienzo._aviones = puntos;
  // escala y atribución
  const kmPx = esc / (40075 * Math.cos(mapa.lat * Math.PI / 180));
  let km = 1; for (const v of [1, 2, 5, 10, 20, 50, 100, 200, 500]) if (v * kmPx <= 120) km = v;
  linea(g, 10, h - 12, 10 + km * kmPx, h - 12, C.texto2, 1.5);
  texto(g, km + ' km', 12 + km * kmPx, h - 12, C.texto2, `9.5px ${MONO}`, 'ml');
  if (mapa.fondo === 'osm') texto(g, '© OpenStreetMap contributors', w - 4, h - 3, C.texto2, `9.5px ${SANS}`, 'br');
  else texto(g, 'Natural Earth', w - 4, h - 3, C.eje, `9.5px ${SANS}`, 'br');
  const conPos = adsb.aviones.filter(a => a.lat !== undefined).length;
  texto(g, `${adsb.aviones.length} aviones · ${conPos} con posición${receptor ? '' : ' · sin receptor'}`, 6, 4, C.texto2, F.etiqueta);
  zona(g, 0, 0, w, h, 'adsb.mapa/mapa');
  g.restore();
}

function prepararMapa(p) {
  const lienzo = p.querySelector('canvas');
  let abajo = null, movido = false;
  lienzo.addEventListener('mousedown', e => { abajo = { x: e.clientX, y: e.clientY, lat: mapa.lat, lon: mapa.lon }; movido = false; e.preventDefault(); });
  window.addEventListener('mousemove', e => {
    if (!abajo) return;
    const dx = e.clientX - abajo.x, dy = e.clientY - abajo.y;
    if (Math.abs(dx) + Math.abs(dy) > 3) movido = true;
    if (!movido) return;
    const esc = 256 * 2 ** mapa.z;
    mapa.lon = iX(mX(abajo.lon) - dx / esc);
    mapa.lat = clamp(iY(mY(abajo.lat) - dy / esc), -80, 80);
    sucio.vista = true;
  });
  window.addEventListener('mouseup', e => {
    if (!abajo) return;
    if (!movido && e.target === lienzo) {
      const r = lienzo.getBoundingClientRect(), x = e.clientX - r.left, y = e.clientY - r.top;
      let mejor = null, d = 14;
      for (const q of lienzo._aviones || []) { const dd = Math.hypot(q.x - x, q.y - y); if (dd < d) { d = dd; mejor = q.icao; } }
      elegirAvion(mejor);
    }
    if (movido) guardarMapa();
    abajo = null;
  });
  lienzo.addEventListener('wheel', e => {
    e.preventDefault();
    const r = lienzo.getBoundingClientRect(), x = e.clientX - r.left - r.width / 2, y = e.clientY - r.top - r.height / 2;
    const esc0 = 256 * 2 ** mapa.z, px = mX(mapa.lon) + x / esc0, py = mY(mapa.lat) + y / esc0;
    mapa.z = clamp(mapa.z - Math.sign(e.deltaY) * 0.25, 3, 16);
    const esc1 = 256 * 2 ** mapa.z;
    mapa.lon = iX(px - x / esc1);
    mapa.lat = clamp(iY(py - y / esc1), -80, 80);
    guardarMapa();
    sucio.vista = true;
  }, { passive: false });
  const sel = p.querySelector('[data-mapa-fondo]');
  sel.value = mapa.fondo;
  sel.onchange = () => { mapa.fondo = sel.value; guardarMapa(); sucio.vista = true; };
  const bt = p.querySelector('[data-mapa-trazas]');
  bt.classList.toggle('on', mapa.trazas);
  bt.onclick = () => { mapa.trazas = !mapa.trazas; bt.classList.toggle('on', mapa.trazas); guardarMapa(); sucio.vista = true; };
  p.querySelector('[data-mapa-centrar]').onclick = centrarMapa;
  p.querySelector('[data-mapa-receptor]').onclick = abrirReceptor;
}

/// Encuadra los aviones con posición (y el receptor).
function centrarMapa() {
  const pts = adsb.aviones.filter(a => a.lat !== undefined).map(a => [a.lat, a.lon]);
  if (receptor) pts.push([receptor.lat, receptor.lon]);
  if (!pts.length) return;
  const xs = pts.map(p => mX(p[1])), ys = pts.map(p => mY(p[0]));
  const x0 = Math.min(...xs), x1 = Math.max(...xs), y0 = Math.min(...ys), y1 = Math.max(...ys);
  const lienzo = document.querySelector('[data-mod="adsb.mapa"] canvas');
  const w = lienzo ? lienzo.clientWidth : 600, h = lienzo ? lienzo.clientHeight : 400;
  const ancho = Math.max(x1 - x0, y1 - y0, 1e-4);
  mapa.z = clamp(Math.log2(Math.min(w, h) * 0.8 / (256 * ancho)), 3, 12);
  mapa.lon = iX((x0 + x1) / 2);
  mapa.lat = iY((y0 + y1) / 2);
  guardarMapa();
  sucio.vista = true;
}

function abrirReceptor() {
  $('recLat').value = receptor ? receptor.lat : '';
  $('recLon').value = receptor ? receptor.lon : '';
  $('tRecError').textContent = '';
  $('dlgReceptor').hidden = false;
}
function prepararReceptor() {
  $('bCerrarRec').onclick = () => { $('dlgReceptor').hidden = true; };
  $('bGuardarRec').onclick = () => {
    const lat = Number(String($('recLat').value).replace(',', '.')), lon = Number(String($('recLon').value).replace(',', '.'));
    if (!Number.isFinite(lat) || !Number.isFinite(lon) || Math.abs(lat) > 90 || Math.abs(lon) > 180 || $('recLat').value === '') {
      $('tRecError').textContent = 'Latitud y longitud en grados con decimales (el oeste, negativa)';
      return;
    }
    receptor = { lat, lon };
    guardarLS('sintonia.receptor', receptor);
    mandarReceptor();
    $('dlgReceptor').hidden = true;
    sucio.vista = sucio.html = true;
  };
  $('bBorrarRec').onclick = () => {
    receptor = null;
    try { localStorage.removeItem('sintonia.receptor'); } catch (_) {}
    mandarReceptor();
    $('dlgReceptor').hidden = true;
    sucio.vista = sucio.html = true;
  };
}

function elegirAvion(icao) {
  adsb.seleccion = icao;
  sucio.vista = sucio.html = true;
}

// ---------------------------------------------------------------------------------------------- datos del servidor
function alModuloADSB(id, j) {
  if (id === 'adsb.resumen') { adsbRes = j; pintarCabecerasADSB(); }
  else if (id === 'adsb.aviones') {
    adsb.aviones = j.aviones;
    adsb.t = j.t;
    const vivos = new Set();
    for (const a of j.aviones) {
      vivos.add(a.icao);
      if (a.lat === undefined || a.edadPos > 5) continue;
      let tr = adsb.trazas.get(a.icao);
      if (!tr) adsb.trazas.set(a.icao, tr = []);
      const u = tr[tr.length - 1];
      if (!u || u[0] !== a.lat || u[1] !== a.lon) { tr.push([a.lat, a.lon]); if (tr.length > 600) tr.shift(); }
    }
    for (const k of adsb.trazas.keys()) if (!vivos.has(k)) adsb.trazas.delete(k);
    sucio.html = true;
  } else if (id === 'adsb.mensajes') {
    if (!adsb.pausa) {
      for (const m of j.lista) if (m.n > adsb.ultimoN) adsb.mensajes.push(m);
      if (j.lista.length) adsb.ultimoN = Math.max(adsb.ultimoN, j.lista[j.lista.length - 1].n);
      if (adsb.mensajes.length > 300) adsb.mensajes.splice(0, adsb.mensajes.length - 300);
      sucio.html = true;
    }
  } else if (id === 'adsb.pulsos') {
    if (!adsb.congelar) adsb.pulsos = { j, mag: bloques[60] ? bloques[60].v.slice() : null, conf: bloques[61] ? bloques[61].v.slice() : null };
  }
}
function olvidarADSB() {
  adsbRes = null;
  adsb.aviones = []; adsb.trazas.clear(); adsb.mensajes = []; adsb.ultimoN = 0; adsb.pulsos = null;
}

/// Lo del ADS-B que va en la barra.
function pintarCabecerasADSB() {
  const a = adsbRes;
  $('tAviones').textContent = a ? `${a.aviones} aviones · ${a.conPosicion} con posición` : '—';
  const s = a ? a.df17S + a.df11S + a.vigilanciaS + a.commBS : null;
  $('tMsgs').textContent = a ? `${s} mensajes/s` : '—';
  if (modo === 'adsb') $('tNivel').textContent = a ? 'ruido ' + Fmt.n(a.suelo, 0) + ' dBFS' : '— dBFS';
}

// ---------------------------------------------------------------------------------------------- lista y ficha
const COLUMNAS = [
  ['icao', 'ICAO'], ['vuelo', 'vuelo'], ['squawk', 'squawk'], ['alt', 'altitud'], ['gs', 'GS'], ['rumbo', 'derrota'],
  ['vr', 'VR'], ['dist', 'km'], ['nivel', 'dBFS'], ['msgs', 'msgs'], ['edad', 'visto'], ['fuente', 'fuente'],
];
function pintarListaADSB(el) {
  const tabla = el.querySelector('table');
  const filas = adsb.aviones.map(a => Object.assign({}, a, {
    dist: receptor && a.lat !== undefined ? distanciaKm(receptor.lat, receptor.lon, a.lat, a.lon) : undefined,
    fuente: (a.adsb ? 'ADS-B' : 'Mode S') + (a.bds ? ' · ' + a.bds : ''),
  }));
  const { campo, asc } = adsb.orden;
  filas.sort((x, y) => {
    const a = x[campo], b = y[campo];
    const r = typeof a === 'string' || typeof b === 'string' ? String(a ?? '').localeCompare(String(b ?? '')) : (a ?? -Infinity) - (b ?? -Infinity);
    return asc ? r : -r;
  });
  tabla.tBodies[0].innerHTML = filas.map(a => {
    const emerg = a.emergencia || ['7500', '7600', '7700'].includes(a.squawk);
    const clase = [a.icao === adsb.seleccion ? 'sintonizada' : '', emerg ? 'emergencia' : ''].join(' ').trim();
    const c = col(colorAltitud(a));
    return `<tr data-icao="${a.icao}"${clase ? ` class="${clase}"` : ''}><td class="n">${a.icao}</td><td class="ps">${esc(a.vuelo || '')}</td>` +
      `<td class="n">${a.squawk || ''}</td><td class="n" style="color:${c}">${a.tierra ? 'tierra' : (a.alt ?? a.altGNSS ?? '')}</td>` +
      `<td class="n">${a.gs !== undefined ? Math.round(a.gs) : ''}</td><td class="n">${a.rumbo !== undefined ? Math.round(a.rumbo) + '°' : ''}</td>` +
      `<td class="n">${a.vr !== undefined ? Math.round(a.vr) : ''}</td><td class="n">${a.dist !== undefined ? Fmt.n(a.dist, 0) : ''}</td>` +
      `<td class="n">${Fmt.n(a.nivel, 0)}</td><td class="n">${a.msgs}</td><td class="n">${Fmt.n(a.edad, 0)} s</td>` +
      `<td class="rt">${esc(a.fuente)}</td></tr>`;
  }).join('');
  for (const th of tabla.tHead.rows[0].cells) th.classList.toggle('activo', th.dataset.campo === campo);
}
function prepararListaADSB(el) {
  const tabla = el.querySelector('table');
  tabla.tHead.rows[0].innerHTML = COLUMNAS.map(([c, t]) => `<th data-campo="${c}" data-ayuda="adsb.lista.${c}">${t}</th>`).join('');
  for (const th of tabla.tHead.rows[0].cells) th.addEventListener('click', () => {
    if (adsb.orden.campo === th.dataset.campo) adsb.orden.asc = !adsb.orden.asc;
    else { adsb.orden.campo = th.dataset.campo; adsb.orden.asc = th.dataset.campo === 'icao' || th.dataset.campo === 'vuelo'; }
    pintarListaADSB(el);
  });
  tabla.tBodies[0].addEventListener('click', e => {
    const tr = e.target.closest('tr');
    if (tr) elegirAvion(tr.dataset.icao === adsb.seleccion ? null : tr.dataset.icao);
  });
}

function pintarDetalleADSB(el) {
  const a = adsb.aviones.find(x => x.icao === adsb.seleccion);
  const caja = el.querySelector('.ficha');
  if (!a) { caja.innerHTML = '<span class="vacio">Elige un avión en el mapa o en la lista.</span>'; return; }
  const v = (x, d, ud = '') => x === undefined ? '—' : Fmt.n(x, d) + ud;
  const grupo = (titulo, filas) => `<div class="grupo"><div class="gtit">${titulo}</div>` +
    filas.map(([e, x, clave]) => medidaHTML(e, x, null, clave || 'adsb.ficha.' + e)).join('') + '</div>';
  let desde = '—';
  if (receptor && a.lat !== undefined)
    desde = `${Fmt.n(distanciaKm(receptor.lat, receptor.lon, a.lat, a.lon), 1)} km a ${Fmt.n(rumboDesde(receptor.lat, receptor.lon, a.lat, a.lon), 0)}°`;
  caja.innerHTML =
    grupo('Identidad', [['ICAO', a.icao], ['vuelo', esc(a.vuelo || '—')], ['categoría', a.cat || '—'], ['squawk', a.squawk || '—'],
      ['emergencia', a.emergencia ? ['', 'general', 'médica', 'combustible', 'comunicaciones', 'interferencia ilícita', 'degradado', 'reservado'][a.emergencia] : 'no'],
      ['versión ADS-B', a.version ?? '—']]) +
    grupo('Posición', [['lat, lon', a.lat !== undefined ? `${Fmt.n(a.lat, 4)}, ${Fmt.n(a.lon, 4)}` : '—'], ['resuelta', a.tipoPos || '—'],
      ['hace', v(a.edadPos, 0, ' s')], ['desde el receptor', desde], ['en tierra', a.tierra ? 'sí' : 'no']]) +
    grupo('Altitud', [['barométrica', v(a.alt, 0, ' ft')], ['GNSS', v(a.altGNSS, 0, ' ft')], ['seleccionada', v(a.altSel, 0, ' ft')],
      ['QNH', v(a.qnh, 1, ' hPa')], ['VR', v(a.vr, 0, ' ft/min')], ['VR baro · inercial', `${v(a.vrBaro, 0)} · ${v(a.vrIns, 0)}`]]) +
    grupo('Velocidad', [['GS · derrota', `${v(a.gs, 0, ' kt')} · ${v(a.rumbo, 1, '°')}`], ['IAS', v(a.ias, 0, ' kt')], ['TAS', v(a.tas, 0, ' kt')],
      ['Mach', v(a.mach, 3)], ['rumbo magnético', v(a.rumboMag, 1, '°')], ['rumbo seleccionado', v(a.rumboSel, 1, '°')],
      ['alabeo · giro', `${v(a.alabeo, 1, '°')} · ${v(a.tasaGiro, 2, '°/s')}`]]) +
    grupo('Recepción', [['mensajes', a.msgs], ['nivel', v(a.nivel, 1, ' dBFS')], ['último hace', v(a.edad, 1, ' s')],
      ['Comm-B', a.bds || '—'], ['fuente', a.adsb ? 'ADS-B y Mode S' : 'sólo Mode S']]);
}

// ---------------------------------------------------------------------------------------------- CPR
const CPR_NZ = 15;
function cprNL(lat) {
  lat = Math.abs(lat);
  if (lat === 0) return 59;
  if (lat === 87) return 2;
  if (lat > 87) return 1;
  const a = 1 - Math.cos(Math.PI / (2 * CPR_NZ)), c = Math.cos(Math.PI / 180 * lat);
  return Math.floor(2 * Math.PI / Math.acos(1 - a / (c * c)));
}
const modE = (a, b) => ((a % b) + b) % b;

function panelADSBCPR(g, w, h) {
  const a = adsb.aviones.find(x => x.icao === adsb.seleccion);
  if (!a) { texto(g, 'Elige un avión con ADS-B en el mapa o en la lista.', 4, 4, C.texto2, F.etiqueta); return; }
  const P = a.cprPar, I = a.cprImpar;
  let y = 0;
  texto(g, `${nombreAvion(a)} · ${a.tipoPos ? 'posición ' + a.tipoPos : 'sin posición'}`, 0, y, C.texto, `600 11.5px ${SANS}`); y += 18;
  if (!P && !I) { texto(g, 'No ha mandado ningún mensaje de posición.', 0, y, C.texto2, F.etiqueta); return; }
  const tierra = (P || I)[3], ancho = tierra ? 90 : 360;
  const fila = (s, color = C.texto) => { texto(g, s, 0, y, color, F.numero); y += 14; };
  const yz = v => (v / 131072).toFixed(5);
  if (P) fila(`par    YZ ${String(P[0]).padStart(6)}  XZ ${String(P[1]).padStart(6)}  hace ${Fmt.n(P[2], 1)} s   lat/zona ${yz(P[0])}`, C.canal);
  else fila('par    —', C.texto2);
  if (I) fila(`impar  YZ ${String(I[0]).padStart(6)}  XZ ${String(I[1]).padStart(6)}  hace ${Fmt.n(I[2], 1)} s   lat/zona ${yz(I[0])}`, C.piloto);
  else fila('impar  —', C.texto2);
  zona(g, 0, 18, w, 28, 'adsb.cpr/campos');
  y += 4;
  if (!P || !I) { texto(g, 'Falta un mensaje del otro tipo para la decodificación global.', 0, y, C.texto2, F.etiqueta); return; }
  const yP = P[0] / 131072, yI = I[0] / 131072, xP = P[1] / 131072, xI = I[1] / 131072;
  const dP = ancho / 60, dI = ancho / 59;
  const j = Math.floor(59 * yP - 60 * yI + 0.5);
  let rP = dP * (modE(j, 60) + yP), rI = dI * (modE(j, 59) + yI);
  if (!tierra) { if (rP >= 270) rP -= 360; if (rI >= 270) rI -= 360; }
  const impar = I[2] < P[2];   // el más reciente
  const lat = impar ? rI : rP, nl = cprNL(lat), ni = Math.max(nl - (impar ? 1 : 0), 1);
  const m = Math.floor(xP * (nl - 1) - xI * nl + 0.5);
  let lon = (ancho / ni) * (modE(m, ni) + (impar ? xI : xP));
  if (lon >= 180) lon -= 360;
  const y0 = y;
  fila(`zonas de latitud: ${tierra ? '90' : '360'}°/60 = ${dP.toFixed(4)}° (par) y /59 = ${dI.toFixed(4)}° (impar)`, C.texto2);
  fila(`j = ⌊59·${yP.toFixed(4)} − 60·${yI.toFixed(4)} + ½⌋ = ${j}`);
  fila(`lat par   = ${dP.toFixed(3)}·(${modE(j, 60)} + ${yP.toFixed(4)}) = ${rP.toFixed(4)}°`, C.canal);
  fila(`lat impar = ${dI.toFixed(3)}·(${modE(j, 59)} + ${yI.toFixed(4)}) = ${rI.toFixed(4)}°`, C.piloto);
  const nlP = cprNL(rP), nlI = cprNL(rI);
  fila(`NL(par) = ${nlP}, NL(impar) = ${nlI}${nlP === nlI ? '' : '  → distintas: esperar a otro par'}`, nlP === nlI ? C.texto : C.aviso);
  fila(`m = ⌊${xP.toFixed(4)}·(${nl}−1) − ${xI.toFixed(4)}·${nl} + ½⌋ = ${m};  n = ${ni} zonas de ${(ancho / ni).toFixed(3)}°`);
  fila(`lon = ${(ancho / ni).toFixed(3)}·(${modE(m, ni)} + ${(impar ? xI : xP).toFixed(4)}) = ${lon.toFixed(4)}°  (del ${impar ? 'impar' : 'par'}, el más reciente)`);
  if (tierra) fila('en tierra: la latitud y la longitud salen módulo 90°; el cuadrante lo da la referencia', C.aviso);
  else fila(`global: ${lat.toFixed(4)}, ${lon.toFixed(4)}   servidor: ${a.lat !== undefined ? a.lat.toFixed(4) + ', ' + a.lon.toFixed(4) : '—'}`, C.diferencia);
  zona(g, 0, y0, w, y - y0, 'adsb.cpr/calculo');
  // el nonio: las latitudes posibles de cada mensaje (una por zona); sólo coinciden en la buena
  const r = { x: 0, y: y + 8, w, h: h - y - 8 };
  if (r.h < 40 || tierra) return;
  const c0 = lat - 30, c1 = lat + 30, X = v => r.x + (v - c0) / (c1 - c0) * r.w;
  const ym = r.y + r.h / 2;
  linea(g, r.x, ym, r.x + r.w, ym, C.reticula, 0.8);
  for (let k = Math.floor(c0 / 10) * 10; k <= c1; k += 10) { linea(g, X(k), ym - 3, X(k), ym + 3, C.eje, 0.8); texto(g, k + '°', X(k), ym + 5, C.eje, F.eje10, 'tc'); }
  for (let z = -20; z < 80; z++) {
    const lp = dP * (z + yP), li = dI * (z + yI);
    if (lp >= c0 && lp <= c1) linea(g, X(lp), ym - 22, X(lp), ym - 6, col(C.canal, 0.8), 1.5);
    if (li >= c0 && li <= c1) linea(g, X(li), ym - 38, X(li), ym - 24, col(C.piloto, 0.8), 1.5);
  }
  g.beginPath(); g.arc(X(lat), ym - 22, 9, 0, 2 * Math.PI); g.strokeStyle = col(C.diferencia); g.lineWidth = 1.2; g.stroke();
  texto(g, 'latitudes posibles: impar (arriba) y par; sólo coinciden en una', r.x + r.w, ym - 40, C.texto2, F.eje10, 'br');
  zonaR(g, { x: r.x, y: ym - 45, w: r.w, h: 60 }, 'adsb.cpr/nonio');
}

// ---------------------------------------------------------------------------------------------- pulsos y CRC
const CAMPOS = {
  17: [['DF', 5], ['CA', 3], ['AA (ICAO)', 24], ['ME', 56], ['PI', 24]],
  18: [['DF', 5], ['CF', 3], ['AA', 24], ['ME', 56], ['PI', 24]],
  11: [['DF', 5], ['CA', 3], ['AA (ICAO)', 24], ['PI', 24]],
  4: [['DF', 5], ['FS', 3], ['DR', 5], ['UM', 6], ['AC', 13], ['AP', 24]],
  5: [['DF', 5], ['FS', 3], ['DR', 5], ['UM', 6], ['ID', 13], ['AP', 24]],
  20: [['DF', 5], ['FS', 3], ['DR', 5], ['UM', 6], ['AC', 13], ['MB', 56], ['AP', 24]],
  21: [['DF', 5], ['FS', 3], ['DR', 5], ['UM', 6], ['ID', 13], ['MB', 56], ['AP', 24]],
  0: [['DF', 5], ['VS', 1], ['CC', 1], ['', 1], ['SL', 3], ['', 2], ['RI', 4], ['', 2], ['AC', 13], ['AP', 24]],
  16: [['DF', 5], ['VS', 1], ['', 2], ['SL', 3], ['', 2], ['RI', 4], ['', 2], ['AC', 13], ['MV', 56], ['AP', 24]],
};
// la paleta C es de app.js, que se carga después: los colores se toman al dibujar
const coloresCampo = () => [[148, 161, 179], [115, 128, 145], C.canal, C.suma, C.rds, C.piloto, C.diferencia];

function panelADSBPulsos(g, w, h) {
  const c = adsb.pulsos;
  if (!c || !c.mag) { texto(g, 'Esperando un mensaje…', 4, 4, C.texto2, F.etiqueta); return; }
  const j = c.j, mag = c.mag, spc = j.spc, t0 = j.inicio;
  let max = 0; for (const v of mag) if (v > max) max = v;
  const campos = CAMPOS[j.df] || [['DF', 5], ['', j.largo - 29], ['paridad', 24]];
  const COLORES_CAMPO = coloresCampo();
  const colorBit = new Array(j.largo);
  { let k = 0; campos.forEach(([, n], i) => { for (let q = 0; q < n; q++) colorBit[k++] = COLORES_CAMPO[i % COLORES_CAMPO.length]; }); }
  // 1) preámbulo y primeros bits, ampliados: 0–30 µs
  const r1 = { x: 0, y: 14, w, h: Math.max(40, (h - 120) * 0.62) };
  const us0 = -1, us1 = 30, Xu = us => r1.x + (us - us0) / (us1 - us0) * r1.w;
  const muestraEn = us => t0 + us * 2 * spc;   // índice en mag
  g.fillStyle = col(C.piloto, 0.12);
  for (const p of [0, 1, 3.5, 4.5]) g.fillRect(Xu(p), r1.y, Xu(p + 0.5) - Xu(p), r1.h);
  for (let us = 0; us <= us1; us += 1) linea(g, Xu(us), r1.y, Xu(us), r1.y + r1.h, us === 8 ? C.eje : C.reticula, us === 8 ? 1 : 0.5);
  texto(g, 'preámbulo (8 µs)', Xu(0), 0, C.piloto, F.eje10);
  texto(g, 'datos: 1 bit por µs, el pulso en la 1.ª mitad (1) o en la 2.ª (0)', Xu(8.2), 0, C.texto2, F.eje10);
  g.beginPath();
  const kIni = Math.max(0, Math.floor(muestraEn(us0))), kFin = Math.min(mag.length - 1, Math.ceil(muestraEn(us1)));
  for (let k = kIni; k <= kFin; k++) {
    const us = (k - t0) / (2 * spc), x = Xu(us), y = r1.y + r1.h - mag[k] / max * (r1.h - 14);
    if (k === kIni) g.moveTo(x, y); else g.lineTo(x, y);
  }
  g.strokeStyle = col(C.canal); g.lineWidth = 1; g.stroke();
  for (let i = 0; i < Math.min(j.largo, 22); i++) {
    const b = j.bits[i] === '1', conf = c.conf ? c.conf[i] : 1;
    const xa = Xu(8 + i + (b ? 0 : 0.5));
    g.fillStyle = col(colorBit[i], 0.18 + 0.3 * conf); g.fillRect(xa, r1.y + r1.h - 4, Xu(8.5) - Xu(8), 4);
    texto(g, b ? '1' : '0', Xu(8 + i + 0.5), r1.y + 1, conf < 0.3 ? C.aviso : colorBit[i], `600 10px ${MONO}`, 'tc');
  }
  zonaR(g, r1, 'adsb.pulsos/ampliado');
  // 2) el mensaje entero, comprimido
  const r2 = { x: 0, y: r1.y + r1.h + 6, w, h: 26 };
  const total = 8 + j.largo, Xt = us => r2.x + us / total * r2.w;
  g.beginPath();
  for (let k = 0; k < mag.length; k++) {
    const us = (k - t0) / (2 * spc);
    if (us < 0 || us > total) continue;
    const x = Xt(us), y = r2.y + r2.h - mag[k] / max * r2.h;
    if (k === 0) g.moveTo(x, y); else g.lineTo(x, y);
  }
  g.strokeStyle = col(C.canal, 0.8); g.lineWidth = 0.7; g.stroke();
  { let k = 0; campos.forEach(([n, l], i) => { const xa = Xt(8 + k), xb = Xt(8 + k + l); g.fillStyle = col(COLORES_CAMPO[i % COLORES_CAMPO.length], 0.15); g.fillRect(xa, r2.y, xb - xa, r2.h); if (n && xb - xa > 24) texto(g, n, (xa + xb) / 2, r2.y + 1, COLORES_CAMPO[i % COLORES_CAMPO.length], F.eje10, 'tc'); k += l; }); }
  if (j.bit >= 0) { const x = Xt(8 + j.bit + 0.5); linea(g, x, r2.y - 2, x, r2.y + r2.h + 2, C.mal, 1.5); }
  zonaR(g, r2, 'adsb.pulsos/mensaje');
  // 3) los bits por campos, el hexadecimal y el CRC
  let y = r2.y + r2.h + 8;
  let x = 0, k = 0;
  g.font = `11px ${MONO}`;
  campos.forEach(([n, l], i) => {
    const s = j.bits.slice(k, k + l);
    for (let q = 0; q < s.length; q++) {
      const pos = k + q, cw = 6.7;
      if (x + cw > w) { x = 0; y += 14; }
      const malo = pos === j.bit;
      texto(g, s[q], x, y, malo ? C.mal : (c.conf && c.conf[pos] < 0.3 ? C.aviso : COLORES_CAMPO[i % COLORES_CAMPO.length]), `11px ${MONO}`);
      x += cw;
    }
    x += 6; k += l;
  });
  zona(g, 0, r2.y + r2.h + 6, w, y - r2.y - r2.h + 8, 'adsb.pulsos/bits');
  y += 18;
  const yCRC = y;
  texto(g, `${j.hex}  ·  DF${j.df}  ·  ${j.tipo}`, 0, y, C.texto, `600 11px ${MONO}`); y += 15;
  texto(g, j.desc, 0, y, C.texto2, F.etiqueta); y += 16;
  let conclusion;
  if (j.paridad === 'limpia') conclusion = 'síndrome 0: sin errores';
  else if (j.paridad === 'corregida') conclusion = `un error en el bit ${j.bit}, corregido (en rojo)`;
  else if (j.paridad === 'dirección') conclusion = `síndrome = dirección ${j.icao}, un avión conocido`;
  else conclusion = `síndrome = interrogador ${parseInt(j.sindrome, 16)}`;
  texto(g, `resto de los datos ${j.crc} ⊕ paridad recibida ${j.recibida} = síndrome ${j.sindrome}  →  ${conclusion}`, 0, y,
    j.paridad === 'corregida' ? C.aviso : C.diferencia, `11px ${MONO}`); y += 15;
  zona(g, 0, yCRC - 1, w, y - yCRC, 'adsb.pulsos/crc');
  let xm = medida(g, 'nivel', Fmt.n(j.nivel, 1) + ' dBFS', 0, y) + 12;
  xm += medida(g, 'S/R', Fmt.n(j.snr, 1) + ' dB', xm, y) + 12;
  xm += medida(g, 'bits dudosos', String(j.dudosos), xm, y, j.dudosos ? C.aviso : C.texto) + 12;
  medida(g, 'muestras por chip', Fmt.n(spc, 2) + ` (${Fmt.n(j.fs / 1e6, 2)} Msps)`, xm, y);
}

// ---------------------------------------------------------------------------------------------- mensajes
const FILTROS = {
  todos: () => true, adsb: m => m.df === 17 || m.df === 18, radar: m => [0, 4, 5, 11, 16].includes(m.df),
  commb: m => m.df === 20 || m.df === 21, posicion: m => /posición|en tierra/.test(m.tipo),
};
function pintarMensajesADSB(el) {
  const caja = el.querySelector('.lista');
  const f = FILTROS[adsb.filtro] || FILTROS.todos;
  const vuelos = new Map(adsb.aviones.map(a => [a.icao, a.vuelo]));
  const ms = adsb.mensajes.filter(f).slice(-150).reverse();
  caja.innerHTML = ms.map(m => {
    const pc = m.paridad === 'limpia' ? C.bien : m.paridad === 'corregida' ? C.aviso : C.suma;
    return `<div class="msg${m.icao === adsb.seleccion ? ' elegido' : ''}" data-icao="${m.icao}"><span class="n">${Fmt.n(m.t, 2)}</span>` +
      `<span class="n">DF${m.df}</span><span class="n">${m.icao}</span><span class="n v">${esc(vuelos.get(m.icao) || '')}</span>` +
      `<span class="n hex">${m.hex}</span><span style="color:${pc}">${m.paridad}${m.bit >= 0 ? ' (bit ' + m.bit + ')' : ''}</span>` +
      `<span class="n">${Fmt.n(m.snr, 0)} dB</span><span class="d"><b>${esc(m.tipo)}</b> · ${esc(m.desc)}</span></div>`;
  }).join('') || '<span class="vacio">Sin mensajes todavía.</span>';
  el.querySelector('[data-adsb-pausa]').classList.toggle('on', adsb.pausa);
}
function prepararMensajesADSB(el) {
  el.querySelector('[data-adsb-filtro]').value = adsb.filtro;
  el.querySelector('[data-adsb-filtro]').onchange = e => { adsb.filtro = e.target.value; pintarMensajesADSB(el); };
  el.querySelector('[data-adsb-pausa]').onclick = () => { adsb.pausa = !adsb.pausa; pintarMensajesADSB(el); };
  el.querySelector('.lista').addEventListener('click', e => { const d = e.target.closest('.msg'); if (d) elegirAvion(d.dataset.icao); });
}

// ---------------------------------------------------------------------------------------------- tráfico
function panelADSBTrafico(g, w, h, a) {
  const lado = 170, r = { x: 0, y: 14, w: w - lado - 12, h: h - 14 - 4 };
  const series = [[63, 'DF17/18 ADS-B', C.canal], [64, 'DF11', C.diferencia], [65, 'DF0/4/5/16', C.suma], [66, 'DF20/21 Comm-B', C.rds], [67, 'malos', C.mal]];
  let max = 10;
  for (const [id] of series) { const v = serieDe(id); if (v) for (const x of v) max = Math.max(max, x); }
  max = Math.ceil(max / 10) * 10;
  reticula(g, r, 0, 60, 0, max, [[0, '−60 s'], [20, '−40 s'], [40, '−20 s']], [[max / 2, `${max / 2}/s`], [max, '']]);
  let xl = 0;
  for (const [id, n, c] of series) {
    const v = serieDe(id);
    if (v) serie(g, v, { x: r.x + r.w * (1 - v.length / 60), y: r.y, w: r.w * v.length / 60, h: r.h }, 0, max, c, 1.2);
    texto(g, n, xl, 0, c, F.eje10); g.font = F.eje10; xl += g.measureText(n).width + 12;
  }
  zonaR(g, r, 'adsb.trafico/series');
  const x = r.w + 12;
  let y = 14;
  medida(g, 'ruido', Fmt.n(a.suelo, 1) + ' dBFS', x, y); y += 15;
  medida(g, 'candidatos', a.candidatosS + '/s', x, y); y += 15;
  medida(g, 'preámbulos', a.preambulosS + '/s', x, y); y += 15;
  medida(g, 'limpios', String(a.limpios), x, y, C.bien); y += 15;
  medida(g, 'corregidos', String(a.corregidos), x, y, C.aviso); y += 15;
  medida(g, 'por dirección', String(a.porDireccion), x, y, C.suma); y += 15;
  medida(g, 'sin dueño', String(a.desconocidos), x, y); y += 15;
  medida(g, 'Comm-B dudosos', String(a.commBAmbiguos) + ' de ' + a.commB, x, y); y += 15;
  medida(g, 'posiciones', `${a.globales} glob. · ${a.locales} loc.`, x, y); y += 19;
  // histograma de niveles
  const hn = serieDe(68);
  const rh = { x, y: y + 10, w: lado, h: Math.max(20, h - y - 24) };
  if (hn && rh.h > 20) {
    let m = 1; for (const v of hn) m = Math.max(m, v);
    const an = rh.w / hn.length;
    hn.forEach((v, k) => { const hh = v / m * rh.h; g.fillStyle = col(C.canal, 0.7); g.fillRect(rh.x + k * an, rh.y + rh.h - hh, Math.max(1, an - 1), hh); });
    texto(g, 'nivel de los mensajes', rh.x, y, C.texto2, F.eje10);
    texto(g, '−60', rh.x, rh.y + rh.h + 1, C.eje, F.eje10); texto(g, '0 dBFS', rh.x + rh.w, rh.y + rh.h + 1, C.eje, F.eje10, 'tr');
    zonaR(g, rh, 'adsb.trafico/niveles');
  }
}
