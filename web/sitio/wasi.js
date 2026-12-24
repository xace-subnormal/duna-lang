// Lo que los módulos compilados con wasi-libc le piden al sistema: un sistema de archivos
// en memoria, la hora, números al azar y la entrada y salida estándar.

const dec = new TextDecoder(), enc = new TextEncoder();
const E = { badf: 8, exist: 20, inval: 28, isdir: 31, noent: 44, nosys: 52, notdir: 54, notempty: 55 };

export class Salir extends Error {
  constructor(codigo) { super('exit ' + codigo); this.codigo = codigo; }
}

// Los archivos: ruta absoluta → Uint8Array. Las carpetas existen si algo está adentro, o
// si se crearon con mkdir.
export class Archivos {
  constructor(iniciales = {}) {
    this.f = new Map();
    this.hora = BigInt(Date.now()) * 1000000n;
    this.dirs = new Set(['/']);
    for (const r in iniciales) this.poner(r, iniciales[r]);
  }
  poner(r, datos) {
    this.f.set(r, typeof datos === 'string' ? enc.encode(datos) : datos);
    for (let i = r.lastIndexOf('/'); i > 0; i = r.lastIndexOf('/', i - 1)) this.dirs.add(r.slice(0, i));
  }
  hijos(d) {
    const p = d === '/' ? '/' : d + '/', r = new Map();
    for (const x of this.f.keys()) if (x.startsWith(p) && !x.includes('/', p.length)) r.set(x.slice(p.length), 4);
    for (const x of this.dirs) if (x !== d && x.startsWith(p) && !x.includes('/', p.length)) r.set(x.slice(p.length), 3);
    return [...r].sort((a, b) => (a[0] < b[0] ? -1 : 1));
  }
}

function resolver(base, r) {
  const p = [];
  for (const x of (r[0] === '/' ? r : base + '/' + r).split('/')) if (x === '..') p.pop(); else if (x && x !== '.') p.push(x);
  return '/' + p.join('/');
}

// op: { archivos, env: {A: 'b'}, escribir(fd, bytes), leer(n) → bytes o null si se terminó }
export function wasi(op) {
  let mem;
  const { archivos } = op;
  const fds = [{ std: 0 }, { std: 1 }, { std: 2 }, { dir: '/' }];
  const env = Object.entries(op.env || {}).map(([k, v]) => enc.encode(`${k}=${v}\0`));
  const v = () => new DataView(mem.buffer), u8 = () => new Uint8Array(mem.buffer);
  const texto = (p, n) => dec.decode(u8().slice(p, p + n));
  const vectores = (p, n) => { const d = v(), r = []; for (let i = 0; i < n; i++) r.push([d.getUint32(p + 8 * i, true), d.getUint32(p + 8 * i + 4, true)]); return r; };
  const estado = (p, r) => {
    const b = archivos.f.get(r);
    if (!b && !archivos.dirs.has(r)) return E.noent;
    u8().fill(0, p, p + 64);
    v().setUint8(p + 16, b ? 4 : 3);
    v().setBigUint64(p + 24, 1n, true);
    v().setBigUint64(p + 32, BigInt(b ? b.length : 0), true);
    for (const d of [40, 48, 56]) v().setBigUint64(p + d, archivos.hora, true);
    return 0;
  };
  const f = {
    args_sizes_get(a, b) { v().setUint32(a, 0, true); v().setUint32(b, 0, true); return 0; },
    args_get: () => 0,
    environ_sizes_get(a, b) { v().setUint32(a, env.length, true); v().setUint32(b, env.reduce((s, x) => s + x.length, 0), true); return 0; },
    environ_get(ps, p) { for (const x of env) { v().setUint32(ps, p, true); ps += 4; u8().set(x, p); p += x.length; } return 0; },
    clock_res_get(id, p) { v().setBigUint64(p, 1000n, true); return 0; },
    clock_time_get(id, pr, p) {
      const ms = id === 0 ? performance.timeOrigin + performance.now() : performance.now();
      v().setBigUint64(p, BigInt(Math.round(ms * 1000)) * 1000n, true);
      return 0;
    },
    random_get(p, n) { const b = new Uint8Array(n); for (let i = 0; i < n; i += 65536) crypto.getRandomValues(b.subarray(i, i + 65536)); u8().set(b, p); return 0; },
    proc_exit(c) { throw new Salir(c); },
    sched_yield: () => 0,
    poll_oneoff: () => E.nosys,
    fd_prestat_get(fd, p) { if (fd !== 3) return E.badf; v().setUint8(p, 0); v().setUint32(p + 4, 1, true); return 0; },
    fd_prestat_dir_name(fd, p) { if (fd !== 3) return E.badf; u8()[p] = 47; return 0; },
    fd_fdstat_get(fd, p) {
      const x = fds[fd];
      if (!x) return E.badf;
      u8().fill(0, p, p + 24);
      v().setUint8(p, x.std !== undefined ? 2 : x.dir ? 3 : 4);
      v().setUint16(p + 2, x.agregar ? 1 : 0, true);
      v().setBigUint64(p + 8, 0x1fffffffn, true);
      v().setBigUint64(p + 16, 0x1fffffffn, true);
      return 0;
    },
    fd_fdstat_set_flags: () => 0,
    fd_filestat_get(fd, p) {
      const x = fds[fd];
      if (!x) return E.badf;
      if (x.std !== undefined) { u8().fill(0, p, p + 64); v().setUint8(p + 16, 2); return 0; }
      return estado(p, x.dir || x.r);
    },
    fd_filestat_set_size(fd, n) {
      const x = fds[fd];
      if (!x || !x.r) return E.badf;
      const b = new Uint8Array(Number(n));
      b.set(archivos.f.get(x.r).subarray(0, Number(n)));
      archivos.f.set(x.r, b);
      return 0;
    },
    fd_filestat_set_times: () => 0,
    path_filestat_set_times: () => 0,
    fd_sync: () => 0, fd_datasync: () => 0, fd_advise: () => 0, fd_allocate: () => 0,
    fd_close(fd) { if (!fds[fd]) return E.badf; fds[fd] = null; return 0; },
    fd_renumber(a, b) { if (!fds[a]) return E.badf; fds[b] = fds[a]; fds[a] = null; return 0; },
    fd_seek(fd, d, de, p) {
      const x = fds[fd];
      if (!x || !x.r) return x ? 70 : E.badf;
      const n = Number(d) + (de === 0 ? 0 : de === 1 ? x.pos : archivos.f.get(x.r).length);
      if (n < 0) return E.inval;
      x.pos = n;
      v().setBigUint64(p, BigInt(n), true);
      return 0;
    },
    fd_tell(fd, p) { const x = fds[fd]; if (!x || !x.r) return E.badf; v().setBigUint64(p, BigInt(x.pos), true); return 0; },
    fd_read(fd, io, n, p) {
      const x = fds[fd];
      if (!x) return E.badf;
      if (x.dir) return E.isdir;
      let t = 0;
      for (const [d, l] of vectores(io, n)) {
        const b = x.std !== undefined ? op.leer?.(l) || new Uint8Array() : archivos.f.get(x.r).subarray(x.pos, x.pos + l);
        u8().set(b, d);
        if (x.r) x.pos += b.length;
        t += b.length;
        if (b.length < l) break;
      }
      v().setUint32(p, t, true);
      return 0;
    },
    fd_pread(fd, io, n, pos, p) { const x = fds[fd]; if (!x || !x.r) return E.badf; const a = x.pos; x.pos = Number(pos); const r = f.fd_read(fd, io, n, p); x.pos = a; return r; },
    fd_write(fd, io, n, p) {
      const x = fds[fd];
      if (!x || x.dir) return E.badf;
      let t = 0;
      for (const [d, l] of vectores(io, n)) {
        const b = u8().slice(d, d + l);
        t += l;
        if (x.std !== undefined) { if (l) op.escribir(fd, b); continue; }
        let viejo = archivos.f.get(x.r);
        if (x.agregar) x.pos = viejo.length;
        if (x.pos + l > viejo.length) { const m = new Uint8Array(x.pos + l); m.set(viejo); viejo = m; archivos.f.set(x.r, m); }
        viejo.set(b, x.pos);
        x.pos += l;
      }
      v().setUint32(p, t, true);
      return 0;
    },
    fd_readdir(fd, buf, n, cookie, p) {
      const x = fds[fd];
      if (!x || !x.dir) return E.badf;
      const xs = [['.', 3], ['..', 3], ...archivos.hijos(x.dir)];
      let o = 0;
      for (let i = Number(cookie); i < xs.length && o < n; i++) {
        const nom = enc.encode(xs[i][0]), r = new Uint8Array(24 + nom.length), d = new DataView(r.buffer);
        d.setBigUint64(0, BigInt(i + 1), true);
        d.setBigUint64(8, 1n, true);
        d.setUint32(16, nom.length, true);
        d.setUint8(20, xs[i][1]);
        r.set(nom, 24);
        const k = Math.min(r.length, n - o);
        u8().set(r.subarray(0, k), buf + o);
        o += k;
      }
      v().setUint32(p, o, true);
      return 0;
    },
    path_open(fd, df, rp, rn, of, der, der2, ff, p) {
      const r = resolver(fds[fd]?.dir || '/', texto(rp, rn));
      let x;
      if (archivos.dirs.has(r)) { if (of & 1 && of & 4) return E.exist; x = { dir: r }; }
      else {
        if (of & 2) return archivos.f.has(r) ? E.notdir : E.noent;
        if (archivos.f.has(r)) { if (of & 1 && of & 4) return E.exist; if (of & 8) archivos.f.set(r, new Uint8Array()); }
        else {
          if (!(of & 1) || !archivos.dirs.has(r.slice(0, r.lastIndexOf('/')) || '/')) return E.noent;
          archivos.f.set(r, new Uint8Array());
        }
        x = { r, pos: 0, agregar: !!(ff & 1) };
      }
      let k = 4;
      while (fds[k]) k++;
      fds[k] = x;
      v().setUint32(p, k, true);
      return 0;
    },
    path_filestat_get(fd, fl, rp, rn, p) { return estado(p, resolver(fds[fd]?.dir || '/', texto(rp, rn))); },
    path_create_directory(fd, rp, rn) {
      const r = resolver(fds[fd]?.dir || '/', texto(rp, rn));
      if (archivos.f.has(r) || archivos.dirs.has(r)) return E.exist;
      if (!archivos.dirs.has(r.slice(0, r.lastIndexOf('/')) || '/')) return E.noent;
      archivos.dirs.add(r);
      return 0;
    },
    path_remove_directory(fd, rp, rn) {
      const r = resolver(fds[fd]?.dir || '/', texto(rp, rn));
      if (!archivos.dirs.has(r)) return archivos.f.has(r) ? E.notdir : E.noent;
      if (archivos.hijos(r).length) return E.notempty;
      archivos.dirs.delete(r);
      return 0;
    },
    path_unlink_file(fd, rp, rn) {
      const r = resolver(fds[fd]?.dir || '/', texto(rp, rn));
      return archivos.f.delete(r) ? 0 : archivos.dirs.has(r) ? E.isdir : E.noent;
    },
    path_rename(fd, ap, an, fd2, bp, bn) {
      const a = resolver(fds[fd]?.dir || '/', texto(ap, an)), b = resolver(fds[fd2]?.dir || '/', texto(bp, bn));
      if (archivos.f.has(a)) {
        if (archivos.dirs.has(b)) return E.isdir;
        if (!archivos.dirs.has(b.slice(0, b.lastIndexOf('/')) || '/')) return E.noent;
        archivos.f.set(b, archivos.f.get(a));
        if (a !== b) archivos.f.delete(a);
        return 0;
      }
      if (!archivos.dirs.has(a)) return E.noent;
      for (const [r, x] of [...archivos.f]) if (r.startsWith(a + '/')) { archivos.f.set(b + r.slice(a.length), x); archivos.f.delete(r); }
      for (const d of [...archivos.dirs]) if (d === a || d.startsWith(a + '/')) { archivos.dirs.delete(d); archivos.dirs.add(b + d.slice(a.length)); }
      return 0;
    },
    path_readlink: () => E.inval, path_symlink: () => E.nosys, path_link: () => E.nosys,
    sock_accept: () => E.nosys, sock_recv: () => E.nosys, sock_send: () => E.nosys, sock_shutdown: () => E.nosys,
  };
  return { funciones: f, conectar(m) { mem = m; } };
}
