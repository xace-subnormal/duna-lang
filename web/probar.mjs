// Prueba el playground sin navegador: compila y corre programas con los .wasm de
// build/web/sitio, y compara lo que escriben con lo que espera la suite de dunac.
//   node web/probar.mjs [parte del nombre]
//   node web/probar.mjs --ver programa.duna
import fs from 'node:fs';
import path from 'node:path';
import { Archivos } from './sitio/wasi.js';
import { Compilador, Programa } from './sitio/duna.js';

const raiz = path.resolve(import.meta.dirname, '..'), sitio = raiz + '/build/web/sitio/';
const { textos } = JSON.parse(fs.readFileSync(sitio + 'archivos.json'));
const modC = new WebAssembly.Module(fs.readFileSync(sitio + 'dunac.wasm'));
const modR = new WebAssembly.Module(fs.readFileSync(sitio + 'duna_rt.wasm'));

export async function correr(archivo, { entrada = '', es = false, limite = 20000 } = {}) {
  const dir = path.dirname(archivo), a = new Archivos(textos);
  // El proyecto es la raíz del sistema de archivos, así valen las rutas de las pruebas.
  const nivel = (d) => {
    for (const x of fs.readdirSync(d, { withFileTypes: true }))
      if (x.isDirectory()) nivel(d + '/' + x.name);
      else a.poner((d + '/' + x.name).slice(raiz.length), new Uint8Array(fs.readFileSync(d + '/' + x.name)));
  };
  nivel(dir);
  for (const d of ['packages', 'examples', 'tests/png']) nivel(raiz + '/' + d);
  a.dirs.add('/build');
  a.dirs.add('/tmp');
  const fuente = fs.readFileSync(archivo, 'utf8'), env = Object.fromEntries([...fuente.matchAll(/^\/\/ entorno: (.*)$/gm)].flatMap((m) => m[1].split(' ').map((x) => x.split('='))));
  const ruta = archivo.slice(raiz.length), c = new Compilador(modC, a);
  const ir = c.compilar(ruta, es);
  if (!ir) return { errores: c.revisar(ruta, es) };
  let sal = '', err = '', resto = new TextEncoder().encode(entrada);
  const dec = [new TextDecoder(), new TextDecoder()];
  const p = new Programa(modR, ir, {
    archivos: a, env: { DUNA_LANG: es ? 'es' : 'en', DUNA_THREADS: '1', DUNA_PROGRAM_DIR: path.dirname(ruta), ...env },
    escribir(fd, b) { const t = dec[fd - 1].decode(b, { stream: true }); if (fd === 1) sal += t; else err += t; },
    hayEntrada: () => true,
    leer(n) { const r = resto.subarray(0, n); resto = resto.subarray(n); return r; },
  });
  const t0 = performance.now();
  let r = p.iniciar();
  while (r.codigo === undefined) {
    if (performance.now() - t0 > limite) return { sal, err, codigo: 'tiempo' };
    if (r.espera > 0) await new Promise((f) => setTimeout(f, r.espera));
    r = p.paso();
  }
  return { sal, err, ...r, ms: performance.now() - t0 };
}

if (process.argv[2] === '--ver') {
  const r = await correr(path.resolve(process.argv[3]), { limite: 60000 });
  if (r.errores) console.log(r.errores); else { process.stdout.write(r.sal); process.stderr.write(r.err); console.error('código', r.codigo, Math.round(r.ms) + ' ms'); }
} else {
  const casos = [];
  const agregar = (d, sal, es) => {
    for (const f of fs.readdirSync(raiz + '/' + d)) {
      const s = sal(f);
      if (f.endsWith('.duna') && fs.existsSync(raiz + '/' + s)) casos.push({ f: `${d}/${f}`, s, es });
    }
  };
  agregar('examples', (f) => 'tests/salidas/' + f.replace('.duna', '.txt'), false);
  for (const [d, es] of [['soluciones', 1], ['ejemplos', 1], ['proyecto', 1], ['en/solutions', 0], ['en/examples', 0], ['en/project', 0]])
    agregar('tutorial/' + d, (f) => `tutorial/${d}/${f.replace('.duna', '.txt')}`, !!es);
  for (const d of ['tests/programas', 'tests/lib', 'tests/engine']) agregar(d, (f) => `${d}/${f.replace('.duna', '.txt')}`, false);
  let bien = 0, mal = 0;
  // Lo que en una página no puede andar igual: funciones de C (extern fn), exec, la
  // red, los argumentos y el signo de un NaN, que WebAssembly no define.
  const fuera = /exec|extern|punteros|unsafe_|ordenar|args|binario_propio|lineas/;
  const cola = casos.filter((c) => !fuera.test(c.f)).filter((c) => !process.argv[2] || c.f.includes(process.argv[2]));
  const probar = async (c) => {
    const base = raiz + '/' + c.f.replace('.duna', '');
    const ent = [base + '.entrada', base + '.input'].find((x) => fs.existsSync(x));
    let r;
    try { r = await correr(raiz + '/' + c.f, { es: c.es, entrada: ent ? fs.readFileSync(ent, 'utf8') : '' }); } catch (e) { r = { err: String(e.stack).slice(0, 600) }; }
    const espera = fs.readFileSync(raiz + '/' + c.s, 'utf8').trimEnd(), da = ((r.sal || '') + (r.err || '')).trimEnd();
    if (da === espera || da.split('\n').sort().join('\n') === espera.split('\n').sort().join('\n')) return null;
    const x = espera.split('\n'), y = da.split('\n'), i = x.findIndex((l, j) => l !== y[j]), k = i < 0 ? x.length : i;
    return `FALLA ${c.f} (código ${r.codigo})` + (r.errores ? JSON.stringify(r.errores).slice(0, 300) : `\n  espera: ${x[k]}\n  da:     ${y.slice(k, k + 4).join('\n          ')}`);
  };
  // Muchos esperan relojes: se corren varios a la vez. Como comparten un hilo, a uno que
  // mide el tiempo se le pueden atrasar los ticks: los que fallan se repiten solos.
  const otra = [];
  await Promise.all(Array.from({ length: 12 }, async () => {
    for (let c; (c = cola.shift());) if (await probar(c)) otra.push(c); else bien++;
  }));
  for (const c of otra) {
    const fallo = await probar(c);
    if (fallo) { mal++; console.log(fallo); } else { bien++; console.log(`${c.f}: bien al repetirla sola`); }
  }
  console.log(`${bien} bien, ${mal} mal`);
  process.exit(mal ? 1 : 0);
}
