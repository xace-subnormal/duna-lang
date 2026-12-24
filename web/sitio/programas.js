// Los programas del playground. ruta: el principal; archivos: los otros que se muestran;
// binarios: carpetas cuyos archivos hay que bajar antes de correrlo.
export const PROGRAMAS = [
  { id: 'dunes', ruta: '/duna/web/dunes.duna', es: 'Dunas', en: 'Dunes', nota: { es: 'Mueve el ratón: es el sol.', en: 'Move the mouse: it is the sun.' } },
  { id: 'hello', ruta: '/duna/web/hello.duna', es: 'Hola', en: 'Hello', nota: { es: 'Un dato, un proceso que lo cambia y otro que reacciona.', en: 'Some data, a process that changes it, and one that reacts.' } },
  { id: 'broken', ruta: '/duna/web/broken.duna', es: 'Con errores', en: 'With mistakes', nota: { es: 'No compila, a propósito. Arréglalo siguiendo los mensajes.', en: 'It does not compile, on purpose. Follow the messages to fix it.' } },
  { id: 'errors', ruta: '/duna/web/errors.duna', es: 'Fallos', en: 'Failures', nota: { es: 'Un proceso que falla no deja datos a medias.', en: 'A process that fails never leaves data half updated.' } },
  { id: 'life', ruta: '/duna/web/life.duna', es: 'Vida', en: 'Life', nota: { es: 'Pinta con el ratón; espacio borra.', en: 'Paint with the mouse; space clears.' } },
  { id: 'particles', ruta: '/duna/web/particles.duna', es: 'Vida de partículas', en: 'Particle life',
    nota: { es: 'Cada color atrae o rechaza a los demás, y nada más. Mantén el clic para atraer, el derecho para empujar; espacio inventa reglas nuevas.', en: 'Each color attracts or repels the others, and nothing else. Hold click to attract, right click to push; space invents new rules.' } },
  { id: 'bastion', ruta: '/duna/examples/bastion_gpu/bastion_gpu.duna', es: 'Bastión 3D', en: 'Bastion 3D',
    archivos: ['bastion_gpu/gpu', 'bastion_gpu/tacto', 'bastion/nivel', 'bastion/simulacion', 'bastion/dibujo', 'bastion/luz', 'bastion/texturas'].map((x) => `/duna/examples/${x}.duna`),
    nota: { es: 'Haz clic para mirar con el ratón. WASD mueve, clic dispara, espacio salta. En un teléfono, con los dedos.', en: 'Click to look around. WASD moves, click shoots, space jumps. On a phone, use your fingers.' } },
];
