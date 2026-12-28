// Captura del modo ADS-B de Sintonía con Firefox headless por WebDriver BiDi (como captura.mjs).
//   [ANCHO=1280] [RECEPTOR=40.4,-3.7] node captura_adsb.mjs URL DIR_SALIDA
// Pasa a ADS-B, da la posición del receptor en el localStorage de su perfil (temporal), elige el primer avión con
// posición y saca las cuatro vistas, el mapa con las teselas de OpenStreetMap y el diálogo del receptor. Deja el modo
// como estaba. Con la grabación de genera_adsb.cpp, RECEPTOR=40.4,-3.7 (el escenario es inventado, cerca de Madrid).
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
if (await valor('estado.modo') !== 'adsb') await evaluar(`document.querySelector('#segModo [data-modo=adsb]').click()`);
await esperarA(`!!(estado && estado.modo === 'adsb' && estado.funcionando && adsbRes)`);
if (process.env.RECEPTOR) {
  const [la, lo] = process.env.RECEPTOR.split(',').map(Number);
  await evaluar(`receptor = {lat: ${la}, lon: ${lo}}; guardarLS('sintonia.receptor', receptor); mandarReceptor(); 1`);
}
await esperarA('adsb.aviones.some(a => a.lat !== undefined)');
await espera(6000);
await evaluar(`centrarMapa(); elegirAvion((adsb.aviones.find(a => a.lat !== undefined && a.adsb && !a.tierra) || adsb.aviones[0]).icao); 1`);
await espera(2500);
await capturar('adsb-trafico.png');
console.log('ADS-B:', await valor(`JSON.stringify({aviones: adsb.aviones.map(a => [a.icao, a.vuelo, a.lat !== undefined]), elegido: adsb.seleccion, mensajes: adsb.mensajes.length, resumen: adsbRes && {aviones: adsbRes.aviones, conPosicion: adsbRes.conPosicion, receptor: adsbRes.receptor}})`));
for (const [k, nombre] of [[1, 'adsb-senal.png'], [2, 'adsb-mensajes.png'], [3, 'adsb-frontal.png']]) {
  await evaluar(`document.querySelector('#segVistas [data-vista="${k}"]').click()`);
  await espera(3000);
  await capturar(nombre);
}
await evaluar(`document.querySelector('#segVistas [data-vista="0"]').click()`);
await espera(1000);
await evaluar(`(() => { const s = document.querySelector('[data-mapa-fondo]'); s.value = 'osm'; s.dispatchEvent(new Event('change')); return 1; })()`);
await espera(6000);
await capturar('adsb-osm.png');
console.log('teselas:', await valor(`JSON.stringify({pedidas: teselas.size, cargadas: [...teselas.values()].filter(t => t.ok).length})`));
await evaluar(`(() => { const s = document.querySelector('[data-mapa-fondo]'); s.value = 'dibujado'; s.dispatchEvent(new Event('change')); return 1; })()`);
await evaluar(`abrirReceptor(); 1`);
await espera(800);
await capturar('adsb-receptor.png');
await evaluar(`document.getElementById('bCerrarRec').click()`);
if (modoInicial !== 'adsb') await evaluar(`document.querySelector('#segModo [data-modo=${modoInicial}]').click()`);
await espera(1500);
console.log('consola:', consola.length ? consola.join('\n') : '(vacía)');
await orden('session.end', {});
ws.close();
ff.kill();
