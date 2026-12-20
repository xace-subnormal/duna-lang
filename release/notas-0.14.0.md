Esta versión trae **dibujar en texturas con la GPU** (render a textura): la escena se puede dibujar primero en una textura y después usarla como cualquier otra. Sirve para efectos sobre toda la imagen (un televisor viejo, un desenfoque), espejos, cámaras de seguridad, sombras o dibujar a baja resolución y agrandar.

### Qué cambia en tus programas

Nada se rompe: los programas de la 0.13 compilan igual. Hay un dato del sistema nuevo, `Passes`; si un programa tenía un dato propio con ese nombre, hay que renombrarlo.

### GPU (sandstorm)

- **Destinos:** una `Texture` sin píxeles (`px` vacío, con ancho y alto) es un destino: la GPU puede dibujar en ella. `sandstorm.target_texture(ancho, alto, suave)` la arma.
- **`Passes: []Pass`**, un dato del sistema nuevo: cada `Pass { target, background, draws }` dibuja en su destino, en orden y antes de `Drawing`. Después cualquier trazo usa el destino como otra textura, sin que quede dado vuelta.
- **Posprocesado:** `screen_mesh()`, `screen_shader(fragment, uniforms)`, `copy_fragment` y `screen_draw` en `lib/sandstorm`.
- Si un trazo usa la textura en la que está dibujando, o una pasada dibuja en una textura que tiene píxeles, el programa se detiene y lo dice.
- Ejemplo: `examples/sandstorm/retro.duna` (una vista desde arriba en un monitor dentro de la escena, y todo a 160 × 100 con efecto de televisor).
- En el tutorial, capítulo 14, la sección «Dibujar en texturas» (en español e inglés), con `monitor_gpu.duna`.
