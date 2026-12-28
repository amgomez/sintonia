// Captura de la pestaña «Cadena» de Sintonía con Firefox headless por WebDriver BiDi (en el Mac).
//   [ANCHO=1600] node captura_cadena.mjs URL DIR_SALIDA
// Saca la pestaña «Cadena» de cada modo y, en FM y AM, rompe cada cosa y mide lo que pasa (piloto, RDS, MER, C/N),
// con una captura de cada rotura. Al acabar, repara y deja el modo como estaba. Con un servidor de prueba.
import { spawn } from 'node:child_process';
import { mkdtempSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';

const [url, salida] = process.argv.slice(2);
const ANCHO = Number(process.env.ANCHO || 1600);   // ANCHO=1280 para una ventana de portátil
const ALTO = Number(process.env.ALTO || 1000);
const perfil = mkdtempSync(join(salida, 'perfil-'));
writeFileSync(join(perfil, 'user.js'), process.env.AUDIO
  ? 'user_pref("media.autoplay.default", 0);\nuser_pref("media.autoplay.block-webaudio", false);\n'
  : 'user_pref("media.autoplay.default", 5);\n');
const ff = spawn('/Applications/Firefox.app/Contents/MacOS/firefox',
  ['--headless', '--no-remote', '--profile', perfil, `--window-size=${ANCHO},${ALTO}`, '--remote-debugging-port', '0'],
  { stdio: ['ignore', 'ignore', 'pipe'] });
const puerto = await new Promise((ok, mal) => {
  let buf = '';
  const t = setTimeout(() => mal(new Error('Firefox no avisa de BiDi')), 30000);
  ff.stderr.on('data', d => {
    buf += d;
    const m = buf.match(/WebDriver BiDi listening on ws:\/\/127\.0\.0\.1:(\d+)/);
    if (m) { clearTimeout(t); ok(m[1]); }
  });
});
const ws = new WebSocket(`ws://127.0.0.1:${puerto}/session`);
await new Promise(ok => ws.addEventListener('open', ok));
let id = 0;
const pendientes = new Map();
const consola = [];
ws.addEventListener('message', e => {
  const m = JSON.parse(e.data);
  if (m.id && pendientes.has(m.id)) { pendientes.get(m.id)(m); pendientes.delete(m.id); }
  else if (m.method === 'log.entryAdded') consola.push(`${m.params.level}: ${m.params.text}`);
});
const orden = (method, params) => new Promise(ok => { const i = ++id; pendientes.set(i, ok); ws.send(JSON.stringify({ id: i, method, params })); });
const espera = ms => new Promise(ok => setTimeout(ok, ms));

await orden('session.new', { capabilities: {} });
await orden('session.subscribe', { events: ['log.entryAdded'] });
const tab = (await orden('browsingContext.create', { type: 'tab' })).result.context;
await orden('browsingContext.setViewport', { context: tab, viewport: { width: ANCHO, height: ALTO } });
await orden('browsingContext.navigate', { context: tab, url, wait: 'complete' });
const evaluar = async expr => (await orden('script.evaluate', { expression: expr, target: { context: tab }, awaitPromise: true })).result;
const esperarA = async (expr, ms = 20000) => {
  for (let k = 0; k < ms / 500; k++) {
    const r = await evaluar(expr);
    if (r && r.result && r.result.value) return true;
    await espera(500);
  }
  return false;
};
const capturar = async nombre => {
  const r = await orden('browsingContext.captureScreenshot', { context: tab });
  writeFileSync(join(salida, nombre), Buffer.from(r.result.data, 'base64'));
};
const valor = async expr => { const r = await evaluar(expr); return r && r.result && r.result.value; };
await esperarA('!!(estado && estado.funcionando && rf.n)');
const modoInicial = await valor('estado.modo');
const resumen = { fm: 'emisora', am: 'amRes', nfm: 'nfmRes', adsb: 'adsbRes', barrido: 'barridoRes' };
const aModo = async m => {
  if (await valor('estado.modo') !== m) {
    await evaluar(`document.querySelector('#segModo [data-modo=${m}]').click()`);
    await esperarA(`!!(estado && estado.modo === '${m}' && estado.funcionando)`, 30000);
  }
  await evaluar(`(() => { const k = vistas[modo].findIndex(v => v.cadena); document.querySelector('#segVistas [data-vista="' + k + '"]').click(); })()`);
  await esperarA(`!!(cadenaDatos && cadenaDatos.modo === '${m}' && ${resumen[m]})`, 30000);
  await espera(3000);
};
const medirFM = async () => valor(`JSON.stringify({piloto: emisora.pilotoEnganchado, mer: +emisora.mer.toFixed(1), rds: emisora.rds.sincronizado, bler: +emisora.rds.bler.toFixed(2), canal: +emisora.nivelCanalDB.toFixed(1), dec1: cadenaDatos.b.dec1.taps + ' coef, rechazo ' + cadenaDatos.b.dec1.rechazo, canalF: cadenaDatos.b.canal.taps + ' coef, rechazo ' + cadenaDatos.b.canal.rechazo, demas: cadenaDatos.b.demas.k, bits: cadenaDatos.b.adc.bits})`);
const romper = async (clave, v, ms = 6000) => { await evaluar(`enviar({ c: 'romper', clave: '${clave}', v: ${JSON.stringify(v)} })`); await espera(ms); };
if (process.env.SOLO_FM) {
  await aModo('fm');
  for (const id of ['adc', 'mezcla', 'dec1', 'cma', 'rds']) {
    await evaluar(`elegirBloque('${id}')`);
    await espera(2500);
    await capturar(`fm-${id}.png`);
  }
  console.log('consola:', consola.length ? consola.join('\n') : '(vacía)');
  await orden('session.end', {}); ws.close(); ff.kill(); process.exit(0);
}
for (const m of ['fm', 'am', 'nfm', 'adsb', 'barrido']) {
  await aModo(m);
  await capturar(`cadena-${m}.png`);
  console.log(m, 'bloques:', await valor(`[...document.querySelectorAll('.cadena [data-bloque]')].map(b => b.dataset.bloque + ': ' + b.querySelector('.bn').textContent).join(' | ')`));
}
await aModo('fm');
await evaluar(`elegirBloque('dec1')`);
await espera(1500);
console.log('FM normal:', await medirFM());
for (const [clave, v, nombre] of [['bits', 2, 'bits2'], ['bits', 1, 'bits1'], ['bits', 8, ''], ['corto1', 8, 'corto1-8'], ['corto1', 1, ''], ['aa1', true, 'aa1'], ['aa1', false, ''],
  ['aa2', true, 'aa2'], ['aa2', false, ''], ['demas', 2, 'demas2'], ['demas', 4, 'demas4'], ['demas', 1, '']]) {
  await romper(clave, v);
  const r = await medirFM();
  if (nombre) { console.log(`FM ${nombre}:`, r); await capturar(`cadena-fm-${nombre}.png`); }
}
console.log('FM reparada:', await medirFM());
await aModo('am');
const medirAM = async () => valor(`JSON.stringify({enganchado: amRes.enganchado, cnr: +(amRes.cnrDB || 0).toFixed(1), nivel: +amRes.nivelDB.toFixed(1), demas: cadenaDatos.b.demas.k})`);
console.log('AM normal:', await medirAM());
await romper('demas', 8); console.log('AM demas8:', await medirAM());
await evaluar(`elegirBloque('dec2')`); await espera(1500); await capturar('cadena-am-demas8.png');
await romper('reparar', 0); console.log('AM reparada:', await medirAM());
await evaluar(`document.querySelector('#segModo [data-modo=${modoInicial}]').click()`);
await espera(3000);
console.log('consola:', consola.length ? consola.join('\n') : '(vacía)');
await orden('session.end', {});
ws.close();
ff.kill();
