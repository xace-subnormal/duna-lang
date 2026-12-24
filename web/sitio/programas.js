// Los programas del playground. ruta: el principal; archivos: los otros que se muestran;
// binarios: carpetas cuyos archivos hay que bajar antes de correrlo.
export const PROGRAMAS = [
  { id: 'dunes', ruta: '/duna/web/dunes.duna', es: 'Dunas', en: 'Dunes', nota: { es: 'Mueve el ratón: es el sol.', en: 'Move the mouse: it is the sun.' } },
  { id: 'hello', ruta: '/duna/web/hello.duna', es: 'Hola', en: 'Hello', nota: { es: 'Un dato, un proceso que lo cambia y otro que reacciona.', en: 'Some data, a process that changes it, and one that reacts.' } },
  { id: 'broken', ruta: '/duna/web/broken.duna', es: 'Con errores', en: 'With mistakes', nota: { es: 'No compila, a propósito. Arréglalo siguiendo los mensajes.', en: 'It does not compile, on purpose. Follow the messages to fix it.' } },
  { id: 'errors', ruta: '/duna/web/errors.duna', es: 'Fallos', en: 'Failures', nota: { es: 'Un proceso que falla no deja datos a medias.', en: 'A process that fails never leaves data half updated.' } },
  { id: 'life', ruta: '/duna/web/life.duna', es: 'Vida', en: 'Life', nota: { es: 'Pinta con el ratón; espacio borra.', en: 'Paint with the mouse; space clears.' } },
  { id: 'bastion', ruta: '/duna/examples/bastion_gpu/bastion_gpu.duna', es: 'Bastión 3D', en: 'Bastion 3D',
    archivos: ['bastion_gpu/gpu', 'bastion_gpu/tacto', 'bastion/nivel', 'bastion/simulacion', 'bastion/dibujo', 'bastion/luz', 'bastion/texturas'].map((x) => `/duna/examples/${x}.duna`),
    nota: { es: 'Haz clic para mirar con el ratón. WASD mueve, clic dispara, espacio salta. En un teléfono, con los dedos.', en: 'Click to look around. WASD moves, click shoots, space jumps. On a phone, use your fingers.' } },
  { id: 'forest', ruta: '/duna/examples/forest/forest.duna', es: 'Bosque', en: 'Forest',
    archivos: ['terreno', 'sonidos'].map((x) => `/duna/examples/forest/${x}.duna`), binarios: '/duna/examples/forest/',
    nota: { es: 'GPU, física, animación y sonido. WASD camina, E da un hachazo, las flechas giran la cámara.', en: 'GPU, physics, animation and sound. WASD walks, E swings the axe, arrows turn the camera.' } },
];
