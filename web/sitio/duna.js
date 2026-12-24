// El compilador y el runtime de Duna en WebAssembly, sin nada de la página: lo usan el
// Worker del playground y las pruebas (web/probar.mjs).
import { traducir } from './ir2wasm.js';
import { wasi, Salir } from './wasi.js';

const dec = new TextDecoder();

export class Compilador {
  constructor(modulo, archivos) {
    this.archivos = archivos;
    this.modulo = modulo;
  }
  // Una instancia por uso: el compilador se apoya en variables globales.
  #usar(f, ruta, es) {
    const s = wasi({ archivos: this.archivos, env: { DUNA_LANG: es ? 'es' : 'en' }, escribir() {} });
    const x = new WebAssembly.Instance(this.modulo, { wasi_snapshot_preview1: s.funciones }).exports;
    s.conectar(x.memory);
    x._initialize();
    const b = new TextEncoder().encode(ruta + '\0'), p = x.malloc(b.length);
    new Uint8Array(x.memory.buffer).set(b, p);
    const r = x[f](p);
    return dec.decode(new Uint8Array(x.memory.buffer, r, x.largo()));
  }
  revisar(ruta, es) { return JSON.parse(this.#usar('revisar', ruta, es)); }
  compilar(ruta, es) { return this.#usar('compilar', ruta, es); }
  formatear(ruta, es) { return this.#usar('formatear', ruta, es); }
}

// Un programa listo para correr. op: { archivos, env, escribir(fd, bytes), leer(n),
// hayEntrada(), web: {abrir, cuadro...}, gl: {glClear...} }
export class Programa {
  constructor(modulo, ir, op) {
    const s = wasi(op);
    let simbolo;
    const texto = (p) => { const b = new Uint8Array(this.x.memory.buffer); let f = p; while (b[f]) f++; return dec.decode(b.slice(p, f)); };
    const web = { hay_entrada: () => +!!op.hayEntrada?.(), simbolo: (p) => simbolo(texto(p)), ...op.web };
    const falta = (m) => () => { throw new Error('no está en la página: ' + m); };
    const imp = { wasi_snapshot_preview1: s.funciones, web, gl: op.gl || {} };
    for (const { module: m, name } of WebAssembly.Module.imports(modulo)) imp[m][name] ??= falta(name);
    this.x = new WebAssembly.Instance(modulo, imp).exports;
    s.conectar(this.x.memory);
    this.x._initialize();
    const tabla = this.x.__indirect_function_table;
    const t = traducir(ir, (n) => (this.x.malloc(n + 16) + 15) & ~15, tabla.length);
    tabla.grow(t.enTabla);
    simbolo = t.simbolo;
    this.bytes = t.bytes;
    new WebAssembly.Instance(new WebAssembly.Module(t.bytes), { rt: this.x });
  }
  get memoria() { return this.x.memory; }
  // Corre init. Devuelve { espera } en milisegundos (-1: hasta que llegue entrada) si el
  // programa sigue, o { codigo } si terminó. paso(), lo mismo, después de esa espera.
  iniciar() { return this.#correr(() => (this.x.duna_web_iniciar() === -1 ? { espera: this.x.duna_web_espera() } : { codigo: 0 })); }
  paso() { return this.#correr(() => ({ espera: this.x.duna_web_paso() })); }
  #correr(f) {
    try { return f(); } catch (e) {
      if (e instanceof Salir) return { codigo: e.codigo };
      if (e instanceof RangeError) return { codigo: 101, pila: true };
      throw e;
    }
  }
}
