// El Worker que compila: revisa mientras se escribe, sin trabar la página.
import { Compilador } from './duna.js';
import { Archivos } from './wasi.js';

let listo;
onmessage = async ({ data: m }) => {
  if (m.tipo === 'preparar') { listo = Promise.resolve([m.modulo, m.textos]); return; }
  const [modulo, textos] = await listo;
  const a = new Archivos(textos);
  for (const r in m.archivos) a.poner(r, m.archivos[r]);
  const c = new Compilador(modulo, a), r = { id: m.id };
  try {
    if (m.tipo === 'formatear') r.texto = c.formatear(m.ruta, m.es);
    else {
      r.mensajes = c.revisar(m.ruta, m.es);
      if (m.tipo === 'compilar') r.ir = c.compilar(m.ruta, m.es);
    }
  } catch (e) { r.fallo = String(e); }
  postMessage(r);
};
