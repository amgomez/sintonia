// Cuánto tarda la página en volver a conectar cuando Sintonía vuelve tras estar parada un rato (se lanza en el Mac).
//   node reconexion.mjs SEGUNDOS_PARADA DIR GRABACION
// Arranca en el servidor (HOST, por defecto localhost) una Sintonía de prueba en el puerto 8021, con datos en /tmp/sx2 (modo ADS-B) y la GRABACION
// (ruta allí, con su .json; p. ej. la de genera_adsb.cpp), abre la página en Firefox sin ventana, para el servidor
// SEGUNDOS_PARADA, lo relanza y mide cuánto tarda la página en tener estado. Imprime cuándo hizo la página cada
// `new WebSocket`. No toca el HackRF. El 14/12/2026, sin la sonda (/sonda), tras 420 s parada: ver README, trampas.
import { spawn, execFileSync } from 'node:child_process';
import { mkdtempSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
const [caido, dir, grabacion] = [Number(process.argv[2]), process.argv[3], process.argv[4]];
const host = process.env.HOST || 'localhost';
const url = `http://${host}:8021/`;
const ssh = orden => host === 'localhost'
  ? execFileSync('sh', ['-c', orden], { stdio: ['ignore', 'pipe', 'pipe'] }).toString()
  : execFileSync('ssh', ['-o', 'BatchMode=yes', host, orden], { stdio: ['ignore', 'pipe', 'pipe'] }).toString();
// `cd` y el lanzamiento, separados: con `cd … && setsid … &` va a segundo plano la lista entera, que conserva la salida
// de la sesión SSH, y ssh no vuelve
ssh('mkdir -p /tmp/sx2 && test -f /tmp/sx2/ajustes.json || echo \'{"modo":"adsb"}\' > /tmp/sx2/ajustes.json');
const arrancar = () => ssh(`cd ~/sintonia; setsid nohup ./sintonia --puerto 8021 --datos /tmp/sx2 --fichero ${grabacion} > /tmp/sx2/salida.log 2>&1 < /dev/null &`);
const parar = () => { try { ssh('pkill -f "puerto 802[1]"'); } catch (_) {} };
parar();
arrancar();
await new Promise(ok => setTimeout(ok, 1500));
const perfil = mkdtempSync(join(dir, 'perfil-'));
const ff = spawn('/Applications/Firefox.app/Contents/MacOS/firefox', ['--headless', '--no-remote', '--profile', perfil, '--remote-debugging-port', '0'], { stdio: ['ignore', 'ignore', 'pipe'] });
const puerto = await new Promise((ok, mal) => { let b = ''; const t = setTimeout(() => mal(new Error('sin BiDi')), 30000); ff.stderr.on('data', d => { b += d; const m = b.match(/WebDriver BiDi listening on ws:\/\/127\.0\.0\.1:(\d+)/); if (m) { clearTimeout(t); ok(m[1]); } }); });
const ws = new WebSocket(`ws://127.0.0.1:${puerto}/session`);
await new Promise(ok => ws.addEventListener('open', ok));
let id = 0; const pend = new Map();
ws.addEventListener('message', e => { const m = JSON.parse(e.data); if (m.id && pend.has(m.id)) { pend.get(m.id)(m); pend.delete(m.id); } });
const orden = (method, params) => new Promise(ok => { const i = ++id; pend.set(i, ok); ws.send(JSON.stringify({ id: i, method, params })); });
const espera = ms => new Promise(ok => setTimeout(ok, ms));
await orden('session.new', { capabilities: {} });
const tab = (await orden('browsingContext.create', { type: 'tab' })).result.context;
await orden('browsingContext.navigate', { context: tab, url, wait: 'complete' });
const valor = async e => { const r = await orden('script.evaluate', { expression: e, target: { context: tab }, awaitPromise: true }); return r.result && r.result.result && r.result.result.value; };
for (let k = 0; k < 60 && !(await valor('!!estado')); k++) await espera(250);
console.log('conectada al principio:', await valor('!!estado'));
// cada `new WebSocket` de la página, con su hora
await valor(`(() => { window._intentos = []; const W = window.WebSocket; window.WebSocket = function (u, p) { window._intentos.push(Date.now()); return new W(u, p); }; window.WebSocket.prototype = W.prototype; return 1; })()`);
parar();
const tCaida = Date.now();
console.log(`servidor parado; ${caido} s caído…`);
await espera(caido * 1000);
const n0 = await valor('window._intentos.length');
arrancar();
const t0 = Date.now();
let t1 = null;
for (let k = 0; k < 600; k++) { if (await valor('!!(estado && estado.funcionando)')) { t1 = Date.now(); break; } await espera(200); }
const intentos = JSON.parse(await valor('JSON.stringify(window._intentos)'));
console.log(`intentos de la página mientras estaba caído: ${n0}; después de relanzarlo: ${intentos.length - n0}`);
console.log('intentos (s desde el relanzamiento):', intentos.map(t => ((t - t0) / 1000).toFixed(1)).join(' '));
console.log(t1 ? `reconectada ${((t1 - t0) / 1000).toFixed(1)} s después de relanzar el servidor` : 'NO reconecta en 120 s');
await orden('session.end', {});
ws.close();
ff.kill();
parar();
