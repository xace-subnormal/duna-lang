// Prueba la página en un Chromium sin ventana: abre cada programa, revisa que dibuje o
// escriba, usa el teclado, el ratón y el editor, y no admite errores en la consola.
//   CHROMIUM=/ruta/a/chromium node web/navegador.mjs [carpeta para las capturas] [casos]
// SITIO=https://... prueba la página publicada en vez de build/web/sitio.
// casos: una expresión regular con los nombres (así se corren partes a la vez).
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';

const sitio = path.resolve(import.meta.dirname, '../build/web/sitio'), fotos = process.argv[2];
const cuales = new RegExp(process.argv[3] || '.');
const TIPO = { html: 'text/html', js: 'text/javascript', css: 'text/css', wasm: 'application/wasm', json: 'application/json', svg: 'image/svg+xml' };
const srv = http.createServer((q, r) => {
  // En una subcarpeta, como en GitHub Pages.
  const f = path.join(sitio, new URL(q.url, 'http://x').pathname.replace(/^\/duna-lang/, '').replace(/\/$/, '/index.html'));
  if (!f.startsWith(sitio) || !fs.existsSync(f)) { r.writeHead(404); return r.end(); }
  r.writeHead(200, { 'content-type': TIPO[f.split('.').pop()] || 'application/octet-stream' });
  fs.createReadStream(f).pipe(r);
}).listen(0, '127.0.0.1');
await new Promise((f) => srv.once('listening', f));
const base = process.env.SITIO || `http://127.0.0.1:${srv.address().port}/duna-lang/`;

const perfil = fs.mkdtempSync(path.join(os.tmpdir(), 'duna-web-'));
const nav = spawn(process.env.CHROMIUM || 'chromium', ['--headless=new', '--no-sandbox', '--remote-debugging-port=0', '--use-gl=angle',
  `--use-angle=${process.env.ANGLE || 'swiftshader'}`, '--enable-unsafe-swiftshader', '--autoplay-policy=no-user-gesture-required', '--mute-audio', '--lang=en-US', '--accept-lang=en-US', '--user-data-dir=' + perfil, 'about:blank'], { stdio: ['ignore', 'ignore', 'pipe'] });
const url = await new Promise((ok, no) => { let s = ''; nav.stderr.on('data', (d) => { const m = (s += d).match(/ws:\/\/\S+/); if (m) ok(m[0]); }); nav.on('exit', () => no(new Error(s))); });
const ws = new WebSocket(url), pend = new Map(), quejas = [];
await new Promise((f) => { ws.onopen = f; });
let n = 0;
const cmd = (method, params = {}, sessionId) => new Promise((ok, no) => { pend.set(++n, [ok, no]); ws.send(JSON.stringify({ id: n, method, params, sessionId })); });
ws.onmessage = ({ data }) => {
  const m = JSON.parse(data);
  if (m.id) { const [ok, no] = pend.get(m.id); pend.delete(m.id); if (m.error) no(new Error(m.error.message)); else ok(m.result); }
  if (m.method === 'Runtime.exceptionThrown') quejas.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
  if (m.method === 'Runtime.consoleAPICalled' && m.params.type === 'error') quejas.push(m.params.args.map((a) => a.description || a.value).join(' '));
  if (m.method === 'Log.entryAdded' && m.params.entry.level === 'error') quejas.push(m.params.entry.text + ' ' + (m.params.entry.url || ''));
};
const { targetId } = await cmd('Target.createTarget', { url: 'about:blank' });
const { sessionId } = await cmd('Target.attachToTarget', { targetId, flatten: true });
const c = (m, p) => cmd(m, p, sessionId);
for (const d of ['Page', 'Runtime', 'Log']) await c(d + '.enable');
const js = async (e) => { const r = await c('Runtime.evaluate', { expression: e, awaitPromise: true, returnByValue: true }); if (r.exceptionDetails) throw new Error(e + ': ' + r.exceptionDetails.exception.description); return r.result.value; };
const dormir = (ms) => new Promise((f) => setTimeout(f, ms));
const hasta = async (e, que, ms = 10000) => { for (const t = Date.now(); Date.now() - t < ms; await dormir(100)) if (await js(e)) return; throw new Error(`no pasó: ${que}; estado: ${await js("$('estado').textContent + ' | ' + $('consola').textContent.slice(0, 500)".replaceAll('$(', 'document.getElementById('))}`); };
const foto = async (f, toda) => { if (fotos) fs.writeFileSync(path.join(fotos, f + '.png'), Buffer.from((await c('Page.captureScreenshot', { captureBeyondViewport: !!toda })).data, 'base64')); };
const tam = (w, h, movil = false) => c('Emulation.setDeviceMetricsOverride', { width: w, height: h, deviceScaleFactor: 1, mobile: movil });
const abrir = async (h) => { await c('Page.navigate', { url: 'about:blank' }); await c('Page.navigate', { url: base + h }); await hasta("document.readyState === 'complete' && document.querySelector('#muestras button') !== null", 'cargar la página', 30000); };
const con = "document.getElementById('consola').textContent", est = "document.getElementById('estado').textContent";
// Los colores distintos del cuadro que se ve: un cuadro vacío tiene uno.
const colores = "(async()=>{const l=document.getElementById('lienzo');if(document.getElementById('pantalla').hidden)return 0;const b=await createImageBitmap(l),o=new OffscreenCanvas(64,36),x=o.getContext('2d');x.drawImage(b,0,0,64,36);return new Set(new Uint32Array(x.getImageData(0,0,64,36).data.buffer)).size})()";
const huella = "(async()=>{const b=await createImageBitmap(document.getElementById('lienzo')),o=new OffscreenCanvas(64,36),x=o.getContext('2d');x.drawImage(b,0,0,64,36);return String(new Uint32Array(x.getImageData(0,0,64,36).data.buffer).reduce((a,v)=>(a*31+v)>>>0,7))})()";
const cuadros = async (s) => { await js("{const l=document.getElementById('lienzo'),x=l.getContext('bitmaprenderer');window.nc=0;if(!x.viejo){x.viejo=x.transferFromImageBitmap;x.transferFromImageBitmap=function(b){window.nc++;this.viejo(b)}}}"); await dormir(s * 1000); return Math.round((await js('window.nc')) / s); };
const tecla = (code, key, soltar) => c('Input.dispatchKeyEvent', { type: soltar ? 'keyUp' : 'keyDown', code, key });

let mal = 0;
async function terminar() {
  ws.close(); nav.kill(); srv.close(); srv.closeAllConnections();
  await new Promise((f) => (nav.exitCode === null && nav.signalCode === null ? nav.once('exit', f) : f()));
  await dormir(200);
  fs.rmSync(perfil, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
  console.log(mal ? `${mal} mal` : 'todo bien');
  process.exit(mal ? 1 : 0);
}
setTimeout(() => { mal++; console.log('FALLA: pasaron 90 segundos'); terminar(); }, 90000);
const caso = async (nombre, f) => {
  if (!cuales.test(nombre)) return;
  quejas.length = 0;
  try { const r = await f(); if (quejas.length) throw new Error(quejas.join('\n')); console.log('ok   ', nombre, r ?? ''); } catch (e) { mal++; console.log('FALLA', nombre, [e.message, ...quejas].join('\n').slice(0, 1200)); await foto('falla-' + nombre).catch(() => {}); if (/descargar|downloaded/.test(e.message)) terminar(); }
};

await c('Emulation.setLocaleOverride', { locale: 'en-US' });
await c('Emulation.setUserAgentOverride', { userAgent: await js('navigator.userAgent'), acceptLanguage: 'en-US' });
await tam(1280, 800);
await caso('portada', async () => {
  const t = Date.now();
  await abrir('#p=dunes');
  await hasta(`${colores}.then(n=>n>50)`, 'dibujar las dunas');
  const ms = Date.now() - t, f = await cuadros(2);
  await foto('portada');
  return `${ms} ms hasta dibujar, ${f} cuadros/s`;
});
await caso('ratón', async () => {
  const p = await js("(()=>{const r=document.getElementById('lienzo').getBoundingClientRect();return [r.left+r.width*.2,r.top+r.height*.4]})()");
  await c('Input.dispatchMouseEvent', { type: 'mouseMoved', x: p[0], y: p[1] });
  await dormir(1500);
  await foto('raton');
});
await caso('editor', async () => {
  await abrir('#p=dunes');
  await js("{const f=document.getElementById('fuente');f.focus();f.setSelectionRange(0,0)}");
  await c('Input.insertText', { text: 'fn roto( = 3\n' });
  await hasta(`/error/.test(${est}) || /line|línea/.test(${con})`, 'marcar el error');
  if (!(await js("document.querySelectorAll('.mal').length"))) throw new Error('el error no se subraya');
});
await caso('hola', async () => { await abrir('#p=hello'); await hasta(`/counter: 10/.test(${con})`, 'contar hasta 10'); await foto('hola'); return js(est); });
await caso('errores', async () => { await abrir('#p=broken'); await hasta("document.querySelectorAll('#consola button').length === 3", 'mostrar los 3 errores'); await foto('errores'); });
await caso('idioma', async () => { await js("document.getElementById('idioma').click()"); await hasta(`/línea/.test(${con})`, 'pasar a español'); await foto('es'); await js("document.getElementById('idioma').click()"); });
await caso('fallos', async () => { await abrir('#p=errors'); await hasta(`/in stock: 1/.test(${con}) && /keeps running/.test(${con})`, 'terminar'); });
await caso('vida', async () => { await abrir('#p=life'); await hasta(`${colores}.then(n=>n>5)`, 'dibujar'); return `${await cuadros(2)} cuadros/s`; });
await caso('enlace', async () => {
  await abrir('#p=hello');
  await js(`{const f=document.getElementById('fuente');f.focus();f.select();document.execCommand('insertText',false,'init {\\n    print("ñandú", 6 * 7)\\n}\\n')}`);
  await js("document.getElementById('compartir').click()"); await dormir(400);
  const h = await js('location.hash');
  await abrir(h);
  await hasta(`/No errors/.test(${est})`, 'abrir el enlace sin ejecutarlo');
  await js("document.getElementById('correr').click()");
  await hasta(`/ñandú 42/.test(${con})`, 'correr lo compartido');
  await js(`{const f=document.getElementById('fuente');f.focus();f.select();document.execCommand('insertText',false,'process eco\\n    on each(Line)\\n    read Line\\n= print("eco", Line)\\n\\ninit { start eco }\\n');document.getElementById('correr').click()}`);
  await hasta("!document.getElementById('entrada').hidden", 'mostrar la entrada'); await dormir(300);
  await js("{const l=document.getElementById('linea');l.value='hola';document.getElementById('entrada').requestSubmit()}");
  await hasta(`/eco hola/.test(${con})`, 'leer una línea');
  await js(`{const f=document.getElementById('fuente');f.focus();f.select();document.execCommand('insertText',false,'process p\\n    on start\\n= {}\\ninit { }\\n')}`);
});
for (const [id, k, seg] of [['bastion', 'KeyW', 2]]) await caso(id, async () => {
  const t = Date.now();
  await abrir('#p=' + id);
  await hasta(`${colores}.then(n=>n>50)`, 'dibujar', 20000);
  const ms = Date.now() - t;
  await js("document.getElementById('lienzo').focus()");
  await dormir(800);
  const a = await js(huella);
  await tecla(k, 'w'); const f = await cuadros(seg); await tecla(k, 'w', true);
  await foto(id);
  if (a === (await js(huella))) throw new Error('la tecla no movió nada');
  return `${ms} ms hasta dibujar, ${f} cuadros/s`;
});
await caso('disparo', async () => {
  // El primer clic toma el ratón; el segundo dispara: el arma alumbra y el cuadro cambia.
  await tam(1280, 800);
  await abrir('#p=bastion');
  await hasta(`${colores}.then(n=>n>50)`, 'dibujar', 20000);
  // El juego, con un proceso más que cuenta sus disparos.
  await js(`{const f=document.getElementById('fuente'),v=f.value.replace(/init \\{/,'process contar\\n    on changed(Juego)\\n    read Juego\\n= if Juego.arma.disparos > 0 { print("disparos:", Juego.arma.disparos) }\\n\\ninit {').replace('start simular','start simular\\n    start contar');f.focus();f.select();document.execCommand('insertText',false,v);document.getElementById('correr').click();document.getElementById('correr').click()}`);
  await dormir(300);
  await hasta(`/Running/.test(${est}) && !document.getElementById('pantalla').hidden`, 'correr con el contador');
  await dormir(500);
  await js("{window.ev=[];const f=Worker.prototype.postMessage;Worker.prototype.postMessage=function(m,...r){if(m.tipo==='evento'&&m.e[0]===3)window.ev.push(m.e.slice(1,3).join());return f.call(this,m,...r)}}");
  const [x, y] = await js("(()=>{const l=document.getElementById('lienzo');l.scrollIntoView({block:'center'});const r=l.getBoundingClientRect();return [r.left+r.width/2,r.top+r.height/2]})()");
  const boton = (type) => c('Input.dispatchMouseEvent', { type, x, y, button: 'left', buttons: type === 'mousePressed' ? 1 : 0, clickCount: 1 });
  await boton('mousePressed'); await boton('mouseReleased');
  await hasta("document.pointerLockElement !== null", 'tomar el ratón');
  await js('window.ev.length = 0');
  await boton('mousePressed'); await dormir(120); await foto('disparo'); await boton('mouseReleased');
  await dormir(100);
  const ev = await js("window.ev.join(' ')");
  await hasta(`/disparos: 1/.test(${con})`, 'disparar', 8000);
  if (ev !== '0,1 0,0') throw new Error('el clic no llega al programa: ' + ev);
  // Un toque de duración cero: el programa tiene que verlo igual, también si va lento.
  await dormir(600);
  await js("{const l=document.getElementById('lienzo');window.ev.length=0;window.t=performance.now();const p=t=>l.dispatchEvent(new PointerEvent(t,{pointerId:1,pointerType:'mouse',button:0,buttons:t==='pointerdown'?1:0}));p('pointerdown');p('pointerup')}");
  await hasta(`/disparos: 2/.test(${con})`, 'disparar con un toque corto', 8000);
});
await caso('partículas', async () => {
  await tam(1280, 800);
  await abrir('#p=particles');
  await hasta(`${colores}.then(n=>n>50)`, 'dibujar');
  const f = await cuadros(4);
  await foto('particulas');
  await js("document.getElementById('lienzo').focus()");
  await tecla('Space', ' '); await dormir(100); await tecla('Space', ' ', true);
  await dormir(2500);
  await foto('particulas-otras');
  return `${f} cuadros/s`;
});
await caso('en vivo', async () => {
  // Editar sin detener: el contador sigue donde iba, con el código nuevo.
  const poner = (de, a) => js(`{const f=document.getElementById('fuente'),v=f.value.replace(${de},${JSON.stringify(a)});f.focus();f.select();document.execCommand('insertText',false,v)}`);
  await abrir('#p=hello');
  await hasta(`/counter: 3/.test(${con})`, 'contar');
  await poner('/counter: /', 'nuevo: ');
  await hasta(`/nuevo: /.test(${con})`, 'recargar');
  const s = await js(con), a = +s.match(/counter: (\d+)[^\d]*nuevo/)[1], b = +s.match(/nuevo: (\d+)/)[1];
  if (b !== a && b !== a + 1) throw new Error(`perdió el estado: de ${a} a ${b}`);
  await poner('/Counter >= 10/', 'Counter >= 1000');
  // Un error no detiene lo que corre.
  await poner('/Counter \\+ 1/', 'Counter + ');
  await hasta(`/error/.test(${est})`, 'mostrar el error');
  if ((await js("document.getElementById('correr').textContent")) !== 'Stop') throw new Error('el error detuvo el programa');
  // Con la GPU, muchas veces seguidas, y datos que dejan de encajar.
  await abrir('#p=bastion'); await hasta(`${colores}.then(n=>n>50)`, 'dibujar', 20000);
  for (let i = 0; i < 20; i++) { await js("document.getElementById('estado').textContent=''"); await poner('/^/', '// ' + i + '\n'); await hasta(`/Reloaded/.test(${est})`, 'recargar Bastión'); }
  await dormir(300); await hasta(`${colores}.then(n=>n>50)`, 'dibujar tras recargar');
  await abrir('#p=particles'); await hasta(`${colores}.then(n=>n>50)`, 'dibujar'); await dormir(500);
  await poner('/kinds: int = 6/', 'kinds: int = 8');
  await hasta(`/Started over/.test(${est})`, 'empezar de cero'); await hasta(`${colores}.then(n=>n>50)`, 'dibujar otra vez');
});
await caso('teléfono', async () => {
  await tam(390, 844, true); await abrir('#p=dunes'); await hasta(`${colores}.then(n=>n>50)`, 'dibujar');
  await foto('telefono');
  const w = await js('document.documentElement.scrollWidth'); if (w > 390) throw new Error('se desborda: ' + w);
  await tam(390, 5200, true); await dormir(300); await foto('telefono-toda');
});
await caso('toda', async () => { await tam(1280, 3600); await abrir('#p=dunes'); await hasta(`${colores}.then(n=>n>50)`, 'dibujar'); await foto('toda'); });

await terminar();
