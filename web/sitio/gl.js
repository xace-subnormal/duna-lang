// Las funciones de OpenGL ES 3.0 que usa runtime/sandstorm.c, sobre WebGL 2. C nombra los
// objetos con números; aquí cada número es una posición de 'o'.
export function funcionesGL(contexto, memoria) {
  const o = [null], dec = new TextDecoder(), enc = new TextEncoder();
  const nuevo = (x) => { const i = o.indexOf(undefined, 1); if (i > 0) { o[i] = x; return i; } return o.push(x) - 1; };
  const u8 = () => new Uint8Array(memoria().buffer), i32 = () => new Int32Array(memoria().buffer), f32 = () => new Float32Array(memoria().buffer);
  const texto = (p, n) => { const b = u8(); if (n === undefined || n < 0) { n = 0; while (b[p + n]) n++; } return dec.decode(b.slice(p, p + n)); };
  const escribir = (s, max, pn, p) => { const b = enc.encode(s).subarray(0, Math.max(max - 1, 0)); u8().set(b, p); u8()[p + b.length] = 0; if (pn) i32()[pn >> 2] = b.length; };
  const crear = (f) => (n, p) => { for (let i = 0; i < n; i++) i32()[(p >> 2) + i] = nuevo(gl()[f]()); };
  const borrar = (f) => (n, p) => { for (let i = 0; i < n; i++) { const k = i32()[(p >> 2) + i]; if (k) { gl()[f](o[k]); o[k] = undefined; } } };
  const gl = contexto;
  const pixeles = (p, w, h) => (p ? u8().subarray(p, p + w * h * 4) : null);
  const lugar = (l) => o[l] ?? null;
  const vec = (f, k) => (l, n, p) => gl()[f](lugar(l), f32().subarray(p >> 2, (p >> 2) + n * k));
  const mat = (f, k) => (l, n, t, p) => gl()[f](lugar(l), !!t, f32().subarray(p >> 2, (p >> 2) + n * k));
  const r = {
    glShaderSource(s, n, ps, ls) {
      let t = '';
      for (let i = 0; i < n; i++) t += texto(i32()[(ps >> 2) + i], ls ? i32()[(ls >> 2) + i] : undefined);
      gl().shaderSource(o[s], t);
    },
    glCreateShader: (t) => nuevo(gl().createShader(t)),
    glCompileShader: (s) => gl().compileShader(o[s]),
    glGetShaderiv(s, q, p) { i32()[p >> 2] = Number(gl().getShaderParameter(o[s], q)); },
    glGetShaderInfoLog(s, m, n, p) { escribir(gl().getShaderInfoLog(o[s]) || '', m, n, p); },
    glDeleteShader(s) { gl().deleteShader(o[s]); o[s] = undefined; },
    glCreateProgram: () => nuevo(gl().createProgram()),
    glAttachShader: (a, b) => gl().attachShader(o[a], o[b]),
    glLinkProgram: (a) => gl().linkProgram(o[a]),
    glGetProgramiv(a, q, p) { i32()[p >> 2] = Number(gl().getProgramParameter(o[a], q)); },
    glGetProgramInfoLog(a, m, n, p) { escribir(gl().getProgramInfoLog(o[a]) || '', m, n, p); },
    glDeleteProgram(a) { gl().deleteProgram(o[a]); o[a] = undefined; },
    glUseProgram: (a) => gl().useProgram(o[a] || null),
    glGetActiveUniform(a, i, m, n, tam, tipo, p) {
      const u = gl().getActiveUniform(o[a], i);
      escribir(u.name, m, n, p);
      i32()[tam >> 2] = u.size;
      i32()[tipo >> 2] = u.type;
    },
    glGetUniformLocation(a, p) {
      const l = gl().getUniformLocation(o[a], texto(p));
      return l ? nuevo(l) : -1;
    },
    glUniform1i: (l, v) => gl().uniform1i(lugar(l), v),
    glUniform1iv: (l, n, p) => gl().uniform1iv(lugar(l), i32().subarray(p >> 2, (p >> 2) + n)),
    glUniform1fv: vec('uniform1fv', 1), glUniform2fv: vec('uniform2fv', 2), glUniform3fv: vec('uniform3fv', 3), glUniform4fv: vec('uniform4fv', 4),
    glUniformMatrix2fv: mat('uniformMatrix2fv', 4), glUniformMatrix3fv: mat('uniformMatrix3fv', 9), glUniformMatrix4fv: mat('uniformMatrix4fv', 16),
    glGenBuffers: crear('createBuffer'), glDeleteBuffers: borrar('deleteBuffer'),
    glGenVertexArrays: crear('createVertexArray'), glDeleteVertexArrays: borrar('deleteVertexArray'),
    glGenTextures: crear('createTexture'), glDeleteTextures: borrar('deleteTexture'),
    glGenFramebuffers: crear('createFramebuffer'), glDeleteFramebuffers: borrar('deleteFramebuffer'),
    glGenRenderbuffers: crear('createRenderbuffer'), glDeleteRenderbuffers: borrar('deleteRenderbuffer'),
    glBindBuffer: (t, b) => gl().bindBuffer(t, o[b] || null),
    glBufferData: (t, n, p, u) => (p ? gl().bufferData(t, u8().subarray(p, p + n), u) : gl().bufferData(t, n, u)),
    glBufferSubData: (t, d, n, p) => gl().bufferSubData(t, d, u8().subarray(p, p + n)),
    glGetUniformBlockIndex: (a, p) => gl().getUniformBlockIndex(o[a], texto(p)) | 0,
    glGetActiveUniformBlockiv(a, b, q, p) { i32()[p >> 2] = Number(gl().getActiveUniformBlockParameter(o[a], b, q)); },
    glUniformBlockBinding: (a, b, c) => gl().uniformBlockBinding(o[a], b, c),
    glBindBufferBase: (t, i, b) => gl().bindBufferBase(t, i, o[b] || null),
    glBindVertexArray: (v) => gl().bindVertexArray(o[v] || null),
    glVertexAttribPointer: (i, n, t, norm, paso, p) => gl().vertexAttribPointer(i, n, t, !!norm, paso, p),
    glBindTexture: (t, x) => gl().bindTexture(t, o[x] || null),
    glTexImage2D: (t, n, fi, w, h, b, f, tipo, p) => gl().texImage2D(t, n, fi, w, h, b, f, tipo, pixeles(p, w, h)),
    glTexSubImage2D: (t, n, x, y, w, h, f, tipo, p) => gl().texSubImage2D(t, n, x, y, w, h, f, tipo, pixeles(p, w, h)),
    glReadPixels: (x, y, w, h, f, t, p) => gl().readPixels(x, y, w, h, f, t, pixeles(p, w, h)),
    glBindFramebuffer: (t, f) => gl().bindFramebuffer(t, o[f] || null),
    glFramebufferTexture2D: (t, a, tt, x, n) => gl().framebufferTexture2D(t, a, tt, o[x] || null, n),
    glBindRenderbuffer: (t, x) => gl().bindRenderbuffer(t, o[x] || null),
    glFramebufferRenderbuffer: (t, a, tt, x) => gl().framebufferRenderbuffer(t, a, tt, o[x] || null),
    glDepthMask: (x) => gl().depthMask(!!x),
  };
  // Las demás reciben solo números: se llaman igual en WebGL.
  for (const f of ['viewport', 'scissor', 'clearColor', 'clear', 'enable', 'disable', 'depthFunc', 'blendFunc', 'blendFuncSeparate',
    'pixelStorei', 'enableVertexAttribArray', 'disableVertexAttribArray', 'vertexAttribDivisor', 'drawArraysInstanced',
    'drawElementsInstanced', 'cullFace', 'frontFace', 'drawArrays', 'drawElements', 'activeTexture', 'texParameteri',
    'generateMipmap', 'checkFramebufferStatus', 'renderbufferStorage'])
    r['gl' + f[0].toUpperCase() + f.slice(1)] = (...a) => gl()[f](...a);
  return r;
}
