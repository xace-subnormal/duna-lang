import { PROGRAMAS } from './programas.js';

const $ = (id) => document.getElementById(id);
const T = {
  correr: ['Run', 'Ejecutar'], detener: ['Stop', 'Detener'],
  bajando: ['Downloading the compiler', 'Descargando el compilador'],
  sinRed: ['The compiler could not be downloaded. Reload the page to try again.', 'No se pudo descargar el compilador. Recarga la página para volver a intentarlo.'],
  viejo: ['This browser is too old to run the playground: it needs WebAssembly 3 (browsers from 2025 on). The rest of the page works.', 'Este navegador es muy viejo para ejecutar Duna: hace falta WebAssembly 3 (navegadores desde 2025). El resto de la página funciona.'],
  compilando: ['Compiling', 'Compilando'], recursos: ['Downloading its music and models', 'Descargando su música y sus modelos'],
  recargado: ['Reloaded, keeping its data. Ctrl+Enter starts over.', 'Recargado, con sus datos. Ctrl+Enter empieza de nuevo.'],
  decero: ['Started over: its data did not fit the new code.', 'Empezó de nuevo: sus datos no encajaban con el código nuevo.'],
  corriendo: ['Running', 'En marcha'], detenido: ['Stopped', 'Detenido'], pausado: ['Paused while out of sight', 'En pausa mientras no se ve'],
  bien: ['No errors. Press Run (Ctrl+Enter).', 'Sin errores. Presiona Ejecutar (Ctrl+Enter).'],
  uno: ['1 error', '1 error'], varios: ['{n} errors', '{n} errores'],
  termino: ['Finished', 'Terminó'], codigo: ['Finished with code {n}', 'Terminó con el código {n}'],
  pila: ['The stack ran out: is there a recursion that never ends?', 'Se acabó la pila: ¿hay una recursión que no termina?'],
  interno: ['The page failed to run this program: ', 'La página no pudo correr este programa: '],
  copiado: ['Copied', 'Copiado'], linea: ['line', 'línea'], aviso: ['warning', 'aviso'], error: ['error', 'error'],
  escribe: ['Type a line for the program', 'Escribe una línea para el programa'],
  noFormato: ['Fix the errors first, then format.', 'Primero corrige los errores y después formatea.'],
  noEnlace: ['The link could not be copied.', 'No se pudo copiar el enlace.'],
};
const es = () => document.documentElement.dataset.l === 'es';
const t = (k, n) => T[k][+es()].replace('{n}', n);

// ---------------------------------------------------------------- colores del código
const CLAVES = new Set('arena data fn process on read write update init load unload start stop let if else and or not true false unsafe type extern const var try with match use private'.split(' '));
const TIPOS = new Set('int float bool string i8 i16 i32 i64 u8 u16 u32 u64 f32 error'.split(' '));
const PIEZAS = /(\/\/.*)|("(?:\\.|[^"\\\n])*"?)|(\b\d[\d_]*(?:\.\d+)?(?:e[+-]?\d+)?(?:ms|s|x[\da-fA-F_]+)?\b)|([\p{L}_][\p{L}\p{N}_]*)/gu;
const limpio = (s) => s.replace(/[&<>]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;' })[c]);
function pintar(s, marcas = []) {
  const trozos = [];
  let i = 0;
  for (const m of s.matchAll(PIEZAS)) {
    if (m.index > i) trozos.push([i, m.index, '']);
    i = m.index + m[0].length;
    trozos.push([m.index, i, m[1] ? 'c' : m[2] ? 's' : m[3] ? 'n' : CLAVES.has(m[4]) ? 'k' : TIPOS.has(m[4]) ? 't' : '']);
  }
  if (i < s.length) trozos.push([i, s.length, '']);
  let h = '';
  for (const [a, b, c] of trozos) {
    const cortes = [a, ...marcas.flat().filter((x) => x > a && x < b).sort((x, y) => x - y), b];
    for (let k = 1; k < cortes.length; k++) {
      const [x, y] = [cortes[k - 1], cortes[k]], mal = marcas.some((m) => x >= m[0] && x < m[1]);
      const clase = (c + (mal ? ' mal' : '')).trim(), v = limpio(s.slice(x, y));
      h += clase ? `<span class="${clase}">${v}</span>` : v;
    }
  }
  return h + '\n';
}

// ---------------------------------------------------------------- estado
let prog, activo, fuentes = {}, mensajes = [], paquete, compilador, pedidos = new Map(), nPedido = 0;
let obrero = null, corrida = 0, visible = true, estado = () => '', cancelado = null;
const editados = new Map();   // lo que cambió el visitante en cada programa
const fuente = $('fuente'), consola = $('consola'), lienzo = $('lienzo');

function decir(f) { estado = f; $('estado').textContent = f(); }
const boton = () => { $('correr').textContent = t(obrero ? 'detener' : 'correr'); };

// ---------------------------------------------------------------- editor
const rutas = () => [prog.ruta, ...(prog.archivos || [])];
function repintar() {
  const lineas = fuente.value.split('\n'), marcas = [];
  let p = 0;
  const inicio = lineas.map((l) => { const x = p; p += l.length + 1; return x; });
  for (const m of mensajes) if (m.file === activo && inicio[m.line] !== undefined)
    marcas.push([inicio[m.line] + m.start, inicio[m.line] + Math.max(m.end, m.start + 1)]);
  $('pintado').innerHTML = pintar(fuente.value, marcas);
}
function fichas() {
  $('fichas').hidden = rutas().length === 1;
  $('fichas').replaceChildren(...rutas().map((r) => {
    const b = document.createElement('button');
    b.type = 'button';
    b.textContent = r.split('/').pop();
    b.setAttribute('aria-pressed', r === activo);
    b.onclick = () => ver(r);
    return b;
  }));
}
function ver(r) {
  activo = r;
  fuente.value = fuentes[r];
  document.querySelector('.editor').scrollTop = 0;
  fichas();
  repintar();
}
function abrir(id, codigo) {
  detener();
  prog = PROGRAMAS.find((x) => x.id === id) || PROGRAMAS[0];
  fuentes = {};
  for (const r of rutas()) fuentes[r] = editados.get(r) ?? paquete.textos[r];
  if (codigo !== undefined) { fuentes[prog.ruta] = codigo; editados.set(prog.ruta, codigo); }
  mensajes = [];
  consola.textContent = '';
  $('pantalla').hidden = true;
  ver(prog.ruta);
  rotulos();
}
function rotulos() {
  boton();
  $('linea').placeholder = t('escribe');
  $('estado').textContent = estado();
  if (!prog) return;
  $('nota').textContent = prog.nota[es() ? 'es' : 'en'];
  $('muestras').replaceChildren(...PROGRAMAS.map((p) => {
    const b = document.createElement('button');
    b.type = 'button';
    b.textContent = p[es() ? 'es' : 'en'];
    b.setAttribute('aria-pressed', p === prog);
    b.onclick = () => { abrir(p.id); ejecutar(); };
    return b;
  }));
}
let espera;
function cambio() {
  fuentes[activo] = fuente.value;
  editados.set(activo, fuente.value);
  mensajes = [];
  repintar();
  clearTimeout(espera);
  espera = setTimeout(revisar, 350);
}
fuente.addEventListener('input', cambio);
const escribir = (s) => document.execCommand('insertText', false, s);   // conserva el deshacer
function reemplazar(s) {
  if (s === fuente.value) return;
  const p = fuente.selectionStart;
  fuente.focus({ preventScroll: true });
  fuente.select();
  if (!escribir(s)) { fuente.value = s; cambio(); }
  fuente.setSelectionRange(p, p);
}
let soltarTab = false;   // Esc y después Tab: salir del editor con el teclado
fuente.addEventListener('keydown', (e) => {
  if (e.key === 'Tab' && !soltarTab && !e.shiftKey) { e.preventDefault(); escribir('    '); }
  if (e.key === 'Enter' && !e.ctrlKey && !e.metaKey && !e.isComposing) {
    e.preventDefault();
    const l = fuente.value.slice(0, fuente.selectionStart).split('\n').pop();
    escribir('\n' + l.match(/^ */)[0] + (/[{([]\s*$/.test(l) ? '    ' : ''));
  }
  soltarTab = e.key === 'Escape';
});
document.addEventListener('keydown', (e) => { if (e.key === 'Enter' && (e.ctrlKey || e.metaKey)) { e.preventDefault(); ejecutar(); } });

// ---------------------------------------------------------------- compilador
function pedir(m) {
  return new Promise((ok) => {
    const id = ++nPedido;
    pedidos.set(id, ok);
    compilador.postMessage({ ...m, id, ruta: prog.ruta, archivos: fuentes, es: es() });
  });
}
const cuenta = () => { const n = mensajes.filter((m) => m.severity === 1).length; return n ? (n === 1 ? t('uno') : t('varios', n)) : ''; };
function mostrarErrores() {
  consola.replaceChildren(...mensajes.map((m) => {
    const b = document.createElement('button'), g = document.createElement('b'), i = document.createElement('i');
    b.type = 'button';
    const [texto, ...ayuda] = m.message.split('\n');
    g.textContent = `${m.file.split('/').pop()}, ${t('linea')} ${m.line + 1}: `;
    i.textContent = ayuda.length ? '\n' + ayuda.join('\n') : '';
    b.append(g, texto, i);
    b.onclick = () => irA(m);
    return b;
  }));
}
function irA(m) {
  if (fuentes[m.file] === undefined) return;
  if (m.file !== activo) ver(m.file);
  const p = fuente.value.split('\n').slice(0, m.line).reduce((s, l) => s + l.length + 1, 0) + m.start;
  fuente.focus({ preventScroll: true });
  fuente.setSelectionRange(p, p);
  const alto = parseFloat(getComputedStyle(fuente).lineHeight), ed = document.querySelector('.editor');
  ed.scrollTop = m.line * alto - ed.clientHeight / 3;
}
async function revisar() {
  const de = prog, v = JSON.stringify(fuentes), mio = obrero, vivo = mio && $('vivo').checked, r = await pedir({ tipo: vivo ? 'compilar' : 'revisar' });
  if (de !== prog || v !== JSON.stringify(fuentes)) return;
  mensajes = r.mensajes || [];
  repintar();
  if (obrero && obrero === mio && vivo && r.ir) return recargar(r.ir);
  if (obrero) return void decir(() => cuenta() || t('corriendo'));
  mostrarErrores();
  decir(() => cuenta() || t('bien'));
}

// ---------------------------------------------------------------- ejecutar
let teclas = new Set(), audio, hastaAudio = 0, bitmap, quiereRaton = false, vista;
function detener() {
  clearTimeout(sinResponder);
  corrida++;
  if (!obrero) return;
  obrero.terminate();
  obrero = null;
  teclas.clear();
  if (document.pointerLockElement) document.exitPointerLock();
  if (audio) { audio.close(); audio = null; }
  $('entrada').hidden = true;
  decir(() => t('detenido'));
  boton();
}
function agregarSalida(s, clase) {
  s = s.replace(/\x1b\[[0-9;?]*[A-Za-z]/g, '');
  if (!s) return;
  const abajo = consola.scrollHeight - consola.scrollTop - consola.clientHeight < 40;
  const n = clase ? document.createElement('span') : document.createTextNode(s);
  if (clase) { n.className = clase; n.textContent = s; }
  consola.append(n);
  while (consola.childNodes.length > 2000) consola.firstChild.remove();
  if (abajo) consola.scrollTop = consola.scrollHeight;
}
// Al editar un programa en marcha sigue con el código nuevo y los datos que tenía.
let sinResponder;
function recargar(ir) {
  obrero.postMessage({ tipo: 'recargar', ir, archivos: { ...fuentes } });
  clearTimeout(sinResponder);   // está en un lazo sin fin: de cero, como dunac run --live
  sinResponder = setTimeout(() => ejecutar(true), 5000);
}
async function ejecutar(deCero) {
  detener();
  const yo = corrida, p = prog;
  clearTimeout(espera);
  decir(() => t('compilando'));
  const t0 = performance.now(), r = await pedir({ tipo: 'compilar' });
  if (yo !== corrida) return;
  mensajes = r.mensajes || [];
  repintar();
  if (!r.ir) {
    $('pantalla').hidden = true;
    mostrarErrores();
    if (r.fallo) agregarSalida(t('interno') + r.fallo);
    return decir(() => cuenta());
  }
  const compilar = Math.round(performance.now() - t0), archivos = { ...fuentes };
  if (p.binarios) {
    decir(() => t('recursos'));
    try {
      await Promise.all(Object.entries(paquete.binarios).filter(([r]) => r.startsWith(p.binarios)).map(async ([r, b]) => { archivos[r] = new Uint8Array(await bajar('datos/' + b.archivo)); }));
    } catch { if (yo === corrida) decir(() => t('sinRed')); return; }
    if (yo !== corrida) return;
  }
  consola.textContent = '';
  $('pantalla').hidden = true;
  const caja = document.querySelector('.salida').getBoundingClientRect(), dpr = Math.min(devicePixelRatio || 1, 2);
  obrero = new Worker('ejecutor.js', { type: 'module' });
  const mio = obrero;
  boton();
  $('entrada').hidden = !/\b(Line|Key|InputEnd)\b/.test(fuentes[p.ruta]);
  obrero.onerror = (e) => { if (mio === obrero) { detener(); agregarSalida(t('interno') + e.message); } };
  obrero.onmessage = ({ data: m }) => {
    if (mio !== obrero) { m.b?.close?.(); return; }
    if (m.tipo === 'salida') agregarSalida(m.texto);
    else if (m.tipo === 'cuadro') {
      if (lienzo.width !== m.b.width || lienzo.height !== m.b.height) { lienzo.width = m.b.width; lienzo.height = m.b.height; }
      bitmap.transferFromImageBitmap(m.b);
      requestAnimationFrame(() => mio.postMessage({ tipo: 'visto' }));
    } else if (m.tipo === 'ventana') {
      vista = m;
      bitmap ??= lienzo.getContext('bitmaprenderer', { alpha: false });
      lienzo.setAttribute('aria-label', m.titulo);
      $('pantalla').hidden = false;
      $('entrada').hidden = true;
    } else if (m.tipo === 'capturar') { quiereRaton = m.si; if (!m.si && document.pointerLockElement) document.exitPointerLock(); }
    else if (m.tipo === 'completa') { if (m.si) lienzo.requestFullscreen?.().catch(() => {}); else if (document.fullscreenElement) document.exitFullscreen(); }
    else if (m.tipo === 'sonido') sonar(m.b);
    else if (m.tipo === 'listo') decir(() => deCero === true ? t('decero') : `${t('corriendo')} (${compilar} ms, ${Math.round(m.bytes / 1024)} KB)`);
    else if (m.tipo === 'recargado') { clearTimeout(sinResponder); decir(() => t('recargado')); }
    else if (m.tipo === 'decero') ejecutar(true);
    else if (m.tipo === 'norecarga') { clearTimeout(sinResponder); agregarSalida(t('interno') + m.error); }
    else if (m.tipo === 'fin') {
      clearTimeout(sinResponder);
      obrero.terminate();
      obrero = null;
      quiereRaton = false;
      if (document.pointerLockElement) document.exitPointerLock();
      $('entrada').hidden = true;
      if (m.pila) agregarSalida(t('pila'));
      if (m.error) agregarSalida(t('interno') + m.error);
      decir(() => (m.codigo ? t('codigo', m.codigo) : t('termino')));
      boton();
    }
  };
  quiereRaton = false;
  obrero.postMessage({ tipo: 'correr', modulo: paquete.runtime, textos: paquete.textos, archivos, ruta: p.ruta, ir: r.ir, es: es(), lugar: { w: Math.round(caja.width * dpr), h: Math.round((caja.height - 44) * dpr) } });
  if (!visible) obrero.postMessage({ tipo: 'pausa', si: true });
}
function pausar() {
  const v = enPantalla && !document.hidden;
  if (v === visible) return;
  visible = v;
  obrero?.postMessage({ tipo: 'pausa', si: !v });
}
let enPantalla = true;
new IntersectionObserver(([e]) => { enPantalla = e.isIntersecting; pausar(); }).observe(document.querySelector('.salida'));
document.addEventListener('visibilitychange', pausar);

// ---------------------------------------------------------------- sonido
function sonar(b) {
  audio ??= new AudioContext({ sampleRate: 44100 });
  if (audio.state === 'suspended') return void audio.resume();   // hasta que alguien toque la página
  const x = audio.createBuffer(2, b.length / 2, 44100);
  for (let c = 0; c < 2; c++) { const d = x.getChannelData(c); for (let i = 0; i < d.length; i++) d[i] = b[2 * i + c]; }
  const s = audio.createBufferSource();
  s.buffer = x;
  s.connect(audio.destination);
  if (hastaAudio < audio.currentTime || hastaAudio > audio.currentTime + 1) hastaAudio = audio.currentTime + 0.03;
  s.start(hastaAudio);
  hastaAudio += x.duration;
}

// ---------------------------------------------------------------- teclado, ratón y dedos
const evento = (...e) => obrero?.postMessage({ tipo: 'evento', e });
const SDL = { Enter: 40, Escape: 41, Backspace: 42, Tab: 43, Space: 44, Minus: 45, Equal: 46, BracketLeft: 47, BracketRight: 48, Backslash: 49, Semicolon: 51, Quote: 52, Backquote: 53, Comma: 54, Period: 55, Slash: 56, CapsLock: 57, Insert: 73, Home: 74, PageUp: 75, Delete: 76, End: 77, PageDown: 78, ArrowRight: 79, ArrowLeft: 80, ArrowDown: 81, ArrowUp: 82, IntlBackslash: 100, ControlLeft: 224, ShiftLeft: 225, AltLeft: 226, MetaLeft: 227, ControlRight: 228, ShiftRight: 229, AltRight: 230, MetaRight: 231 };
for (let i = 0; i < 26; i++) SDL['Key' + String.fromCharCode(65 + i)] = 4 + i;
for (let i = 1; i <= 10; i++) SDL['Digit' + (i % 10)] = 29 + i;
for (let i = 1; i <= 12; i++) SDL['F' + i] = 57 + i;
const soltar = () => { for (const k of teclas) evento(1, k, 0, 0, 0); teclas.clear(); };
lienzo.addEventListener('keydown', (e) => {
  const k = SDL[e.code];
  if (!k || !obrero || e.metaKey || (e.ctrlKey && e.key === 'Enter')) return;
  if (e.key === 'Tab') return;   // Tab sale del juego
  e.preventDefault();
  if (e.repeat) return;
  teclas.add(k);
  evento(0, k, [...e.key].length === 1 ? e.key.codePointAt(0) : 0, 0, 0);
});
lienzo.addEventListener('keyup', (e) => { const k = SDL[e.code]; if (teclas.delete(k)) evento(1, k, 0, 0, 0); });
lienzo.addEventListener('blur', () => { soltar(); evento(8, 0, 0, 0, 0); });
lienzo.addEventListener('focus', () => evento(8, 1, 0, 0, 0));
// Dónde cae el puntero dentro del cuadro, que se muestra centrado y sin deformar.
function donde(e) {
  const r = lienzo.getBoundingClientRect(), z = Math.min(r.width / lienzo.width, r.height / lienzo.height);
  const w = lienzo.width * z, h = lienzo.height * z, a = (v) => Math.min(Math.max(v, 0), 1);
  return [a((e.clientX - r.left - (r.width - w) / 2) / w), a((e.clientY - r.top - (r.height - h) / 2) / h), vista ? vista.w / w : 1];
}
async function tomar() {
  try { await lienzo.requestPointerLock(); } catch (e) { if (e.name === 'NotSupportedError') quiereRaton = false; }
}
const apretados = new Set();
const apretar = (b) => { apretados.add(b); evento(3, b, 1, 0, 0); };
const soltarBoton = (b) => { if (apretados.delete(b)) evento(3, b, 0, 0, 0); };
let dedos = new Map(), libres = 0;
lienzo.addEventListener('pointerdown', (e) => {
  if (!obrero) return;
  lienzo.focus({ preventScroll: true });
  const [x, y] = donde(e);
  if (e.pointerType === 'touch') { const id = libres++ % 1000; dedos.set(e.pointerId, id); return evento(5, id, 0, x, y); }
  // El primer clic toma el ratón. Si el navegador lo niega, se juega sin tomarlo.
  if (quiereRaton && !document.pointerLockElement && lienzo.requestPointerLock) return void tomar();
  // Con el ratón tomado, capturar el puntero es un error (y no hace falta).
  if (!document.pointerLockElement) lienzo.setPointerCapture(e.pointerId);
  evento(2, 0, 0, x, y);
  apretar(e.button);
});
lienzo.addEventListener('pointermove', (e) => {
  if (!obrero) return;
  const [x, y, z] = donde(e);
  if (e.pointerType === 'touch') { if (dedos.has(e.pointerId)) evento(5, dedos.get(e.pointerId), 2, x, y); return; }
  if (quiereRaton && !document.pointerLockElement) return;
  if (e.button >= 0) { if (e.buttons & [1, 4, 2][e.button]) apretar(e.button); else soltarBoton(e.button); }
  evento(2, Math.round(e.movementX * z * 100), Math.round(e.movementY * z * 100), x, y);
});
const levantar = (e) => {
  if (e.pointerType === 'touch') { if (dedos.has(e.pointerId)) { const [x, y] = donde(e); evento(5, dedos.get(e.pointerId), 1, x, y); dedos.delete(e.pointerId); } } else if (e.type === 'pointercancel') for (const b of [...apretados]) soltarBoton(b); else soltarBoton(e.button);
};
lienzo.addEventListener('pointerup', levantar);
lienzo.addEventListener('pointercancel', levantar);
lienzo.addEventListener('contextmenu', (e) => { if (obrero) e.preventDefault(); });
// La rueda desplaza la página, salvo que se esté usando el programa.
lienzo.addEventListener('wheel', (e) => { if (obrero && document.activeElement === lienzo) { e.preventDefault(); evento(4, 0, 0, 0, -Math.sign(e.deltaY)); } }, { passive: false });
$('ampliar').onclick = () => { $('pantalla').requestFullscreen?.().catch(() => {}); lienzo.focus(); };
$('entrada').onsubmit = (e) => {
  e.preventDefault();
  const s = $('linea').value + '\n';
  agregarSalida(s, 'eco');
  obrero?.postMessage({ tipo: 'entrada', b: new TextEncoder().encode(s) });
  $('linea').value = '';
};
$('linea').addEventListener('keydown', (e) => { if (e.ctrlKey && e.key === 'd') { e.preventDefault(); obrero?.postMessage({ tipo: 'entrada', b: [], cerrar: true }); } });

// ---------------------------------------------------------------- botones
$('correr').onclick = () => (obrero ? detener() : ejecutar());
$('formatear').onclick = async () => {
  if (activo !== prog.ruta) ver(prog.ruta);
  const antes = fuente.value, r = await pedir({ tipo: 'formatear' });
  if (fuente.value !== antes) return;
  if (r.texto) reemplazar(r.texto); else decir(() => t('noFormato'));
};
$('reponer').onclick = () => { for (const r of rutas()) editados.delete(r); abrir(prog.id); ejecutar(); };
async function copiar(b, s) {
  try { await navigator.clipboard.writeText(s); } catch { return false; }
  if (!b.dataset.antes) { b.dataset.antes = b.innerHTML; b.textContent = t('copiado'); setTimeout(() => { b.innerHTML = b.dataset.antes; delete b.dataset.antes; }, 1500); }
  return true;
}
const pasar = async (b, f) => new Uint8Array(await new Response(new Blob([b]).stream().pipeThrough(f)).arrayBuffer());
$('compartir').onclick = async (e) => {
  const b = e.currentTarget, x = await pasar(new TextEncoder().encode(fuentes[prog.ruta]), new CompressionStream('deflate-raw'));
  const s = btoa(Array.from(x, (c) => String.fromCharCode(c)).join('')).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
  const h = fuentes[prog.ruta] === paquete.textos[prog.ruta] ? `#p=${prog.id}` : `#p=${prog.id}&c=${s}`;
  history.replaceState(null, '', h);
  if (!(await copiar(b, location.href))) decir(() => t('noEnlace'));
};
for (const b of document.querySelectorAll('[data-copiar]')) b.onclick = () => copiar(b, b.previousElementSibling.textContent);
for (const b of document.querySelectorAll('[data-abrir]')) b.onclick = () => { abrir(b.dataset.abrir); ejecutar(); $('play').scrollIntoView(); };
$('idioma').onclick = () => {
  const l = es() ? 'en' : 'es';
  document.documentElement.lang = document.documentElement.dataset.l = l;
  try { localStorage.idioma = l; } catch {}
  rotulos();
  barras();
  if (prog && !obrero) revisar();
};

// ---------------------------------------------------------------- lo demás de la página
for (const x of document.querySelectorAll('[data-duna]')) x.innerHTML = pintar(x.textContent);
function barras() {   // de README.md: segundos, el mejor de 3
  const datos = [['Mandelbrot', 0.016, 0.095, 0.094, 0.094, 0.095], [es() ? 'Primos' : 'Primes', 0.060, 0.211, 0.211, 0.212, 0.348], ['Collatz', 0.023, 0.125, 0.123, 0.119, 0.182]];
  const filas = [['Duna', 'd2'], [es() ? '1 hilo' : '1 thread', 'd1'], ['C', ''], ['Rust', ''], ['Go', '']];
  $('barras').innerHTML = datos.map(([n, ...v]) => `<div><h3>${n}</h3>${v.map((x, i) => `<div class="fila ${filas[i][1]}">${filas[i][0]}<div style="--w:${(x / Math.max(...v) * 72).toFixed(1)}%">${es() ? x.toFixed(3).replace('.', ',') : x.toFixed(3)}</div></div>`).join('')}</div>`).join('');
}
barras();

async function bajar(u) {
  const r = await fetch(u);
  if (!r.ok) throw new Error(u + ': ' + r.status);
  return r.arrayBuffer();
}
async function delEnlace() {
  const q = new URLSearchParams(location.hash.slice(1)), id = q.get('p'), c = q.get('c');
  if (!c) return [id];
  try { return [id, new TextDecoder().decode(await pasar(Uint8Array.from(atob(c.replace(/-/g, '+').replace(/_/g, '/')), (x) => x.charCodeAt(0)), new DecompressionStream('deflate-raw')))]; } catch { return [id]; }
}

decir(() => t('bajando'));
boton();
$('correr').disabled = true;
try {
  const [j, c, r] = await Promise.all(['archivos.json', 'dunac.wasm', 'duna_rt.wasm'].map(bajar));
  paquete = JSON.parse(new TextDecoder().decode(j));
  const [mc, mr] = await Promise.all([WebAssembly.compile(c), WebAssembly.compile(r)]);
  paquete.runtime = mr;
  compilador = new Worker('compilador.js', { type: 'module' });
  compilador.onmessage = ({ data: m }) => { pedidos.get(m.id)?.(m); pedidos.delete(m.id); };
  compilador.postMessage({ tipo: 'preparar', modulo: mc, textos: paquete.textos });
  $('correr').disabled = false;
  const [id, codigo] = await delEnlace();
  abrir(id, codigo);
  // Un programa que llegó en un enlace lo escribió otra persona: se corre cuando el
  // visitante quiera. Y sin movimiento para quien lo pidió así.
  if (codigo !== undefined || matchMedia('(prefers-reduced-motion: reduce)').matches) revisar(); else ejecutar();
} catch (e) {
  console.error(e);
  decir(() => t(e instanceof WebAssembly.CompileError ? 'viejo' : 'sinRed'));
}
