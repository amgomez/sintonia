// Captura de la web de Sintonía con Firefox headless por WebDriver BiDi, esperando a los datos del WebSocket.
//   [ANCHO=1280] node captura.mjs URL DIR_SALIDA
// Saca las dos vistas de la FM, la AM, la AM editando módulos, la FM estrecha (parada, escaneando y con el editor de
// listas) y deja el modo como estaba.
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
const aModo = async m => {
  if (await valor('estado.modo') === m) return;
  await evaluar(`document.querySelector('#segModo [data-modo=${m}]').click()`);
  await esperarA(`!!(estado && estado.modo === '${m}' && estado.funcionando && ${{ am: 'amRes', nfm: 'nfmRes', fm: 'emisora' }[m]})`);
  await espera(4000);
};
await aModo('fm');
await esperarA('!!emisora');
await espera(4000);
await capturar('fm-emisora.png');
await evaluar(`document.querySelector('#segVistas [data-vista="1"]').click()`);
await espera(2500);
await capturar('fm-banda.png');
console.log('FM:', await valor(`JSON.stringify({fuente: estado.fuente, emisoras: estado.emisoras.length, frecuencia: estado.frecuencia, ps: emisora && emisora.rds.nombre})`));
await evaluar(`document.querySelector('#segVistas [data-vista="0"]').click()`);
await aModo('am');
await capturar('am.png');
console.log('AM:', await valor(`JSON.stringify({frecuencia: estado.frecuencia, enganchado: amRes.enganchado, desvioHz: amRes.desvioHz, cnrDB: amRes.cnrDB, modulos: [...document.querySelectorAll('#vista .panel')].map(p => p.dataset.mod)})`));
await evaluar(`document.getElementById('bEditar').click()`);
await espera(800);
await capturar('am-editando.png');
await evaluar(`document.getElementById('bEditar').click()`);
await aModo('nfm');
await capturar('nfm.png');
await evaluar(`document.querySelector('[data-esc-activo]').click()`);
await espera(6000);
await capturar('nfm-escaner.png');
console.log('NFM:', await valor(`JSON.stringify({frecuencia: estado.frecuencia, escaner: estado.escaner.activo, actual: estado.escaner.ahora.actual, activos: (estado.escaner.ahora.activos || []).length, abierto: nfmRes && nfmRes.abierto, subtono: nfmRes && nfmRes.subtono})`));
await evaluar(`estado.escaner.activo && document.querySelector('[data-esc-activo]').click()`);
await evaluar(`document.querySelector('[data-esc-editar]').click()`);
await espera(1500);
await capturar('nfm-listas.png');
await evaluar(`document.getElementById('bCerrarListas').click()`);
await aModo(modoInicial);
if (process.env.AUDIO) {
  await evaluar('audio.arrancar()');
  const medir = async () => (await evaluar(`JSON.stringify({estado: audio.ctx && audio.ctx.state, tarjeta: audio.ctx && audio.ctx.sampleRate, fsIn: Math.round(audio.fsIn), escritos: audio.escritos, leidos: Math.round(audio.pos), relleno_ms: Math.round(1000 * audio.relleno() / audio.fsIn), vacios: audio.vacios, cebando: audio.cebando})`)).result.value;
  await espera(3000); console.log('audio a los 3 s:', await medir());
  await espera(10000); console.log('audio a los 13 s:', await medir());
}
console.log('consola:', consola.length ? consola.join('\n') : '(vacía)');
await orden('session.end', {});
ws.close();
ff.kill();
