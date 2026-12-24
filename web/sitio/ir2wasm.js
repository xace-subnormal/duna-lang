// Del LLVM IR en texto que genera el compilador de Duna a un módulo de WebAssembly.
//
// En el escritorio de esto se encarga LLVM, que comprimido pesa más de diez veces lo que
// pesa todo este playground. El IR de Duna usa una parte chica del lenguaje, y eso es lo
// que entiende este archivo. Las variables locales (alloca) que no escapan pasan a ser
// variables de WebAssembly; el resto de las optimizaciones las hace el navegador.
//
// - Un valor es una lista de hojas: { ptr, i64 } son dos valores sueltos. extractvalue e
//   insertvalue no generan código, solo eligen hojas.
// - i1, i8 e i16 viven en un i32, siempre extendidos con ceros.
// - El grafo de bloques se convierte en block/loop/if con el árbol de dominadores
//   (Ramsey, «Beyond Relooper», 2022).

const I32 = 0x7f, I64 = 0x7e, F32 = 0x7d, F64 = 0x7c;

// ---------------------------------------------------------------- bytes

const utf8 = new TextEncoder();
const f64buf = new DataView(new ArrayBuffer(8));

function uleb(o, n) {
  do {
    let b = n % 128;
    n = Math.floor(n / 128);
    o.push(n ? b | 128 : b);
  } while (n);
}
function sleb(o, v) {
  v = BigInt(v);
  for (;;) {
    const b = Number(v & 127n);
    v >>= 7n;
    if ((v === 0n && !(b & 64)) || (v === -1n && b & 64)) return void o.push(b);
    o.push(b | 128);
  }
}
function extender(o, xs) { for (let i = 0; i < xs.length; i++) o.push(xs[i]); }
function nombre(o, s) { const b = utf8.encode(s); uleb(o, b.length); extender(o, b); }
function seccion(o, id, cuerpo) { o.push(id); uleb(o, cuerpo.length); extender(o, cuerpo); }

// ---------------------------------------------------------------- tipos

const alinear = (n, a) => Math.ceil(n / a) * a;
const escalar = (k, wasm, tam, bits) => ({ k, wasm, tam, al: tam, bits, hojas: null });
const T = {
  void: { k: 'void', tam: 0, al: 1, hojas: [] },
  ptr: escalar('ptr', I32, 4, 32), double: escalar('double', F64, 8, 64), float: escalar('float', F32, 4, 32),
  i1: escalar('i', I32, 1, 1), i8: escalar('i', I32, 1, 8), i16: escalar('i', I32, 2, 16),
  i32: escalar('i', I32, 4, 32), i64: escalar('i', I64, 8, 64),
};
// Las hojas de un tipo: sus escalares, con su posición en memoria.
function hojas(t) {
  if (t.hojas) return t.hojas;
  if (t.k === 'struct') return (t.hojas = t.campos.flatMap((c, i) => hojas(c).map((h) => ({ t: h.t, pos: h.pos + t.pos[i] }))));
  if (t.k === 'array') {
    const h = [];
    for (let i = 0; i < t.n; i++) for (const x of hojas(t.el)) h.push({ t: x.t, pos: x.pos + i * t.el.tam });
    return (t.hojas = h);
  }
  return (t.hojas = [{ t, pos: 0 }]);
}
function struct(campos) {
  let tam = 0, al = 1;
  const pos = campos.map((c) => { const p = alinear(tam, c.al); tam = p + c.tam; al = Math.max(al, c.al); return p; });
  return { k: 'struct', campos, pos, tam: alinear(tam, al), al, hojas: null };
}
const array = (n, el) => ({ k: 'array', n, el, tam: n * el.tam, al: el.al, hojas: null });

// ---------------------------------------------------------------- lectura

const RE = /\s+|;[^\n]*|c"[^"]*"|[%@](?:"[^"]*"|[-\w.$]+)|"[^"]*"|0x[0-9A-Fa-f]+|-?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?|\.\.\.|[A-Za-z_][\w.]*|[^\s\w]/y;

function fichas(s) {
  const r = [];
  RE.lastIndex = 0;
  while (RE.lastIndex < s.length) {
    const m = RE.exec(s);
    if (!m) throw new Error('IR: ' + s);
    const c = m[0].charCodeAt(0);
    if (c > 32 && c !== 59) r.push(m[0]);  // ni espacios ni comentarios
  }
  return r;
}
const limpio = (n) => (n[1] === '"' ? n[0] + n.slice(2, -1) : n);  // %"x" y %x son lo mismo

class Lector {
  constructor(m, linea) { this.m = m; this.f = fichas(linea); this.i = 0; this.linea = linea; }
  get fin() { return this.i >= this.f.length; }
  ver() { return this.f[this.i]; }
  sig() { return this.f[this.i++]; }
  si(x) { if (this.f[this.i] !== x) return false; this.i++; return true; }
  pide(x) { if (!this.si(x)) throw new Error(`IR: esperaba ${x} y hay ${this.ver()}: ${this.linea}`); }
  tipo() {
    const x = this.sig();
    if (x === '{') {
      const c = [];
      if (!this.si('}')) { do c.push(this.tipo()); while (this.si(',')); this.pide('}'); }
      return struct(c);
    }
    if (x === '[') { const n = +this.sig(); this.pide('x'); const el = this.tipo(); this.pide(']'); return array(n, el); }
    if (x[0] === '%') {
      const t = this.m.tipos.get(limpio(x));
      if (!t) throw new Error('IR: tipo desconocido ' + x);
      return t.k ? t : this.m.definir(limpio(x));
    }
    const t = T[x];
    if (!t) throw new Error(`IR: tipo ${x}: ${this.linea}`);
    return t;
  }
  // Un valor de tipo t, como lista de hojas: { l: variable }, { c: constante, w: tipo } o { v: '%nombre' }
  valor(t) {
    const x = this.sig();
    if (x[0] === '%') return { ref: limpio(x), t };
    if (x[0] === '@') return [{ c: this.m.direccion(limpio(x)), w: I32 }];
    if (x === 'zeroinitializer' || x === 'null' || x === 'poison' || x === 'undef' || x === 'none')
      return hojas(t).map((h) => ({ c: h.t.wasm === I64 ? 0n : 0, w: h.t.wasm }));
    if (x === 'true' || x === 'false') return [{ c: +(x === 'true'), w: I32 }];
    if (x === '{' || x === '[') {
      const r = [], fin = x === '{' ? '}' : ']';
      if (!this.si(fin)) { do r.push(...this.valor(this.tipo())); while (this.si(',')); this.pide(fin); }
      return r;
    }
    if (x[0] === 'c' && x[1] === '"') return textoIR(x.slice(2, -1)).map((b) => ({ c: b, w: I32 }));
    if (x === 'getelementptr') {
      this.si('inbounds');
      this.pide('(');
      const base = this.tipo();
      this.pide(',');
      let p = this.valor(this.tipo())[0].c, idx = [];
      while (this.si(',')) idx.push(Number(this.valor(this.tipo())[0].c));
      this.pide(')');
      const [d, resto] = pasos(base, idx);
      return [{ c: p + d + resto.reduce((a, r) => a + r.tam * r.i, 0), w: I32 }];
    }
    if (x === 'ptrtoint' || x === 'inttoptr') {
      this.pide('(');
      const v = this.valor(this.tipo())[0].c;
      this.pide('to');
      const a = this.tipo();
      this.pide(')');
      return [{ c: a.wasm === I64 ? BigInt(v) : Number(v), w: a.wasm }];
    }
    if (t.k === 'double' || t.k === 'float') {
      if (x.startsWith('0x')) { f64buf.setBigUint64(0, BigInt(x)); return [{ c: f64buf.getFloat64(0), w: t.wasm }]; }
      return [{ c: Number(x), w: t.wasm }];
    }
    if (t.k === 'i') {
      if (t.bits === 64) return [{ c: BigInt.asIntN(64, BigInt(x)), w: I64 }];
      const n = Number(x);
      return [{ c: t.bits === 32 ? n | 0 : n & ((1 << t.bits) - 1), w: I32 }];
    }
    throw new Error(`IR: valor ${x}: ${this.linea}`);
  }
  // Los atributos que pueden ir junto a un tipo: zeroext, noundef, align 8...
  atributos() {
    for (;;) {
      const x = this.ver();
      if (x === 'align' || x === 'dereferenceable') { this.sig(); if (this.si('(')) while (!this.si(')')) this.sig(); else this.sig(); }
      else if (/^(zeroext|signext|noundef|noalias|nonnull|nocapture|readonly|readnone|writeonly|inreg|returned|immarg|captures)$/.test(x)) {
        this.sig();
        if (x === 'captures' && this.si('(')) while (!this.si(')')) this.sig();
      } else return;
    }
  }
}

function textoIR(s) {
  const r = [], b = utf8.encode(s);
  for (let i = 0; i < b.length; i++)
    if (b[i] === 92) { r.push(parseInt(String.fromCharCode(b[i + 1], b[i + 2]), 16)); i += 2; } else r.push(b[i]);
  return r;
}

// getelementptr con índices constantes: la distancia, y lo que queda por sumar.
function pasos(t, idx) {
  let d = 0;
  const resto = [];
  idx.forEach((i, k) => {
    if (k === 0) resto.push({ tam: t.tam, i });
    else if (t.k === 'struct') { d += t.pos[i]; t = t.campos[i]; }
    else { resto.push({ tam: t.el.tam, i }); t = t.el; }
  });
  return [d, resto];
}

// ---------------------------------------------------------------- módulo

class Modulo {
  constructor(ir, reservar, tabla) {
    this.tipos = new Map();
    this.fns = new Map();      // las definidas: { nombre, ret, params, lineas }
    this.decl = new Map();     // las del runtime y las intrínsecas
    this.globales = new Map(); // nombre → dirección
    this.firmas = new Map();
    this.listaFirmas = [];
    this.importadas = [];
    this.enTabla = new Map();  // funciones cuya dirección se usa → posición en la tabla
    this.tabla = tabla;
    this.leer(ir, reservar);
  }

  definir(n) {
    const t = this.tipos.get(n), d = new Lector(this, t.texto).tipo();
    this.tipos.set(n, d);
    return d;
  }

  leer(ir, reservar) {
    const ls = ir.split('\n'), gs = [], fs = [];
    for (let i = 0; i < ls.length; i++) {
      const l = ls[i];
      if (l[0] === '%') {
        const k = l.indexOf(' = type ');
        this.tipos.set(limpio(l.slice(0, k)), { texto: l.slice(k + 8) });
      } else if (l[0] === '@') gs.push(l);
      else if (l.startsWith('define ')) {
        const cuerpo = [];
        while (ls[++i] !== '}') cuerpo.push(ls[i]);
        fs.push([l, cuerpo]);
      } else if (l.startsWith('declare ')) fs.push([l, null]);
    }
    for (const [l, cuerpo] of fs) {
      const f = this.cabecera(l);
      f.cuerpo = cuerpo;
      (cuerpo ? this.fns : this.decl).set(f.nombre, f);
    }
    // Primero dónde va cada dato, después su valor (que puede nombrar a los demás).
    let tam = 0;
    const datos = gs.map((l) => {
      const L = new Lector(this, l), n = limpio(L.sig());
      L.pide('=');
      while (!/^(global|constant)$/.test(L.sig()));
      const t = L.tipo();
      tam = alinear(tam, 16);
      const g = { n, t, L, pos: tam };
      tam += Math.max(t.tam, 1);
      return g;
    });
    const base = reservar(tam + 16);
    this.base = base;
    for (const g of datos) this.globales.set(g.n, base + g.pos);
    const mem = new Uint8Array(tam), v = new DataView(mem.buffer);
    for (const g of datos) {
      const hs = hojas(g.t);
      g.L.valor(g.t).forEach((x, i) => {
        const p = g.pos + hs[i].pos, h = hs[i].t;
        if (h.wasm === I64) v.setBigInt64(p, x.c, true);
        else if (h.wasm === F64) v.setFloat64(p, x.c, true);
        else if (h.wasm === F32) v.setFloat32(p, x.c, true);
        else if (h.tam === 4) v.setInt32(p, x.c, true);
        else if (h.tam === 2) v.setInt16(p, x.c, true);
        else v.setUint8(p, x.c);
      });
    }
    this.datos = mem;
  }

  cabecera(l) {
    const L = new Lector(this, l);
    L.sig();
    while (/^(internal|private|dso_local|noalias|fastcc)$/.test(L.ver())) L.sig();
    L.atributos();
    const ret = L.tipo(), nom = limpio(L.sig()), params = [];
    L.pide('(');
    if (!L.si(')')) {
      do {
        const t = L.tipo();
        L.atributos();
        params.push({ t, n: L.ver()[0] === '%' ? limpio(L.sig()) : null });
        L.atributos();
      } while (L.si(','));
    }
    return { nombre: nom, ret, params, firma: this.firma(params.map((p) => p.t), ret) };
  }

  firma(ps, ret) {
    const p = ps.flatMap((t) => hojas(t).map((h) => h.t.wasm)), r = hojas(ret).map((h) => h.t.wasm);
    const k = p.join() + ':' + r.join();
    if (!this.firmas.has(k)) { this.firmas.set(k, this.listaFirmas.length); this.listaFirmas.push([p, r]); }
    return this.firmas.get(k);
  }

  direccion(n) {
    if (this.globales.has(n)) return this.globales.get(n);
    if (!this.fns.has(n) && !this.decl.has(n)) throw new Error('IR: no existe ' + n);
    if (!this.enTabla.has(n)) this.enTabla.set(n, this.tabla + this.enTabla.size);
    return this.enTabla.get(n);
  }

  // Una función de afuera: del runtime, o de la biblioteca matemática.
  importar(n, firma) {
    let f = this.importadas.find((x) => x.n === n);
    if (!f) this.importadas.push((f = { n, firma, i: this.importadas.length }));
    return f.i;
  }

  // Compila y devuelve los bytes del módulo.
  compilar() {
    // Las importadas llevan los primeros números, así que hay que conocerlas antes: se
    // compila guardando los call con su nombre, y se numeran al final.
    const cuerpos = [];
    for (const f of this.fns.values()) cuerpos.push(new Funcion(this, f).compilar());
    for (const n of this.enTabla.keys()) if (!this.fns.has(n)) this.importar(n.slice(1), this.decl.get(n).firma);
    const n0 = this.importadas.length, num = new Map();
    let k = n0;
    for (const n of this.fns.keys()) num.set(n, k++);
    const deNombre = (n) => num.get(n) ?? this.importadas.find((x) => '@' + x.n === n).i;

    const o = [0, 0x61, 0x73, 0x6d, 1, 0, 0, 0];
    let s = [];
    uleb(s, this.listaFirmas.length);
    for (const [p, r] of this.listaFirmas) { s.push(0x60); uleb(s, p.length); s.push(...p); uleb(s, r.length); s.push(...r); }
    seccion(o, 1, s);
    s = [];
    uleb(s, n0 + 3);
    for (const f of this.importadas) { nombre(s, 'rt'); nombre(s, f.n); s.push(0); uleb(s, f.firma); }
    nombre(s, 'rt'); nombre(s, 'memory'); s.push(2, 0, 0);
    nombre(s, 'rt'); nombre(s, '__indirect_function_table'); s.push(1, 0x70, 0, 0);
    nombre(s, 'rt'); nombre(s, '__stack_pointer'); s.push(3, I32, 1);
    seccion(o, 2, s);
    s = [];
    uleb(s, this.fns.size);
    for (const f of this.fns.values()) uleb(s, f.firma);
    seccion(o, 3, s);
    if (this.enTabla.size) {
      s = [1, 0, 0x41];
      sleb(s, this.tabla);
      s.push(0x0b);
      uleb(s, this.enTabla.size);
      for (const n of this.enTabla.keys()) uleb(s, deNombre(n));
      seccion(o, 9, s);
    }
    s = [];
    uleb(s, cuerpos.length);
    for (const c of cuerpos) {
      const b = [...c.locales];
      for (const x of c.codigo) if (typeof x === 'number') b.push(x); else uleb(b, deNombre(x));
      uleb(s, b.length);
      extender(s, b);
    }
    seccion(o, 10, s);
    s = [1, 0, 0x41];
    sleb(s, this.base);
    s.push(0x0b);
    uleb(s, this.datos.length);
    extender(s, this.datos);
    seccion(o, 11, s);
    // Los nombres de las funciones, para leer un error en la consola del navegador.
    s = [];
    nombre(s, 'name');
    const ns = [];
    uleb(ns, this.fns.size);
    for (const [n, i] of num) { uleb(ns, i); nombre(ns, n.slice(1)); }
    s.push(1);
    uleb(s, ns.length);
    extender(s, ns);
    seccion(o, 0, s);
    return new Uint8Array(o);
  }
}

// ---------------------------------------------------------------- funciones

const CARGA = { 1: 0x2d, 8: 0x2d, 16: 0x2f, 32: 0x28 }, GUARDA = { 1: 0x3a, 8: 0x3a, 16: 0x3b, 32: 0x36 };
const ENTEROS = { add: [0x6a, 0x7c], sub: [0x6b, 0x7d], mul: [0x6c, 0x7e], sdiv: [0x6d, 0x7f], udiv: [0x6e, 0x80], srem: [0x6f, 0x81],
  urem: [0x70, 0x82], and: [0x71, 0x83], or: [0x72, 0x84], xor: [0x73, 0x85], shl: [0x74, 0x86], ashr: [0x75, 0x87], lshr: [0x76, 0x88] };
const REALES = { fadd: [0x92, 0xa0], fsub: [0x93, 0xa1], fmul: [0x94, 0xa2], fdiv: [0x95, 0xa3] };
const COMPARA = { eq: [0x46, 0x51], ne: [0x47, 0x52], slt: [0x48, 0x53], ult: [0x49, 0x54], sgt: [0x4a, 0x55], ugt: [0x4b, 0x56],
  sle: [0x4c, 0x57], ule: [0x4d, 0x58], sge: [0x4e, 0x59], uge: [0x4f, 0x5a] };
// [f32, f64, negado]: una comparación «unordered» es la contraria «ordered», negada.
const COMPARA_F = { oeq: [0x5b, 0x61], une: [0x5c, 0x62], olt: [0x5d, 0x63], ogt: [0x5e, 0x64], ole: [0x5f, 0x65], oge: [0x60, 0x66],
  uge: [0x5d, 0x63, 1], ule: [0x5e, 0x64, 1], ugt: [0x5f, 0x65, 1], ult: [0x60, 0x66, 1] };
const DIRECTAS = { fabs: [0x8b, 0x99], ceil: [0x8d, 0x9b], floor: [0x8e, 0x9c], trunc: [0x8f, 0x9d], sqrt: [0x91, 0x9f],
  rint: [0x90, 0x9e], nearbyint: [0x90, 0x9e], roundeven: [0x90, 0x9e] };

class Funcion {
  constructor(m, f) {
    this.m = m;
    this.f = f;
    this.c = [];
    this.vars = [];             // los tipos de las variables que no son parámetros
    this.val = new Map();       // %nombre → hojas
    this.locales = new Map();   // alloca que es una variable: %nombre → { t, ls }
    this.nparams = 0;
    this.marco = 0;
    for (const p of f.params) this.val.set(p.n, hojas(p.t).map((h) => ({ l: this.nparams++, w: h.t.wasm })));
  }

  nueva(w) { this.vars.push(w); return this.nparams + this.vars.length - 1; }
  nuevas(t) { return hojas(t).map((h) => ({ l: this.nueva(h.t.wasm), w: h.t.wasm })); }

  compilar() {
    this.bloques();
    this.alojar();
    this.dominadores();
    // Los phi existen antes que las ramas que les escriben.
    for (const b of this.orden) for (const p of b.phis) this.val.set(p.n, this.nuevas(p.t));
    const cuerpo = this.c;
    this.arbol(this.orden[0], []);
    cuerpo.push(0x00, 0x0b);
    const pre = [];
    if (this.marco) {
      pre.push(0x23, 0, 0x41);
      sleb(pre, this.marco);
      pre.push(0x6b, 0x22);
      uleb(pre, this.sp);
      pre.push(0x24, 0);
    }
    const ls = [], grupos = [];
    for (const w of this.vars) if (grupos.length && grupos[grupos.length - 1][1] === w) grupos[grupos.length - 1][0]++; else grupos.push([1, w]);
    uleb(ls, grupos.length);
    for (const [n, w] of grupos) { uleb(ls, n); ls.push(w); }
    return { locales: ls, codigo: pre.concat(cuerpo) };
  }

  // Parte el cuerpo en bloques y lee los phi y los saltos.
  bloques() {
    this.porNombre = new Map();
    let b = null;
    const abrir = (n) => { b = { n, ls: [], phis: [], sig: [], pred: [] }; this.porNombre.set(n, b); };
    for (const l of this.f.cuerpo) {
      if (!l || l[0] === ';') continue;
      if (l[0] !== ' ') { abrir('%' + l.slice(0, l.lastIndexOf(':')).replace(/^"|"$/g, '')); continue; }
      if (!b) abrir('%entrada');
      if (b.fin) continue;
      const L = new Lector(this.m, l);
      if (L.fin) continue;
      let n = null;
      if (L.ver()[0] === '%') { n = limpio(L.sig()); L.pide('='); }
      const op = L.sig();
      if (op === 'phi') {
        const t = L.tipo(), de = [];
        do { L.pide('['); const v = L.valor(t); L.pide(','); de.push([limpio(L.sig()), v]); L.pide(']'); } while (L.si(','));
        b.phis.push({ n, t, de });
      } else if (op === 'br') {
        if (L.ver() === 'label') { L.sig(); b.fin = { op: 'br' }; b.sig = [limpio(L.sig())]; }
        else {
          const c = L.valor(L.tipo());
          L.pide(','); L.pide('label');
          const x = limpio(L.sig());
          L.pide(','); L.pide('label');
          const y = limpio(L.sig());
          b.fin = x === y ? { op: 'br' } : { op: 'if', c };
          b.sig = x === y ? [x] : [x, y];
        }
      } else if (op === 'switch') {
        const t = L.tipo(), v = L.valor(t);
        L.pide(','); L.pide('label');
        const resto = limpio(L.sig()), casos = [];
        L.pide('[');
        while (!L.si(']')) { L.tipo(); const c = L.valor(t); L.pide(','); L.pide('label'); casos.push([c, limpio(L.sig())]); }
        b.fin = { op: 'switch', t, v, casos, resto };
        b.sig = [...new Set([...casos.map((c) => c[1]), resto])];
      } else if (op === 'ret') {
        const t = L.tipo();
        b.fin = { op, v: t.k === 'void' ? [] : L.valor(t) };
      } else if (op === 'unreachable') b.fin = { op };
      else b.ls.push({ n, op, L });
    }
  }

  // Cada alloca es una variable si solo se lee y escribe entera, con su mismo tipo; si no,
  // ocupa un lugar fijo en la pila de la función.
  alojar() {
    const al = new Map();
    for (const b of this.porNombre.values())
      for (const x of b.ls) if (x.op === 'alloca') {
        const t = x.L.tipo();
        let n = 1;
        if (x.L.si(',') && x.L.ver() !== 'align') { x.L.tipo(); n = Number(x.L.valor(T.i64)[0].c); }
        al.set(x.n, { t, n, ok: n === 1 && hojas(t).length <= 64 });
      }
    if (!al.size) return;
    const escapa = (f) => { if (f[0] === '%') { const a = al.get(limpio(f)); if (a) a.ok = false; } };
    for (const b of this.porNombre.values()) {
      for (const x of b.ls) {
        if (x.op === 'alloca') continue;
        const f = x.L.f;
        let desde = x.L.i;
        if ((x.op === 'load' || x.op === 'store') && f[desde] !== 'atomic') {
          // load T, ptr %p     store T v, ptr %p
          const L = x.L, i = L.i, t = L.tipo();
          if (x.op === 'store') { const j = L.i; L.valor(t); for (let k = j; k < L.i; k++) escapa(f[k]); }
          L.pide(','); L.pide('ptr');
          if (L.ver()[0] === '%') { const a = al.get(limpio(L.ver())); if (a && !this.mismo(a.t, t)) a.ok = false; }
          L.i = i;
          continue;
        }
        for (; desde < f.length; desde++) escapa(f[desde]);
      }
      const v = b.fin && (b.fin.v || b.fin.c);
      if (v && v.ref) escapa(v.ref);
      else if (v) for (const h of v) if (h.ref) escapa(h.ref);
      for (const p of b.phis) for (const [, x] of p.de) if (x.ref) escapa(x.ref);
    }
    for (const [n, a] of al) {
      if (a.ok) { this.locales.set(n, this.nuevas(a.t)); continue; }
      this.marco = alinear(this.marco, Math.max(a.t.al, 8));
      a.pos = this.marco;
      this.marco += a.t.tam * a.n;
    }
    this.marco = alinear(this.marco, 16);
    this.enPila = al;
    if (this.marco) this.sp = this.nueva(I32);
  }
  mismo(a, b) {
    if (a === b) return true;
    const x = hojas(a), y = hojas(b);
    return x.length === y.length && x.every((h, i) => h.t === y[i].t && h.pos === y[i].pos);
  }

  // El orden de los bloques, sus predecesores y el árbol de dominadores (Cooper y otros).
  dominadores() {
    const entrada = this.porNombre.values().next().value, vistos = new Set([entrada]), post = [], pila = [[entrada, 0]];
    for (const b of this.porNombre.values()) b.sig = b.sig.map((n) => this.porNombre.get(n));
    while (pila.length) {
      const x = pila[pila.length - 1];
      if (x[1] < x[0].sig.length) {
        const s = x[0].sig[x[1]++];
        if (!vistos.has(s)) { vistos.add(s); pila.push([s, 0]); }
      } else { post.push(x[0]); pila.pop(); }
    }
    const o = (this.orden = post.reverse());
    o.forEach((b, i) => { b.i = i; b.hijos = []; });
    for (const b of o) for (const s of b.sig) s.pred.push(b);
    entrada.dom = entrada;
    for (let cambio = true; cambio;) {
      cambio = false;
      for (const b of o) {
        if (b === entrada) continue;
        let d = null;
        for (let p of b.pred) {
          if (!p.dom) continue;
          if (!d) { d = p; continue; }
          while (p !== d) { while (p.i > d.i) p = p.dom; while (d.i > p.i) d = d.dom; }
        }
        if (b.dom !== d) { b.dom = d; cambio = true; }
      }
    }
    for (const b of o) {
      if (b !== entrada) b.dom.hijos.push(b);
      b.lazo = b.pred.some((p) => p.i >= b.i);
      b.une = b.pred.filter((p) => p.i < b.i).length > 1;
    }
  }

  // Un bloque y todo lo que domina. ctx es la lista de block/loop/if abiertos.
  arbol(b, ctx) {
    const unen = b.hijos.filter((h) => h.une).sort((x, y) => x.i - y.i);
    if (b.lazo) {
      this.c.push(0x03, 0x40);
      this.dentro(b, unen, [...ctx, { lazo: b }]);
      this.c.push(0x0b);
    } else this.dentro(b, unen, ctx);
  }
  dentro(b, unen, ctx) {
    if (!unen.length) return this.emitir(b, ctx);
    const ult = unen[unen.length - 1];
    this.c.push(0x02, 0x40);
    this.dentro(b, unen.slice(0, -1), [...ctx, { sigue: ult }]);
    this.c.push(0x0b);
    this.arbol(ult, ctx);
  }
  saltar(de, a, ctx) {
    // Los phi del destino se escriben todos a la vez: primero todos los valores.
    if (a.phis.length) {
      const ds = [];
      for (const p of a.phis) {
        const v = this.hojasDe(p.de.find((x) => x[0] === de.n)[1]), d = this.val.get(p.n);
        v.forEach((h, i) => { if (h.l !== d[i].l) { this.pon(h); ds.push(d[i].l); } });
      }
      while (ds.length) this.guarda(ds.pop());
    }
    const atras = a.i <= de.i;
    if (!atras && !a.une) return this.arbol(a, ctx);
    for (let k = ctx.length - 1; k >= 0; k--)
      if (ctx[k].lazo === a ? atras : ctx[k].sigue === a && !atras) { this.c.push(0x0c); return uleb(this.c, ctx.length - 1 - k); }
    throw new Error('IR: un salto que no se puede estructurar en ' + this.f.nombre);
  }

  emitir(b, ctx) {
    for (const x of b.ls) this.instruccion(x);
    const f = b.fin, c = this.c;
    if (!f) throw new Error('IR: bloque sin salto en ' + this.f.nombre);
    if (f.op === 'br') this.saltar(b, b.sig[0], ctx);
    else if (f.op === 'if') {
      this.pon(this.hojasDe(f.c)[0]);
      c.push(0x04, 0x40);
      const d = [...ctx, {}];
      this.saltar(b, b.sig[0], d);
      c.push(0x05);
      this.saltar(b, b.sig[1], d);
      c.push(0x0b);
    } else if (f.op === 'switch') {
      const v = this.hojasDe(f.v)[0];
      let d = ctx;
      for (const [k, dest] of f.casos) {
        this.pon(v);
        this.pon(k[0]);
        c.push(f.t.wasm === I64 ? 0x51 : 0x46, 0x04, 0x40);
        d = [...d, {}];
        this.saltar(b, this.porNombre.get(dest), d);
        c.push(0x05);
      }
      this.saltar(b, this.porNombre.get(f.resto), d);
      for (let i = 0; i < f.casos.length; i++) c.push(0x0b);
    } else if (f.op === 'ret') {
      for (const h of this.hojasDe(f.v)) this.pon(h);
      this.soltar();
      c.push(0x0f);
    } else c.push(0x00);
  }
  soltar() {
    if (!this.marco) return;
    this.c.push(0x20);
    uleb(this.c, this.sp);
    this.c.push(0x41);
    sleb(this.c, this.marco);
    this.c.push(0x6a, 0x24, 0);
  }

  // ---- valores
  hojasDe(v) {
    if (Array.isArray(v)) return v.some((h) => h.ref) ? v.flatMap((h) => (h.ref ? this.hojasDe(h) : [h])) : v;
    const a = this.enPila && this.enPila.get(v.ref);
    if (a) {
      if (a.ok) throw new Error('IR: la dirección de una variable ' + v.ref);
      if (a.pos === 0) return [{ l: this.sp, w: I32 }];
      if (a.dir === undefined) return [{ l: this.sp, w: I32, mas: a.pos }];
    }
    const r = this.val.get(v.ref);
    if (!r) throw new Error(`IR: ${v.ref} sin definir en ${this.f.nombre}`);
    return r;
  }
  pon(h) {
    const c = this.c;
    if (h.l !== undefined) {
      c.push(0x20);
      uleb(c, h.l);
      if (h.mas) { c.push(0x41); sleb(c, h.mas); c.push(0x6a); }
    } else if (h.w === I32) { c.push(0x41); sleb(c, h.c | 0); }
    else if (h.w === I64) { c.push(0x42); sleb(c, h.c); }
    else if (h.w === F64) { c.push(0x44); f64buf.setFloat64(0, h.c, true); for (let i = 0; i < 8; i++) c.push(f64buf.getUint8(i)); }
    else { c.push(0x43); f64buf.setFloat32(0, h.c, true); for (let i = 0; i < 4; i++) c.push(f64buf.getUint8(i)); }
  }
  guarda(l) { this.c.push(0x21); uleb(this.c, l); }
  // Lo que quedó en la pila de WebAssembly pasa a ser el valor %n.
  define(n, t) {
    const v = this.nuevas(t);
    for (let i = v.length - 1; i >= 0; i--) this.guarda(v[i].l);
    this.val.set(n, v);
  }
  // Con menos de 32 bits, lo que sobra a la izquierda vuelve a cero.
  recorta(t) { if (t.k === 'i' && t.bits < 32) { this.c.push(0x41); sleb(this.c, (1 << t.bits) - 1); this.c.push(0x71); } }
  ponConSigno(h, t) {
    this.pon(h);
    if (t.k !== 'i' || t.bits >= 32) return;
    this.c.push(0x41); sleb(this.c, 32 - t.bits); this.c.push(0x74, 0x41); sleb(this.c, 32 - t.bits); this.c.push(0x75);
  }
  llama(n, firma) {  // una función de musl del runtime
    this.m.importar(n, firma);
    this.c.push(0x10, '@' + n);
  }
  memoria(op, t, pos) { this.c.push(op); uleb(this.c, Math.log2(t.tam)); uleb(this.c, pos); }
  // La dirección va en una variable (para no calcularla por cada hoja) y lo constante, en el desplazamiento.
  direccion(h) { return h.l !== undefined ? [{ l: h.l, w: I32 }, h.mas || 0] : [{ c: 0, w: I32 }, h.c]; }
  lee(h, t) {
    const [b, d] = this.direccion(h);
    for (const x of hojas(t)) {
      this.pon(b);
      this.memoria(x.t.wasm === I64 ? 0x29 : x.t.wasm === F64 ? 0x2b : x.t.wasm === F32 ? 0x2a : CARGA[x.t.bits], x.t, d + x.pos);
    }
  }
  escribe(h, t, vs) {
    const [b, d] = this.direccion(h);
    hojas(t).forEach((x, i) => {
      this.pon(b);
      this.pon(vs[i]);
      this.memoria(x.t.wasm === I64 ? 0x37 : x.t.wasm === F64 ? 0x39 : x.t.wasm === F32 ? 0x38 : GUARDA[x.t.bits], x.t, d + x.pos);
    });
  }

  // ---- instrucciones
  instruccion({ n, op, L }) {
    const c = this.c;
    switch (op) {
      case 'alloca': return;
      case 'load': {
        L.si('atomic'); L.si('volatile');
        const t = L.tipo();
        L.pide(','); L.pide('ptr');
        const loc = this.locales.get(limpio(L.ver()));
        if (loc) for (const h of loc) this.pon(h);
        else this.lee(this.hojasDe(L.valor(T.ptr))[0], t);
        return this.define(n, t);
      }
      case 'store': {
        L.si('atomic'); L.si('volatile');
        const t = L.tipo(), v = this.hojasDe(L.valor(t));
        L.pide(','); L.pide('ptr');
        const loc = this.locales.get(limpio(L.ver()));
        if (!loc) return this.escribe(this.hojasDe(L.valor(T.ptr))[0], t, v);
        for (const h of v) this.pon(h);
        for (let i = loc.length - 1; i >= 0; i--) this.guarda(loc[i].l);
        return;
      }
      case 'extractvalue': {
        const t = L.tipo(), v = this.hojasDe(L.valor(t)), [d, k] = this.tramo(t, L);
        return void this.val.set(n, v.slice(d, d + k));
      }
      case 'insertvalue': {
        const t = L.tipo(), v = this.hojasDe(L.valor(t)).slice();
        L.pide(',');
        const x = this.hojasDe(L.valor(L.tipo())), [d] = this.tramo(t, L);
        x.forEach((h, i) => { v[d + i] = h; });
        return void this.val.set(n, v);
      }
      case 'getelementptr': {
        while (L.si('inbounds') || L.si('nuw') || L.si('nusw'));
        let t = L.tipo();
        L.pide(',');
        const p = this.hojasDe(L.valor(L.tipo()))[0], idx = [];
        while (L.si(',')) { const it = L.tipo(); idx.push([it, this.hojasDe(L.valor(it))[0]]); }
        let d = p.mas || 0;
        if (p.l !== undefined) this.pon({ l: p.l, w: I32 }); else this.pon(p);
        idx.forEach(([it, h], k) => {
          let tam;
          if (k === 0) tam = t.tam;
          else if (t.k === 'struct') { d += t.pos[Number(h.c)]; t = t.campos[Number(h.c)]; return; }
          else { t = t.el; tam = t.tam; }
          if (h.l === undefined) { d += Number(h.c) * tam; return; }
          this.pon(h);
          if (it.wasm === I64) c.push(0xa7);
          if (tam !== 1) { c.push(0x41); sleb(c, tam); c.push(0x6c); }
          c.push(0x6a);
        });
        if (d) { c.push(0x41); sleb(c, d | 0); c.push(0x6a); }
        return this.define(n, T.ptr);
      }
      case 'icmp': {
        L.si('samesign');
        const p = L.sig(), t = L.tipo(), a = this.hojasDe(L.valor(t))[0];
        L.pide(',');
        const b = this.hojasDe(L.valor(t))[0];
        if (p[0] === 's') { this.ponConSigno(a, t); this.ponConSigno(b, t); } else { this.pon(a); this.pon(b); }
        c.push(COMPARA[p][+(t.wasm === I64)]);
        return this.define(n, T.i1);
      }
      case 'fcmp': {
        const p = L.sig(), t = L.tipo(), a = this.hojasDe(L.valor(t))[0], k = +(t.wasm === F64);
        L.pide(',');
        const b = this.hojasDe(L.valor(t))[0], no = COMPARA_F.une[k], eq = COMPARA_F.oeq[k];
        const par = (x, y, o) => { this.pon(x); this.pon(y); c.push(o); };
        if (p === 'uno') { par(a, a, no); par(b, b, no); c.push(0x72); }
        else if (p === 'ord') { par(a, a, eq); par(b, b, eq); c.push(0x71); }
        else if (p === 'one') { par(a, b, COMPARA_F.olt[k]); par(a, b, COMPARA_F.ogt[k]); c.push(0x72); }
        else if (p === 'ueq') { par(a, b, COMPARA_F.olt[k]); par(a, b, COMPARA_F.ogt[k]); c.push(0x72, 0x45); }
        else { const o = COMPARA_F[p]; par(a, b, o[k]); if (o[2]) c.push(0x45); }
        return this.define(n, T.i1);
      }
      case 'select': {
        const q = this.hojasDe(L.valor(L.tipo()))[0];
        L.pide(',');
        const t = L.tipo(), a = this.hojasDe(L.valor(t));
        L.pide(',');
        const b = this.hojasDe(L.valor(L.tipo()));
        a.forEach((h, i) => { this.pon(h); this.pon(b[i]); this.pon(q); c.push(0x1b); });
        return this.define(n, t);
      }
      case 'fneg': {
        const t = L.tipo();
        this.pon(this.hojasDe(L.valor(t))[0]);
        c.push(t.wasm === F64 ? 0x9a : 0x8c);
        return this.define(n, t);
      }
      case 'frem': {
        const t = L.tipo();
        this.pon(this.hojasDe(L.valor(t))[0]); L.pide(','); this.pon(this.hojasDe(L.valor(t))[0]);
        this.llama(t.wasm === F64 ? 'fmod' : 'fmodf', this.m.firma([t, t], t));
        return this.define(n, t);
      }
      case 'freeze': case 'bitcast': case 'ptrtoint': case 'inttoptr': case 'trunc': case 'zext': case 'sext':
      case 'fptrunc': case 'fpext': case 'sitofp': case 'uitofp': case 'fptosi': case 'fptoui': {
        L.si('nneg'); L.si('nuw'); L.si('nsw');
        const a = L.tipo(), h = this.hojasDe(L.valor(a));
        if (op === 'freeze') return void this.val.set(n, h);
        L.pide('to');
        return this.convertir(n, op, a, L.tipo(), h[0]);
      }
      case 'atomicrmw': {
        const o = L.sig();
        L.pide('ptr');
        const p = this.hojasDe(L.valor(T.ptr))[0];
        L.pide(',');
        const t = L.tipo(), v = this.hojasDe(L.valor(t))[0], viejo = this.nuevas(t);
        this.lee(p, t);
        this.guarda(viejo[0].l);
        const [b, d] = this.direccion(p);
        this.pon(b);
        const cmp = { max: 'sgt', min: 'slt', umax: 'ugt', umin: 'ult' }[o];
        if (cmp) { this.pon(viejo[0]); this.pon(v); this.pon(viejo[0]); this.pon(v); c.push(COMPARA[cmp][+(t.wasm === I64)], 0x1b); }
        else if (o === 'xchg') this.pon(v);
        else { this.pon(viejo[0]); this.pon(v); c.push(ENTEROS[o][+(t.wasm === I64)]); }
        this.memoria(t.wasm === I64 ? 0x37 : GUARDA[t.bits], t, d);
        if (n) this.val.set(n, viejo);
        return;
      }
      case 'cmpxchg': {
        L.pide('ptr');
        const p = this.hojasDe(L.valor(T.ptr))[0];
        L.pide(',');
        const t = L.tipo(), e = this.hojasDe(L.valor(t))[0];
        L.pide(',');
        const v = this.hojasDe(L.valor(L.tipo())), viejo = this.nuevas(t)[0], bien = this.nueva(I32);
        this.lee(p, t);
        this.guarda(viejo.l);
        this.pon(viejo); this.pon(e);
        c.push(t.wasm === I64 ? 0x51 : 0x46, 0x22);
        uleb(c, bien);
        c.push(0x04, 0x40);
        this.escribe(p, t, v);
        c.push(0x0b);
        return void this.val.set(n, [viejo, { l: bien, w: I32 }]);
      }
      case 'fence': return;
      case 'tail': case 'musttail': case 'notail': L.sig(); return this.llamada(n, L);
      case 'call': return this.llamada(n, L);
    }
    const k = ENTEROS[op];
    if (k) {
      while (/^(nsw|nuw|exact|disjoint)$/.test(L.ver())) L.sig();
      const t = L.tipo(), a = this.hojasDe(L.valor(t))[0];
      L.pide(',');
      const b = this.hojasDe(L.valor(t))[0];
      if (/^(sdiv|srem|ashr)$/.test(op)) { this.ponConSigno(a, t); if (op === 'ashr') this.pon(b); else this.ponConSigno(b, t); }
      else { this.pon(a); this.pon(b); }
      c.push(k[+(t.wasm === I64)]);
      if (!/^(and|or|xor|udiv|urem|lshr)$/.test(op)) this.recorta(t);
      return this.define(n, t);
    }
    const r = REALES[op];
    if (r) {
      while (/^(fast|nnan|ninf|nsz|arcp|contract|afn|reassoc)$/.test(L.ver())) L.sig();
      const t = L.tipo();
      this.pon(this.hojasDe(L.valor(t))[0]);
      L.pide(',');
      this.pon(this.hojasDe(L.valor(t))[0]);
      c.push(r[+(t.wasm === F64)]);
      return this.define(n, t);
    }
    throw new Error(`IR: no conozco ${op}: ${L.linea}`);
  }

  // Los índices de extractvalue e insertvalue: la primera hoja y cuántas son.
  tramo(t, L) {
    let d = 0;
    while (L.si(',')) {
      const i = +L.sig();
      if (t.k === 'struct') { for (let k = 0; k < i; k++) d += hojas(t.campos[k]).length; t = t.campos[i]; }
      else { t = t.el; d += i * hojas(t).length; }
    }
    return [d, hojas(t).length];
  }

  convertir(n, op, a, b, h) {
    const c = this.c, x = a.wasm, y = b.wasm;
    if (op === 'sext' && a.bits < 32) this.ponConSigno(h, a); else this.pon(h);
    if (op === 'bitcast') { if (x !== y) c.push({ [I32]: 0xbc, [I64]: 0xbd, [F32]: 0xbe, [F64]: 0xbf }[y]); }
    else if (op === 'fptrunc') c.push(0xb6);
    else if (op === 'fpext') c.push(0xbb);
    else if (op === 'sitofp' || op === 'uitofp') {
      if (op === 'sitofp' && a.bits < 32) { c.push(0x41); sleb(c, 32 - a.bits); c.push(0x74, 0x41); sleb(c, 32 - a.bits); c.push(0x75); }
      c.push((y === F64 ? 0xb7 : 0xb2) + (x === I64 ? 2 : 0) + (op === 'uitofp' ? 1 : 0));
    } else if (op === 'fptosi' || op === 'fptoui') {
      c.push(0xfc, (y === I64 ? 4 : 0) + (x === F64 ? 2 : 0) + (op === 'fptoui' ? 1 : 0));
      this.recorta(b);
    } else {  // entre enteros y punteros
      if (x === I64 && y === I32) c.push(0xa7);
      else if (x === I32 && y === I64) c.push(op === 'sext' ? 0xac : 0xad);
      if (op === 'trunc' || op === 'sext') this.recorta(b);
    }
    return this.define(n, b);
  }

  llamada(n, L) {
    const c = this.c;
    while (/^(fast|nnan|ninf|nsz|fastcc|noalias)$/.test(L.ver())) L.sig();
    L.atributos();
    const ret = L.tipo();
    if (L.ver() === '(') { while (!L.si(')')) L.sig(); }  // el tipo completo: void (i64, ...)
    const quien = limpio(L.sig()), ts = [], vs = [];
    L.pide('(');
    if (!L.si(')')) {
      do { const t = L.tipo(); L.atributos(); ts.push(t); vs.push(this.hojasDe(L.valor(t))); } while (L.si(','));
    }
    if (quien.startsWith('@llvm.')) return this.intrinseca(n, quien.slice(6), ret, ts, vs);
    for (const v of vs) for (const h of v) this.pon(h);
    if (quien[0] === '%') {
      this.pon(this.hojasDe({ ref: quien })[0]);
      c.push(0x11);
      uleb(c, this.m.firma(ts, ret));
      c.push(0);
    } else {
      if (!this.m.fns.has(quien)) this.m.importar(quien.slice(1), this.m.firma(ts, ret));
      c.push(0x10, quien);
    }
    if (ret.k === 'void') return;
    if (n) return this.define(n, ret);
    for (const _ of hojas(ret)) c.push(0x1a);
  }

  intrinseca(n, nom, ret, ts, vs) {
    const c = this.c, t = ts[0], partes = nom.split('.'), k = partes[0], a = vs[0] && vs[0][0], b = vs[1] && vs[1][0];
    const w64 = t && (t.wasm === I64 || t.wasm === F64);
    switch (k) {
      case 'assume': case 'lifetime': case 'dbg': case 'donothing': return;
      case 'memcpy': case 'memmove':
        this.pon(a); this.pon(b); this.pon(vs[2][0]);
        if (ts[2].wasm === I64) c.push(0xa7);
        c.push(0xfc, 10, 0, 0);
        return;
      case 'memset':
        this.pon(a); this.pon(b); this.pon(vs[2][0]);
        if (ts[2].wasm === I64) c.push(0xa7);
        c.push(0xfc, 11, 0);
        return;
      case 'trap': c.push(0x00); return;
      case 'smax': case 'smin': case 'umax': case 'umin': {
        this.pon(a); this.pon(b);
        const pon = k[0] === 's' ? (h) => this.ponConSigno(h, t) : (h) => this.pon(h);
        pon(a); pon(b);
        c.push(COMPARA[k[0] + (k.endsWith('max') ? 'gt' : 'lt')][+w64], 0x1b);
        return this.define(n, t);
      }
      case 'abs': {
        const s = t.wasm === I64;
        this.pon({ c: s ? 0n : 0, w: t.wasm }); this.ponConSigno(a, t); c.push(s ? 0x7d : 0x6b);
        this.recorta(t);
        this.pon(a); this.ponConSigno(a, t); this.pon({ c: s ? 0n : 0, w: t.wasm }); c.push(s ? 0x53 : 0x48, 0x1b);
        return this.define(n, t);
      }
      case 'minnum': case 'maxnum': {  // si uno no es un número, el otro
        const no = COMPARA_F.une[+w64];
        this.pon(a);
        this.pon(b);
        this.pon(a); this.pon(b); c.push((k === 'minnum' ? [0x96, 0xa4] : [0x97, 0xa5])[+w64]);
        this.pon(a); this.pon(a); c.push(no, 0x1b);
        this.pon(b); this.pon(b); c.push(no, 0x1b);
        return this.define(n, t);
      }
      case 'fptosi': case 'fptoui':  // .sat
        this.pon(a);
        c.push(0xfc, (ret.wasm === I64 ? 4 : 0) + (t.wasm === F64 ? 2 : 0) + (k === 'fptoui' ? 1 : 0));
        return this.define(n, ret);
      case 'copysign': this.pon(a); this.pon(b); c.push(w64 ? 0xa6 : 0x98); return this.define(n, t);
      case 'fma': case 'fmuladd': this.pon(a); this.pon(b); c.push(w64 ? 0xa2 : 0x94); this.pon(vs[2][0]); c.push(w64 ? 0xa0 : 0x92); return this.define(n, t);
      case 'ctlz': this.pon(a); c.push(w64 ? 0x79 : 0x67); return this.define(n, t);
      case 'cttz': this.pon(a); c.push(w64 ? 0x7a : 0x68); return this.define(n, t);
      case 'ctpop': this.pon(a); c.push(w64 ? 0x7b : 0x69); return this.define(n, t);
    }
    const d = DIRECTAS[k];
    for (const v of vs) this.pon(v[0]);
    if (d) c.push(d[+w64]);
    else this.llama(w64 ? k : k + 'f', this.m.firma(ts, ret));
    return this.define(n, ret);
  }
}

// ir: el texto. reservar(n): pide n bytes de la memoria del runtime. tabla: la primera
// posición libre de su tabla de funciones. Devuelve los bytes del módulo, cuántas
// posiciones usa de la tabla y dónde quedó cada símbolo.
export function traducir(ir, reservar, tabla) {
  const m = new Modulo(ir, reservar, tabla);
  for (const f of ['@duna_program_init', '@duna_vivo_guardar']) m.direccion(f);  // las busca el runtime
  const bytes = m.compilar();
  return { bytes, enTabla: m.enTabla.size, simbolo: (n) => m.globales.get('@' + n) ?? m.enTabla.get('@' + n) ?? 0 };
}
