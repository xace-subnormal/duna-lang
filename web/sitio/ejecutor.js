// El Worker donde corre un programa. Se crea uno por ejecución: para detener el programa,
// aunque esté en un lazo sin fin, la página lo termina.
import { Programa } from './duna.js';
import { Archivos } from './wasi.js';
import { funcionesGL } from './gl.js';

const HZ = 44100, dec = [null, new TextDecoder(), new TextDecoder()];
let p, lienzo, ctx, gl, ventana = false, entrada = [], fin = false, pausa = false, debe = false, suena = false, pedido = false, enVuelo = 0, cuadro = 0, archivos, desdeRecarga = 0, falla = false, captura = false, puntero = null, salida = '', ultimo = 0;
let sonidoDesde = 0, enviados = 0, reloj = null, seguir;
const canal = new MessageChannel();
canal.port1.onmessage = () => paso();

function vaciar() {
  if (salida) postMessage({ tipo: 'salida', texto: salida });
  salida = '';
  ultimo = performance.now();
}
// Con dos cuadros sin mostrar todavía, el programa espera: si no, en un equipo lento se
// acumulan en la memoria de la GPU sin límite.
function mostrar() {
  enVuelo++;
  cuadro++;
  for (const [b, x] of botones) if (x.suelta && cuadro >= x.cuadro + 2) soltar(b);
  const b = lienzo.transferToImageBitmap();
  postMessage({ tipo: 'cuadro', b }, [b]);
}

// El programa mira los botones una vez por cuadro. Un toque de touchpad puede durar menos:
// se suelta recién cuando pasaron dos cuadros (o un momento, si no está dibujando).
const botones = new Map(), apretado = new Map();
function soltar(b) { clearTimeout(botones.get(b).suelta); botones.delete(b); if (!fin) p.x.duna_web_evento(3, b, 0, 0, 0); }
function boton(tipo, b, apretado) {
  const x = botones.get(b);
  if (apretado) {
    if (x?.suelta) soltar(b);
    botones.set(b, { cuadro });
    p.x.duna_web_evento(3, b, 1, 0, 0);
  } else if (x && !x.suelta) { if (cuadro >= x.cuadro + 2) soltar(b); else x.suelta = setTimeout(soltar, 500, b); }
}

const web = {
  abrir(t, n, w, h, esGpu, tam) {
    // La GPU dibuja a lo sumo a 960 de ancho, también en pantallas muy densas.
    const k = seguir.lugar, z = Math.min(k.w / w, k.h / h, Math.max(960 / w, 1)), aw = esGpu ? Math.round(w * z) : w, ah = esGpu ? Math.round(h * z) : h;
    lienzo = new OffscreenCanvas(aw, ah);
    if (esGpu) { gl = lienzo.getContext('webgl2', { alpha: false, antialias: true, depth: true }); if (!gl) return 0; }
    else ctx = lienzo.getContext('2d', { alpha: false });
    new Int32Array(p.memoria.buffer).set([aw, ah], tam >> 2);
    ventana = true;
    postMessage({ tipo: 'ventana', w, h, titulo: new TextDecoder().decode(new Uint8Array(p.memoria.buffer).slice(t, t + n)) });
    return 1;
  },
  cuadro(px, w, h) {  // 0xRRGGBB → los bytes R, G, B, A de un lienzo
    if (lienzo.width !== w || lienzo.height !== h) { lienzo.width = w; lienzo.height = h; }
    const im = web.im && web.im.width === w && web.im.height === h ? web.im : (web.im = ctx.createImageData(w, h));
    const de = new Uint32Array(p.memoria.buffer, px, w * h), a = new Uint32Array(im.data.buffer);
    for (let i = 0; i < a.length; i++) { const v = de[i]; a[i] = 0xff000000 | (v & 0xff) << 16 | v & 0xff00 | v >> 16 & 0xff; }
    ctx.putImageData(im, 0, 0);
    mostrar();
  },
  gl_mostrar: mostrar,
  cerrar() { ventana = false; },
  capturar(si) { captura = !!si; postMessage({ tipo: 'capturar', si: !!si }); },
  completa(si) { postMessage({ tipo: 'completa', si: !!si }); },
  sonido(m, n) {
    const b = new Float32Array(p.memoria.buffer, m, n * 2).slice();
    enviados += n;
    postMessage({ tipo: 'sonido', b }, [b.buffer]);
  },
};

// La página tiene siempre una décima de segundo de sonido por delante.
function sonar() {
  const t = performance.now() / 1000;
  if (!sonidoDesde || (t - sonidoDesde) * HZ > enviados + HZ / 4) { sonidoDesde = t; enviados = 0; }
  const n = Math.round((t - sonidoDesde + 0.1) * HZ) - enviados;
  if (n > 0) suena = !!p.x.duna_web_sonido(n);
}

function atender(r) {
  // Un error justo después de recargar: seguramente los datos de antes no son como los
  // espera el código nuevo (otro tamaño, por ejemplo). Se empieza de cero.
  if (desdeRecarga && (falla || (r.codigo && recien()))) { fin = true; return postMessage({ tipo: 'decero' }); }
  if (desdeRecarga && !recien()) { desdeRecarga = 0; if (!captura) postMessage({ tipo: 'capturar', si: false }); }
  if (r.codigo !== undefined) {
    fin = true;
    vaciar();
    return postMessage({ tipo: 'fin', codigo: r.codigo, pila: r.pila });
  }
  sonar();
  if (performance.now() - ultimo > 30 || r.espera !== 0) vaciar();
  // Aunque el programa no espere nada, el sonido pide seguir despertándose.
  const ms = suena && (r.espera < 0 || r.espera > 40) ? 40 : r.espera;
  pedido = ms === 0;
  if (ms === 0) canal.port2.postMessage(0);
  else reloj = ms > 0 ? setTimeout(paso, ms) : null;
}
function correr(f) { try { atender(f()); } catch (e) { if (recien()) { fin = true; return postMessage({ tipo: 'decero' }); } fin = true; vaciar(); postMessage({ tipo: 'fin', codigo: -1, error: String(e.stack || e) }); } }
function paso() { reloj = null; if (pausa || enVuelo >= 2) debe = true; else if (!fin) correr(() => p.paso()); }

onmessage = ({ data: m }) => {
  if (m.tipo === 'evento') {
    const [t, a, b, x, y] = m.e;
    if (t === 0 || (t === 3 && b)) apretado.set(t + ' ' + a, m.e);
    else if (t === 1 || t === 3) apretado.delete((t === 1 ? 0 : 3) + ' ' + a);
    else if (t === 2) puntero = [2, 0, 0, x, y];
    if (ventana && !fin) (m.e[0] === 3 ? boton : p.x.duna_web_evento)(...m.e);
    return;
  }
  if (m.tipo === 'pausa') {  // la página no se ve: el programa no avanza ni gasta batería
    pausa = m.si;
    if (!pausa && debe) { debe = false; paso(); }
    return;
  }
  if (m.tipo === 'visto') {
    enVuelo--;
    if (!pausa && debe) { debe = false; paso(); }
    return;
  }
  if (m.tipo === 'entrada') {
    entrada.push(...m.b);
    if (m.cerrar) entrada.cerrada = true;
    // Con un paso ya pedido (espera 0) la lee ese; si no, se despierta ahora.
    if (fin || !p || pedido) return;
    clearTimeout(reloj);
    paso();
    return;
  }
  if (m.tipo === 'recargar') return recargar(m);
  seguir = m;
  archivos = new Archivos(m.textos);
  for (const r in m.archivos) archivos.poner(r, m.archivos[r]);
  archivos.dirs.add('/tmp').add('/vivo');
  correr(() => { p = crear(m.ir); return p.iniciar(); });
};

function crear(ir) {
  const n = new Programa(seguir.modulo, ir, {
    archivos,
    env: { DUNA_LANG: seguir.es ? 'es' : 'en', DUNA_THREADS: '1', DUNA_LIVE: '/vivo', DUNA_PROGRAM_DIR: seguir.ruta.slice(0, seguir.ruta.lastIndexOf('/')) },
    escribir(fd, b) {
      if (fd === 2 && recien()) falla = true;
      salida += dec[fd].decode(b, { stream: true });
      if (salida.length > 20000) vaciar();
    },
    hayEntrada: () => entrada.length > 0 || entrada.cerrada,
    leer: (k) => new Uint8Array(entrada.splice(0, k)),
    web,
    gl: funcionesGL(() => gl, () => n.memoria),
  });
  postMessage({ tipo: 'listo', bytes: n.bytes.length });
  return n;
}

// La recarga en caliente, como dunac run --live: entre dos oleadas, el programa guarda sus
// arenas en /vivo; el nuevo corre su init y las toma de ahí.
const recien = () => desdeRecarga && performance.now() - desdeRecarga < 1000;
function recargar(m) {
  if (fin || !p) return;
  for (const r of [...archivos.f.keys()]) if (r.startsWith('/vivo/')) archivos.f.delete(r);
  let nuevo;
  const viejo = gl;
  try {
    p.x.duna_web_guardar();
    for (const r in m.archivos) archivos.poner(r, m.archivos[r]);
    nuevo = crear(m.ir);
  } catch (e) { return postMessage({ tipo: 'norecarga', error: String(e) }); }
  clearTimeout(reloj);
  reloj = null;
  debe = ventana = captura = false;
  gl = ctx = null;
  p = nuevo;
  desdeRecarga = performance.now();
  correr(() => {
    const r = p.iniciar();
    // Lo que estaba apretado sigue apretado.
    if (ventana) { for (const e of apretado.values()) p.x.duna_web_evento(...e); if (puntero) p.x.duna_web_evento(...puntero); }
    return r;
  });
  viejo?.getExtension('WEBGL_lose_context')?.loseContext();   // la memoria de la GPU, ahora
  if (!fin) postMessage({ tipo: 'recargado' });
}
