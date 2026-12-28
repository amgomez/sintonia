'use strict';
// Sintonía: orientarse sin saber de radio. Un clic en una señal del espectro la
// identifica en una ficha (qué servicio es, por su banda, y lo que se mide de ella) con un botón para escucharla en su
// modo si es de otro; la pestaña «Escuchar» de cada modo trae escenas de un clic; la barra dice el largo del dipolo para
// la frecuencia sintonizada y el margen del ADC. Usa lo de app.js, que se carga después: aquí sólo hay funciones que se
// llaman al dibujar o al hacer clic (en el nivel superior no se toca nada de app.js).

const NOMBRE_MODO = { fm: 'FM', am: 'AM', nfm: 'NFM', adsb: 'ADS-B', barrido: 'Panorama' };

// ---------------------------------------------------------------------------------------------- qué hay en cada frecuencia
/// Lo que hay en una frecuencia según su banda: título, detalle y el modo de Sintonía que la escucha ('' si ninguno).
function identificar(f) {
  const M = f / 1e6, en = (a, b) => M >= a && M <= b, cerca = (x, d = 0.00625) => Math.abs(M - x) < d;
  if (en(0.531, 1.602))
    return { titulo: 'Onda media', detalle: 'Emisoras de radio en AM, en canales de 9 kHz. De noche llegan de muy lejos; con el dipolo dentro de casa no se reciben.', modo: 'am' };
  if (en(87.5, 108)) {
    const e = estado && estado.emisoras.find(x => Math.abs(x.f - f) < 100e3);
    const nombre = e && e.nombre && e.nombre.trim();
    return { titulo: 'FM comercial' + (nombre ? `: «${nombre}»` : ''), detalle: 'Emisora de radio en FM de banda ancha (±75 kHz), con estéreo y RDS.', modo: 'fm' };
  }
  if (en(108, 117.975))
    return { titulo: 'Aviación: radionavegación', detalle: 'Una baliza VOR o un localizador ILS, en AM: portadora continua con el identificativo de la estación en morse cada pocos segundos.', modo: 'am' };
  if (en(118, 137))
    return { titulo: 'Aviación: voz' + (cerca(121.5) ? ' (121,5 MHz, emergencia)' : ''), detalle: 'Torre, aproximación y pilotos, en AM, en canales de 25 u 8,33 kHz. Transmisiones cortas: para encontrarlas, el escáner.', modo: 'am' };
  if (en(137, 138))
    return { titulo: 'Satélites meteorológicos', detalle: 'Imágenes de satélites de órbita baja mientras pasan por encima, unos minutos cada vez. Piden antena exterior; Sintonía no tiene modo para ellas.', modo: '' };
  if (en(144, 146)) {
    if (cerca(144.8)) return { titulo: 'Radioaficionados 2 m: APRS', detalle: 'Paquetes de datos (AFSK a 1200 bit/s sobre FM estrecha) con posiciones y mensajes, en ráfagas cada pocos minutos.', modo: 'nfm' };
    if (en(145.6, 145.8)) return { titulo: 'Radioaficionados 2 m: repetidor', detalle: 'La salida de un repetidor, en FM estrecha: retransmite desde un monte lo que recibe 600 kHz más abajo.', modo: 'nfm' };
    return { titulo: 'Radioaficionados 2 m', detalle: 'Comunicados en FM estrecha, simplex o a través de repetidores.', modo: 'nfm' };
  }
  if (en(156, 162.025))
    return { titulo: 'Marina VHF' + (cerca(156.8) ? ', canal 16' : ''), detalle: 'Barcos y puertos, en FM estrecha; el canal 16 (156,800 MHz) es el de llamada y socorro. Lejos de la costa no suele llegar nada.', modo: 'nfm' };
  if (en(174, 240))
    return { titulo: 'Banda III (DAB)', detalle: 'Radio digital DAB, en bloques de 1,5 MHz con OFDM. Sintonía no tiene modo para ella.', modo: '' };
  if (en(380, 400))
    return { titulo: 'TETRA (emergencias)', detalle: 'La red digital de policía, bomberos y sanitarios (SIRDEE): portadoras de 25 kHz con TDMA de 4 ranuras, que se ven como rayas fijas y ráfagas. Va cifrada: se ve, no se escucha.', modo: '' };
  if (en(225, 400))
    return { titulo: 'Aviación militar UHF' + (cerca(243, 0.0125) ? ' (243 MHz, emergencia)' : ''), detalle: 'Aviones y helicópteros militares, en AM como la aviación civil pero en UHF, en canales de 25 kHz. Con la base de Armilla cerca puede oírse algo; las transmisiones son cortas.', modo: 'am' };
  if (en(400, 406))
    return { titulo: 'Radiosondas', detalle: 'Los globos meteorológicos mandan aquí temperatura, humedad y posición mientras suben. Sintonía no tiene modo para ellas.', modo: '' };
  if (en(433.05, 434.79))
    return { titulo: 'ISM 433', detalle: 'Aparatos de poca potencia sin licencia (mandos, sensores, estaciones meteorológicas caseras): ráfagas cortas de datos. Sintonía no tiene modo para ellos.', modo: '' };
  if (en(430, 440))
    return { titulo: 'Radioaficionados 70 cm', detalle: 'Repetidores y comunicados en FM estrecha (433,500 MHz es el canal de llamada).', modo: 'nfm' };
  if (en(446, 446.2)) {
    const canal = Math.round((M - 446.00625) / 0.0125) + 1;
    return { titulo: `PMR446, canal ${clamp(canal, 1, 16)}`, detalle: 'Walkies sin licencia, en FM estrecha y a menudo con subtono: sólo hay algo si alguien cerca los usa.', modo: 'nfm' };
  }
  if (en(470, 694)) {
    const canal = Math.floor((M - 470) / 8) + 21;
    return { titulo: `TDT, canal ${canal}`, detalle: 'Un múltiplex de televisión digital: 8 MHz de OFDM (DVB-T, 8k), que se ve como una meseta plana. Sintonía aún no tiene modo para la TDT.', modo: '' };
  }
  if (en(703, 733)) return { titulo: 'LTE y 5G 700, subida', detalle: 'De los teléfonos a la antena: <b>la de tu propio móvil</b>. Haz una llamada o descarga algo junto al dipolo y aparecen ráfagas fuertes, que van y vienen con el tráfico. Su bajada está en 758–788 MHz: la subida va 55 MHz por debajo (dúplex por división en frecuencia). Sintonía no tiene modo para ella.', modo: '' };
  if (en(758, 788)) return { titulo: 'LTE y 5G 700, bajada', detalle: 'La banda que dejó libre la TDT en 2020: de las antenas de telefonía a los teléfonos, en 4G y 5G (OFDM). Sintonía aún no tiene modo para LTE.', modo: '' };
  if (en(791, 821)) return { titulo: 'LTE 800, bajada', detalle: 'De una antena de telefonía móvil a los teléfonos, en 4G (OFDM). Sintonía aún no tiene modo para LTE.', modo: '' };
  if (en(832, 862)) return { titulo: 'LTE 800, subida', detalle: 'De los teléfonos a la antena: <b>la de tu propio móvil</b>. Haz una llamada o descarga algo junto al dipolo y aparecen ráfagas fuertes, que van y vienen con el tráfico. Su bajada está en 791–821 MHz: aquí la subida va 41 MHz <i>por encima</i>, al revés que en las demás bandas (dúplex por división en frecuencia). Sintonía no tiene modo para ella.', modo: '' };
  if (en(863, 870)) return { titulo: 'ISM 868', detalle: 'Aparatos sin licencia: sensores, contadores, alarmas, LoRa. Sintonía no tiene modo para ellos.', modo: '' };
  if (en(880, 915)) return { titulo: 'GSM y LTE 900, subida', detalle: 'De los teléfonos a la antena: <b>la de tu propio móvil</b>. Haz una llamada o descarga algo junto al dipolo y aparecen ráfagas fuertes, que van y vienen con el tráfico. Su bajada está en 925–960 MHz: la subida va 45 MHz por debajo. En GSM, las ráfagas duran 577 µs, una de cada 8 ranuras (dúplex por división en frecuencia). Sintonía no tiene modo para ella.', modo: '' };
  if (en(925, 960)) return { titulo: 'GSM y LTE 900, bajada', detalle: 'De las antenas de telefonía móvil a los teléfonos: GSM en canales de 200 kHz y LTE. Sintonía no tiene modo para ellos.', modo: '' };
  if (en(1029, 1031)) return { titulo: 'Radar secundario: interrogaciones (1030 MHz)', detalle: 'La otra mitad del Mode S: el radar de tierra pregunta aquí y el transpondedor del avión contesta en 1090 MHz. Son pulsos cortos que barren con la antena del radar; desde casa puede no llegar nada.', modo: '' };
  if (en(1089, 1091)) return { titulo: 'ADS-B y Mode S', detalle: 'Las respuestas de los aviones a los radares y su ADS-B: ráfagas de pulsos de 0,5 µs.', modo: 'adsb' };
  if (en(1574.4, 1576.4)) return { titulo: 'GPS y Galileo L1', detalle: 'Los satélites de navegación emiten aquí en espectro ensanchado, unos 20 dB por debajo del ruido: en el espectro no se ve nada, y para sacarlos hace falta correlar con su código y una antena activa con vista al cielo.', modo: '' };
  if (en(1710, 1785)) return { titulo: 'LTE 1800, subida', detalle: 'De los teléfonos a la antena: <b>la de tu propio móvil</b>. Haz una llamada o descarga algo junto al dipolo y aparecen ráfagas fuertes, que van y vienen con el tráfico. Su bajada está en 1805–1880 MHz: la subida va 95 MHz por debajo (dúplex por división en frecuencia). Sintonía no tiene modo para ella.', modo: '' };
  if (en(1805, 1880)) return { titulo: 'LTE 1800, bajada', detalle: 'De las antenas de telefonía móvil a los teléfonos, en 4G. Sintonía aún no tiene modo para LTE.', modo: '' };
  if (en(1880, 1900)) return { titulo: 'DECT', detalle: 'Teléfonos inalámbricos de casa y oficina: TDMA en 10 canales de 1,728 MHz, a ráfagas de 10 ms. Sintonía no tiene modo para ellos.', modo: '' };
  if (en(1920, 1980)) return { titulo: 'UMTS y LTE 2100, subida', detalle: 'De los teléfonos a la antena: <b>la de tu propio móvil</b>. Haz una llamada o descarga algo junto al dipolo y aparecen ráfagas fuertes, que van y vienen con el tráfico. Su bajada está en 2110–2170 MHz: la subida va 190 MHz por debajo (dúplex por división en frecuencia). Sintonía no tiene modo para ella.', modo: '' };
  if (en(2110, 2170)) return { titulo: 'UMTS y LTE 2100, bajada', detalle: 'De las antenas de telefonía móvil a los teléfonos: 3G (CDMA de 5 MHz, que se va apagando) y 4G. Sintonía no tiene modo para ellos.', modo: '' };
  if (en(2400, 2483.5)) {
    const canal = Math.round((M - 2407) / 5);
    return { titulo: 'WiFi 2,4 GHz' + (canal >= 1 && canal <= 13 ? `, canal ${canal}` : '') + ' (y Bluetooth)', detalle: 'Banda ISM sin licencia: WiFi en canales de 20 MHz cada 5 MHz (sólo 1, 6 y 11 no se pisan), Bluetooth saltando entre 79 canales de 1 MHz y el microondas de la cocina. Todo va a ráfagas: se ve mejor en el máximo retenido que en la media. Sintonía no tiene modo para ellos.', modo: '' };
  }
  if (en(2620, 2690)) return { titulo: 'LTE 2600, bajada', detalle: 'De las antenas de telefonía móvil a los teléfonos, en 4G: la banda de capacidad de las ciudades, con celdas pequeñas. Sintonía aún no tiene modo para LTE.', modo: '' };
  if (en(3400, 3800)) return { titulo: '5G 3,5 GHz', detalle: 'La banda principal del 5G (n78): OFDM en bloques de hasta 100 MHz, en TDD, así que la antena y los teléfonos se turnan en la misma frecuencia. Sintonía no tiene modo para el 5G.', modo: '' };
  if (en(5150, 5350) || en(5470, 5725)) {
    const canal = Math.round((M - 5000) / 5);
    return { titulo: `WiFi 5 GHz, hacia el canal ${canal}`, detalle: 'WiFi en canales de 20, 40, 80 o 160 MHz. Entre 5350 y 5470 MHz hay un hueco, y del canal 52 en adelante el punto de acceso tiene que apartarse si detecta un radar (DFS). Va a ráfagas: mejor en el máximo retenido. Sintonía no tiene modo para el WiFi.', modo: '' };
  }
  if (en(5725, 5875)) return { titulo: 'ISM 5,8 GHz', detalle: 'Aparatos sin licencia: vídeo de drones (FPV), enlaces punto a punto y el peaje automático. Sintonía no tiene modo para ellos.', modo: '' };
  if (en(5945, 6425)) return { titulo: 'WiFi 6 GHz', detalle: 'La banda nueva del WiFi 6E y 7, en canales de hasta 320 MHz. El HackRF llega sólo hasta 6 GHz, así que se ve el principio.', modo: '' };
  return { titulo: 'Fuera de las bandas conocidas', detalle: 'No cae en ninguna de las bandas que conoce Sintonía.', modo: '' };
}

// ---------------------------------------------------------------------------------------------- lo que se mide de la señal
// Las filas crudas del waterfall, para localizar sondas históricas; la ficha mide la actividad en las últimas 100.
const historia = { n: 0, fc: 0, fs: 0, filas: [], tiempos: [] };
function guardarEspectro(n, fc, fs, crudo) {
  if (n !== historia.n || fc !== historia.fc || fs !== historia.fs) Object.assign(historia, { n, fc, fs, filas: [], tiempos: [] });
  historia.filas.push(Int16Array.from(crudo));
  historia.tiempos.push(performance.now());
  if (historia.filas.length > ALTO_CASCADA) { historia.filas.shift(); historia.tiempos.shift(); }
}

/// Cómo es la señal cerca de f en el espectro: cuánto destaca del ruido, su ancho y si es continua o va a ráfagas.
function medirSenal(f) {
  if (!rf.suave || !rf.n) return null;
  const n = rf.n, hz = rf.fs / n, k0 = Math.round((f - (rf.fc - rf.fs / 2)) / hz);
  if (k0 < 0 || k0 >= n) return null;
  const ord = Array.from(rf.suave).sort((a, b) => a - b), suelo = ord[Math.floor(n / 2)];
  // el máximo a ±25 kHz (al menos ±3 casillas) del clic
  const r = Math.max(3, Math.round(25e3 / hz));
  let kp = k0;
  for (let k = Math.max(0, k0 - r); k <= Math.min(n - 1, k0 + r); k++) if (rf.suave[k] > rf.suave[kp]) kp = k;
  const nivel = rf.suave[kp], sobre = nivel - suelo;
  if (sobre < 6) return { sobre, nada: true };
  // ancho a −10 dB del máximo (sin bajar del suelo + 3 dB)
  const corte = Math.max(nivel - 10, suelo + 3);
  let a = kp, b = kp;
  while (a > 0 && rf.suave[a - 1] > corte) a--;
  while (b < n - 1 && rf.suave[b + 1] > corte) b++;
  const ancho = (b - a + 1) * hz;
  // en cuántos de los últimos espectros estaba por encima del suelo + 6 dB
  let presente = 0, total = 0;
  for (const fila of historia.filas.slice(-100)) { total++; if (fila[kp] / 100 > suelo + 6) presente++; }
  const fraccion = total ? presente / total : 1;
  const t = historia.tiempos.slice(-100), segundos = t.length > 1 ? (t[t.length - 1] - t[0]) / 1000 : 0;
  // en el barrido el bin k está en su frecuencia; en los demás espectros, en el centro de la casilla
  const fPico = rf.fc - rf.fs / 2 + (kp + (modo === 'barrido' ? 0 : 0.5)) * hz;
  return { sobre, ancho, fraccion, fPico, segundos };
}

function textoAncho(hz) {
  return hz >= 1e6 ? Fmt.n(hz / 1e6, 1).replace('.', ',') + ' MHz' : Math.max(1, Math.round(hz / 1e3)) + ' kHz';
}

// ---------------------------------------------------------------------------------------------- la ficha
/// Clic en el espectro: en FM, AM y NFM sintoniza siempre en el modo actual y enseña la ficha.
function clicEnSenal(x, y, fClic) {
  if (!estado) return;
  // El clic es en una señal: si cerca destaca algo, cuenta su máximo y no el píxel (cada píxel son kHz)
  const med = medirSenal(fClic);
  const fSenal = med && !med.nada ? med.fPico : fClic;
  const modo = estado.modo;
  const rejilla = m => m === 'fm' ? 100e3 : m === 'am' || m === 'nfm' ? estado[m].paso : 0;
  const ajustar = (fr, m) => rejilla(m) ? Math.round(Math.round(fr / rejilla(m)) * rejilla(m)) : Math.round(fr);
  const id = identificar(ajustar(fSenal, modo));
  let fSint = null;
  if (modo !== 'adsb' && modo !== 'barrido') {
    fSint = ajustar(fSenal, modo);
    enviar({ c: 'sintonizar', f: fSint });
  }
  const fOtro = id.modo === 'adsb' ? 1090e6 : ajustar(fSenal, id.modo || modo);
  const f = fSint ?? fOtro;
  let forma;
  if (!med) forma = '';
  else if (med.nada) forma = 'Ahora no destaca nada del ruido aquí.';
  else {
    const cuando = med.fraccion > 0.9 ? 'continua' : med.fraccion < 0.05 ? 'sólo un instante' : `a ráfagas (${Math.round(100 * med.fraccion)} % del tiempo)`;
    forma = `${Fmt.n(med.sobre, 0)} dB sobre el ruido · unos ${textoAncho(med.ancho)} de ancho · ${cuando} en los últimos ${Fmt.n(med.segundos, 0)} s`;
  }
  let accion;
  if (fSint !== null && id.modo && id.modo !== modo)
    accion = `<span class="hecho">sintonizada en ${NOMBRE_MODO[modo]}</span><button data-escuchar="${id.modo}" data-f="${fOtro}">Escuchar en ${NOMBRE_MODO[id.modo]}</button>`;
  else if (fSint !== null) accion = '<span class="hecho">sintonizada</span>';
  else if (id.modo && id.modo !== modo) accion = `<button data-escuchar="${id.modo}" data-f="${fOtro}">Escuchar en ${NOMBRE_MODO[id.modo]}</button>`;
  else if (id.modo === 'adsb') accion = '';
  else accion = '<span class="secundario">Sintonía no tiene modo para esto</span>';
  // en el barrido, además, acercar el barrido a esa señal (±10 MHz)
  if (modo === 'barrido') accion += `<button data-acercar="${fSenal}">Acercar aquí</button>`;
  const ficha = $('ficha');
  ficha.innerHTML = `<div class="cab"><b>${esc(id.titulo)}</b><span class="hueco"></span><button class="plano" data-cerrar>✕</button></div>` +
    `<div class="f">${fmtF(f)}</div><p>${esc(id.detalle)}</p>` + (forma ? `<p class="forma">${forma}</p>` : '') +
    `<div class="botones">${accion}</div>`;
  ficha.hidden = false;
  const panel = $('panelRF').getBoundingClientRect(), w = ficha.offsetWidth, h = ficha.offsetHeight;
  ficha.style.left = clamp(x + 12, 4, panel.width - w - 4) + 'px';
  ficha.style.top = clamp(y + 12, 4, panel.height - h - 4) + 'px';
}

function prepararFicha() {
  const ficha = $('ficha');
  ficha.addEventListener('click', e => {
    const b = e.target.closest('button');
    if (!b) return;
    if (b.dataset.cerrar !== undefined) ficha.hidden = true;
    else if (b.dataset.acercar) {
      const f = Number(b.dataset.acercar);
      acercarBarrido(f - 10e6, f + 10e6);
      ficha.hidden = true;
    } else if (b.dataset.escuchar) {
      cambiarModoA(b.dataset.escuchar, Number(b.dataset.f));
      ficha.hidden = true;
    }
  });
  document.addEventListener('mousedown', e => { if (!ficha.hidden && !ficha.contains(e.target) && e.target.id !== 'cRF') ficha.hidden = true; });
  document.addEventListener('keydown', e => { if (e.key === 'Escape') ficha.hidden = true; });
}

/// Cambia de modo (para todos los navegadores, con el aviso de siempre) y, con f, entra sintonizado ahí.
function cambiarModoA(m, f) {
  if (!estado) return;
  if (estado.modo === m) { if (f) enviar({ c: 'sintonizar', f }); return; }
  cambio.a = m; cambio.t = Date.now();
  $('tCambiando').textContent = `Cambiando a ${NOMBRE_MODO[m]}: se para la fuente y se vuelve a arrancar…`;
  $('cambiando').hidden = false;
  enviar(f ? { c: 'modo', v: m, f } : { c: 'modo', v: m });
}

// ---------------------------------------------------------------------------------------------- escenas de un clic
function mejorEmisora() {
  const es = (estado && estado.emisoras) || [];
  if (!es.length) return null;
  return es.slice().sort((a, b) => (b.rds - a.rds) || (b.sobreSuelo - a.sobreSuelo))[0];
}
function siguienteEmisora() {
  const es = ((estado && estado.emisoras) || []).slice().sort((a, b) => a.f - b.f);
  if (!es.length) return null;
  return es.find(e => e.f > estado.frecuencia + 50e3) || es[0];
}
/// La portadora más fuerte entre 108 y 118 MHz que se vea en el espectro; si no hay ninguna clara, 113,4 MHz.
function balizaVOR() {
  if (rf.suave && rf.n) {
    const hz = rf.fs / rf.n, f0 = rf.fc - rf.fs / 2;
    const ord = Array.from(rf.suave).sort((a, b) => a - b), suelo = ord[Math.floor(rf.n / 2)];
    let mejor = -1;
    for (let k = 0; k < rf.n; k++) {
      const f = f0 + (k + 0.5) * hz;
      if (f < 108.05e6 || f > 117.95e6 || Math.abs(f - rf.fc) < 100e3) continue;
      if (mejor < 0 || rf.suave[k] > rf.suave[mejor]) mejor = k;
    }
    if (mejor >= 0 && rf.suave[mejor] - suelo > 10) return Math.round((f0 + (mejor + 0.5) * hz) / 50e3) * 50e3;
  }
  return 113.4e6;
}
const escanear = lista => { enviar({ c: 'escanerLista', nombre: lista }); enviar({ c: 'escaner', v: true }); };
const sintonizarEn = f => () => enviar({ c: 'sintonizar', f });

const ESCENAS = {
  fm: [
    { t: 'La emisora más fuerte', d: 'La que mejor llega de toda la banda, con RDS si lo tiene.', ir: () => { const e = mejorEmisora(); if (e) enviar({ c: 'sintonizar', f: Math.round(e.f / 1e5) * 1e5 }); } },
    { t: 'La siguiente emisora', d: 'Salta a la próxima emisora hacia arriba (y, al final de la banda, a la primera).', ir: () => { const e = siguienteEmisora(); if (e) enviar({ c: 'sintonizar', f: Math.round(e.f / 1e5) * 1e5 }); } },
  ],
  am: [
    { t: 'Una baliza VOR', d: 'La portadora más fuerte entre 108 y 118 MHz: emite siempre, y su identificativo en morse se oye cada pocos segundos.', ir: () => enviar({ c: 'sintonizar', f: balizaVOR() }) },
    { t: 'La torre y los pilotos', d: 'El escáner recorre la banda de voz (118–137 MHz) y se para en lo que habla.', ir: () => escanear('Aviación (AM)') },
    { t: 'Emergencia, 121,5 MHz', d: 'La frecuencia de socorro aeronáutica. Casi siempre en silencio.', ir: sintonizarEn(121.5e6) },
  ],
  nfm: [
    { t: 'APRS, 144,800 MHz', d: 'Ráfagas de datos con posiciones y mensajes, cada pocos minutos: suenan como un zumbido corto.', ir: sintonizarEn(144.8e6) },
    { t: 'Radioaficionados en 2 m', d: 'El escáner recorre la banda de 2 m y se para en lo que habla.', ir: () => escanear('Radioaficionados 2 m (FM estrecha)') },
    { t: 'Walkies PMR446', d: 'El escáner recorre los 16 canales; sólo se para si alguien cerca los usa.', ir: () => escanear('PMR446 (FM estrecha)') },
    { t: 'Marina, canal 16', d: '156,800 MHz, llamada y socorro. Lejos de la costa no suele llegar nada.', ir: sintonizarEn(156.8e6) },
  ],
};

const INTRO_ESCENAS = {
  fm: 'Las emisoras de radio: en la tabla de la derecha, todas las que se reciben ahora (doble clic para sintonizar una).',
  am: 'En AM, la aviación: las balizas de navegación emiten siempre; la voz va a ratos y se busca con el escáner.',
  nfm: 'En FM estrecha, radioaficionados, walkies y marina: casi todo va a ratos, así que el escáner es lo que más sirve.',
};

function pintarEscenas(el) {
  const caja = el.querySelector('.escenas');
  if (caja.dataset.modo === modo) return;
  caja.dataset.modo = modo;
  const lista = ESCENAS[modo] || [];
  caja.innerHTML = `<p class="nota">${INTRO_ESCENAS[modo] || ''}</p>` +
    (lista.map((x, k) => `<button data-escena="${k}"><b>${x.t}</b><span>${x.d}</span></button>`).join('') ||
      '<span class="vacio">En este modo no hay escenas.</span>');
}
function prepararEscenas(el) {
  el.querySelector('.escenas').addEventListener('click', e => {
    const b = e.target.closest('[data-escena]');
    if (b && ESCENAS[modo]) ESCENAS[modo][Number(b.dataset.escena)].ir();
  });
}

// ---------------------------------------------------------------------------------------------- barra: dipolo y ADC
/// El largo de cada brazo del dipolo para la frecuencia sintonizada: un cuarto de onda.
function textoDipolo(f) {
  if (!f) return '';
  const cm = 299792458 / (4 * f) * 100;
  if (cm > 150) return `dipolo: haría falta λ/4 = ${cm >= 1e4 ? Fmt.n(cm / 100, 0) + ' m' : Fmt.n(cm / 100, 1).replace('.', ',') + ' m'}`;
  return `dipolo 2 × ${cm >= 10 ? Fmt.n(cm, 0) : Fmt.n(cm, 1).replace('.', ',')} cm`;
}

/// Margen del ADC de 8 bits: satura, bien o poca señal, con lo que le falta al pico para el fondo de escala.
function pintarADC(s) {
  const t = $('tADC');
  if (!s || !s.funcionando || s.esFichero) { t.textContent = ''; return; }
  const pico = Math.max(1, s.frontal.picoADC), margen = 20 * Math.log10(128 / pico);
  let txt, c;
  if (s.frontal.recorte > 1e-5 || pico >= 127) { txt = 'ADC: satura'; c = C.mal; }
  else if (pico < 32) { txt = `ADC: poca señal (margen ${Fmt.n(margen, 0)} dB)`; c = C.aviso; }
  else { txt = `ADC: bien (margen ${Fmt.n(margen, 0)} dB)`; c = C.bien; }
  t.textContent = txt;
  t.style.color = c;
}
