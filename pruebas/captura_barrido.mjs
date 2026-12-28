// Captura del modo barrido de Sintonía con Firefox headless por WebDriver BiDi (en el Mac).
//   [ANCHO=1600] node captura_barrido.mjs URL DIR_SALIDA
// Pasa a barrido y saca el rango completo, un trozo acercado (80–120 MHz), la ficha de una emisora de FM y la tabla de
// bandas; deja el rango completo y el modo como estaban. Con un servidor de prueba (otro puerto y otro --datos).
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
if (modoInicial !== 'barrido') {
  await evaluar(`document.querySelector('#segModo [data-modo=barrido]').click()`);
  await esperarA(`!!(estado && estado.modo === 'barrido' && estado.funcionando)`);
}
await evaluar(`enviar({ c: 'barridoRango', desde: 1, hasta: 6001 })`);
await esperarA(`!!(barridoRes && barridoRes.desde === 1 && barridoRes.hasta === 6001 && barrido.cuenta >= 8)`, 30000);
await capturar('barrido-todo.png');
console.log('todo:', await valor(`JSON.stringify({res: barridoRes, cuenta: barrido.cuenta, modulos: [...document.querySelectorAll('#vista .panel')].map(p => p.dataset.mod), bandas: document.querySelectorAll('#vista tbody tr').length})`));
await evaluar(`enviar({ c: 'barridoRango', desde: 80, hasta: 120 })`);
await esperarA(`!!(barridoRes && barridoRes.desde === 80 && barrido.cuenta >= 30)`, 30000);
await capturar('barrido-80-120.png');
// la ficha de una señal: clic donde está la emisora más fuerte de la banda de FM
const fichaF = await valor(`(() => { const v = barrido.media, f0 = barrido.fc - barrido.fs / 2, hz = barrido.fs / v.length; let k0 = 0;
  for (let k = 0; k < v.length; k++) { const f = f0 + k * hz; if (f > 88e6 && f < 108e6 && v[k] > v[k0]) k0 = k; } return f0 + k0 * hz; })()`);
await evaluar(`(() => { const w = $('cRF').clientWidth, x = (${fichaF} - (rf.fc - rf.fs / 2)) / rf.fs * w; clicEnSenal(x, 120, ${fichaF}); })()`);
await espera(800);
await capturar('barrido-ficha.png');
console.log('ficha:', await valor(`$('ficha').innerText.replace(/\\n/g, ' | ')`));
await evaluar(`$('ficha').hidden = true`);
await evaluar(`enviar({ c: 'barridoRango', desde: 1, hasta: 6001 })`);
await esperarA(`!!(barridoRes && barridoRes.desde === 1)`, 30000);
if (modoInicial !== 'barrido') await evaluar(`document.querySelector('#segModo [data-modo=${modoInicial}]').click()`);
await espera(1000);
console.log('consola:', consola.length ? consola.join('\n') : '(vacía)');
await orden('session.end', {});
ws.close();
ff.kill();
