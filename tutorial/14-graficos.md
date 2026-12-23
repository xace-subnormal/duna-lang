# 14. Gráficos

Un juego necesita una ventana, el teclado, el ratón y una forma de dibujar 60
veces por segundo. En Duna todo eso son **datos del sistema**, como `Key` y
`Line` (capítulo 11): el programa no llama a ninguna biblioteca de C ni usa
`unsafe`.

Al final del capítulo verás cómo usar la tarjeta gráfica con `sandstorm`.

Para abrir una ventana hace falta tener instalada **SDL3**: el runtime la carga
recién al abrirla, así que compilar no la necesita y los programas sin ventana
tampoco. En Void: `xbps-install SDL3`; en Debian y Ubuntu: `libsdl3-0`; en
MSYS2: `mingw-w64-ucrt-x86_64-sdl3`.

## Una ventana

`window(titulo, ancho, alto)` abre una ventana con ese tamaño en píxeles. El
runtime la agranda al mayor múltiplo entero que entre en el monitor, así que un
juego de 160 × 100 se ve nítido, con píxeles grandes. A partir de ahí hay estos
datos nuevos:

| Dato | Contenido |
|---|---|
| `Frame: FrameInfo` | se publica una vez por cuadro del monitor: `{ number: int, dt: float }`; `dt` son los segundos desde el anterior |
| `Screen: []i32` | la **escribe el programa**: ancho × alto colores, fila por fila |
| `Keys: []string` | las teclas apretadas en este momento |
| `KeyNames: [string: string]` | cómo se llama cada tecla en el teclado de quien juega (`";"` es `"ñ"` en uno español) |
| `Window: WindowState` | cómo está la ventana: su tamaño real, `fullscreen`, `focused` y el monitor (ver BIBLIA.md) |
| `Mouse: MouseState` | `{ x, y, dx, dy: float, left, right, middle: bool, wheel: int }` |
| `Touches: []Touch` | los dedos sobre una pantalla táctil, cada uno `{ id: int, x, y: float }` |
| `Pads: []Pad` | los mandos conectados: palancas, gatillos y los botones apretados (ver BIBLIA.md) |

Este programa pinta un degradé que se mueve con el tiempo y se aclara cerca del
ratón:

```duna
use graphics

const ancho = 160
const alto = 100

arena Escena {
    data T: float = 0.0
}

process avanzar
    on     changed(Frame)
    read   Frame
    update T
= {
    T = T + Frame.dt
}

process dibujar
    on    changed(T)
    read  T, Mouse
    write Screen
= {
    Screen = range(ancho * alto) |> map(i => pixel(i % ancho, i / ancho, T, Mouse))
}

fn pixel(x: int, y: int, t: float, r: MouseState) i32 = {
    let ola = 0.5 + 0.5 * sin(float(x) / 20.0 + t * 2.0)
    let dx = float(x) - r.x
    let dy = float(y) - r.y
    let luz = max(1.0 - sqrt(dx * dx + dy * dy) / 40.0, 0.0)
    graphics.rgbf(0.2 + 0.6 * luz, 0.1 + 0.3 * ola + 0.5 * luz, 0.4 + 0.4 * ola)
}

process salir
    on   each(Key)
    read Key
= {
    if Key == "esc" { exit() }
}

init {
    window("Mi primera ventana", ancho, alto)
    load Escena
    start avanzar
    start dibujar
    start salir
}
```

Fíjate en el bucle del juego: no hay ninguno. `Frame` cambia una vez por cuadro
del monitor; eso despierta a `avanzar`, que cambia `T`; eso despierta a
`dibujar`, que escribe `Screen`; y el runtime muestra `Screen` cuando cambia.
Es el mismo modelo de datos y procesos de los capítulos 7 y 8, con otra fuente de
eventos. Cerrar la ventana termina el programa.

Si `Screen` no tiene exactamente ancho × alto elementos, el programa falla con
un mensaje que dice cuántos tiene y cuántos debería tener.

## Dibujar es calcular

Cada píxel es una función pura de su posición y de los datos: `pixel(x, y, t,
r)`. Por eso `Screen` se calcula con un `map`, y como vimos en el capítulo 9,
un `map` grande se reparte entre todos los núcleos. No hay que hacer nada para
que el dibujo sea paralelo.

Las funciones matemáticas que usan estos ejemplos (`sqrt`, `max`, `sin`...) son
las del capítulo 2.

Que el dibujo sea una función pura tiene otra ventaja: se puede probar sin
ventana. Este programa usa la fuente de [`lib/graphics`](../lib/graphics.duna) y,
en vez de mandar los píxeles a la pantalla, los imprime con `#` y `.`:

```duna
use graphics

fn fila(t: graphics.Text, y: int) string = range(graphics.text_width(t.n, 1)) |> map(x => if graphics.in_text(t, x, y) { "#" } else { "." }) |> join("")

init {
    let t = graphics.text("¡Hola!", 0, 0, 1, graphics.white)
    print(range(graphics.text_height(1)) |> map(y => fila(t, y)) |> join("\n"))
    let violeta = graphics.mix_color(graphics.rgb(255, 0, 0), graphics.rgb(0, 0, 255), 0.5)
    print(graphics.red(violeta), graphics.green(violeta), graphics.blue(violeta))
}
```

```salida
..#...#...#..###..#.......#.....#..
......#...#.#...#.#......#.#....#..
..#...#...#.#...#.#.....#...#...#..
..#...#####.#...#.#.....#####...#..
..#...#...#.#...#.#.....#...#...#..
..#...#...#.#...#.#.....#...#......
..#...#...#..###..#####.#...#...#..
128 0 127
```

`graphics.text` devuelve un `graphics.Text`, que guarda el texto ya convertido en puntos y su
posición, escala y color. Su campo `t.n` es la cantidad de caracteres: por eso
`graphics.text_width(t.n, 1)` da el ancho en píxeles del texto, y `fila` recorre esa
cantidad de columnas.

## La biblioteca graphics

`use graphics` trae lo básico para dibujar en 2D:

- **Colores.** Un color es un `i32` con la forma `0xRRGGBB`. `graphics.rgb(r, g, b)` va
  de 0 a 255 y `graphics.rgbf` de 0.0 a 1.0; `graphics.red`, `graphics.green` y `graphics.blue` lo desarman.
  `graphics.mix_color(a, b, t)`, `graphics.scale_color(c, k)` y `graphics.add_color(a, b)` sirven
  para sombras, luces y transparencias.
- **Imágenes.** `graphics.image(ancho, alto, f)` crea una `graphics.Image` llamando a
  `f(x, y)` por cada píxel: así se generan texturas con código. `sample(img,
  u, v)` lee el color en las coordenadas `u` y `v` (de 0 a 1, y se repiten).
- **Texto.** `graphics.text(s, x, y, escala, color)` prepara un texto con una fuente de
  5 × 7 píxeles que tiene ñ, ¿ y ¡ (las vocales con tilde salen sin tilde). `graphics.in_text(t, x, y)` dice si el
  píxel `(x, y)` cae sobre una letra, y `graphics.over_text(t, x, y, fondo)` da su
  color: el del texto si cae encima y `fondo` si no. `graphics.text_width(n, escala)` y
  `graphics.text_height(escala)` miden un texto de `n` caracteres. Las letras
  minúsculas se dibujan como mayúsculas.

Prepara los textos **una vez por cuadro**, fuera del `map`, y pásalos a la
función de cada píxel. Si los preparas dentro, se calculan una vez por píxel.

## Teclado y ratón

Hay dos formas de leer el teclado, y sirven para cosas distintas:

- `Keys` dice qué está apretado **ahora**. Es lo que sirve para moverse:
  mientras `"w"` esté en la lista, el personaje avanza. Los nombres son de la
  posición física de la tecla (en un teclado francés, la tecla de la W también es
  `"w"`), y los especiales son `"space"`, `"shift"`, `"ctrl"`, `"alt"`, `"esc"`,
  `"enter"` y las flechas.
- `Key` llega **una vez por pulsación**, con `on each(Key)`, igual que en la
  terminal. Es lo que sirve para acciones: pausar, saltar, escribir. Con una
  ventana abierta, las teclas vienen de la ventana.

`Mouse` tiene la posición en píxeles de tu `Screen` (no de la ventana
agrandada), cuánto se movió desde el cuadro anterior (`dx`, `dy`), los botones y
la rueda. `capture_mouse(true)` esconde el cursor y lo deja fijo, para mirar
alrededor como en un juego en primera persona: ahí solo importan `dx` y `dy`.

`fullscreen(true)` pide la pantalla completa, y `fullscreen(false)` vuelve a la
ventana. El programa sabe cómo quedó por `Window.fullscreen`, que cambia también si
la saca el sistema. `Window` trae también el tamaño real, y `frame_size(ancho, alto)`
cambia el de tu `Screen` con la ventana abierta, para llenar un monitor de otra forma
sin franjas negras (ver BIBLIA.md).

## 3D con three

`use three` dibuja en 3D por software: le das triángulos, una cámara y una
función que decide el color de cada píxel, y devuelve los píxeles. Los
triángulos se arman fácil con cajas: `three.box_triangles`. Esta escena es una
caja sobre un piso, dibujada en 48 × 20 caracteres:

```duna
use three
use graphics

const ancho = 48
const alto = 20

// Cuánta luz recibe cada punto: depende del ángulo entre su cara y la luz.
fn sombrear(f: three.Fragment) i32 = if f.tri < 0 { graphics.black } else {
    let luz = three.normalize(three.v3(-0.8, 0.5, -0.6))
    let k = 0.15 + 0.85 * max(three.dot(f.normal, luz), 0.0)
    graphics.rgbf(k, k, k)
}

fn caracter(c: i32) string = {
    let tonos = " .:-=+*#%@"
    tonos[min(graphics.red(c) * len(tonos) / 256, len(tonos) - 1)]
}

fn fila(px: []i32, y: int) string = range(ancho) |> map(x => caracter(px[y * ancho + x])) |> join("")

init {
    let caja = three.Box(three.v3(-1.0, 0.0, -1.0), three.v3(1.0, 2.0, 1.0), 1, 1.0)
    let piso = three.Box(three.v3(-4.0, -0.2, -4.0), three.v3(4.0, 0.0, 4.0), 1, 1.0)
    let cam = three.Camera(three.v3(3.0, 3.0, -4.5), -0.6, -0.4, 1.2)
    let px = three.draw3d(three.box_triangles([caja, piso]), cam, ancho, alto, sombrear)
    print(range(alto) |> map(y => fila(px, y)) |> join("\n"))
}
```

```salida
                                                
                    +++++++++                   
               +++++++++++++++++.               
               ******++++++++....               
               ************......               
               ************......               
               ************......               
               ************......               
            ++++***********.....++++++          
         +++++++***********.....+++++++++++     
      ++++++++++***********.....++++++++++++++++
   +++++++++++++***********.....++++++++++++++++
++++++++++++++++***********.....++++++++++++++++
++++++++++++++++***********.....++++++++++++++++
++++++++++++++++**********.....+++++++++++++++++
+++++++++++++++++++*******....++++++++++++++++++
+++++++++++++++++++++*****...+++++++++++++++++++
++++++++++++++++++++++++**.+++++++++++++++++++++
++++++++++++++++++++++++++++++++++++++++++++++++
++++++++++++++++++++++++++++++++++++++++++++++++
```

Las piezas:

- Una `three.Box` va de la esquina `lo` a la `hi`; el tercer campo es su material (un
  número que tu sombreador interpreta como quiera) y el cuarto, cada cuántos
  metros se repite la textura.
- La `three.Camera` tiene posición, `yaw` (girar a los lados), `pitch` (mirar arriba o
  abajo) y el ángulo de visión horizontal, en radianes.
- El sombreador recibe un `three.Fragment`: qué triángulo se ve en ese píxel (`tri`, o
  -1 si no hay ninguno), su `material`, el punto del mundo (`pos`), la `normal`
  de la cara, la distancia (`depth`) y las coordenadas de textura (`u`, `v`).

`three.draw3d` recorta los triángulos que cruzan la cámara, descarta las caras de
espaldas, parte la pantalla en bloques y, en cada píxel, se queda con el
triángulo más cercano. Todo son `map`, así que corre en todos los núcleos. Con
eso se puede hacer bastante: [`examples/bastion/`](../examples/bastion/) es un
juego de disparos estilo Quake con texturas, luces con sombras, enemigos y HUD.

## 3D en la tarjeta gráfica: sandstorm

`three` dibuja con el procesador: cada píxel lo calcula una función tuya, repartida
entre los núcleos. Es simple y se puede probar sin ventana, pero el costo crece con
la cantidad de píxeles, y por eso Bastión usa una resolución baja.

`use sandstorm` dibuja con la **tarjeta gráfica** (la GPU), que está hecha para eso:
la ventana se ve a su resolución real y con miles de triángulos. `sandstorm` se usa
junto con `three` y `graphics`: la cámara (`three.Camera`) y las mallas salen de
`three`, y los colores y texturas (`graphics.rgb`, `graphics.image`), de `graphics`.
Por eso el ejemplo de abajo tiene los tres `use`. Tu programa sigue
siendo solo Duna, y la idea es la misma que con `Screen`: no llamas a funciones de
dibujo, escribes datos. Son dos:

- **`Gpu`**: lo que la tarjeta tiene que conocer. Las **mallas** (las formas, hechas
  de triángulos), las **texturas** (las imágenes que se pegan sobre ellas) y los
  **sombreadores** (los programas que deciden el color de cada píxel). Se escribe
  pocas veces, por ejemplo en `init`.
- **`Drawing`**: lo que se dibuja en este cuadro. Un color de fondo y una lista de
  **trazos**; cada trazo es «esta malla, con esta textura y este sombreador, en esta
  posición».

Un cubo que gira:

```duna
use sandstorm
use three
use graphics

const ancho = 320
const alto = 200

fn ajedrez(x: int, y: int) i32 = if (x / 8 + y / 8) % 2 == 0 { graphics.rgb(230, 180, 60) } else { graphics.rgb(120, 60, 30) }

arena Escena {
    data Angulo: float = 0.0
}

process girar
    on     changed(Frame)
    read   Frame
    update Angulo
= {
    Angulo = Angulo + Frame.dt
}

process dibujar
    on    changed(Angulo)
    read  Angulo
    write Drawing
= {
    let cam = sandstorm.camera_matrix(three.Camera(three.v3(0.0, 1.5, -3.0), 0.0, -0.4, 1.2), float(ancho) / float(alto))
    let modelo = sandstorm.rotation_y(Angulo)
    Drawing = Canvas(graphics.rgb(30, 40, 70), [sandstorm.basic_draw(0, 0, 0, cam, modelo, three.v3(0.3, 1.0, -0.5), graphics.white)])
}

process salir
    on   each(Key)
    read Key
= {
    if Key == "esc" { exit() }
}

init {
    window("Un cubo en la GPU", ancho, alto)
    Gpu = GpuResources([sandstorm.cube_mesh()], [sandstorm.texture_of(graphics.image(32, 32, ajedrez), false)], [sandstorm.basic_shader()])
    load Escena
    start girar
    start dibujar
    start salir
}
```

Las piezas:

- `GpuResources(meshes, textures, shaders)` son tres listas. Aquí, un cubo, una
  textura de ajedrez hecha con `graphics.image` (como en `graphics`) y el sombreador que trae
  la biblioteca, con textura y una luz.
- `sandstorm.basic_draw(0, 0, 0, ...)` usa el sombreador 0, la malla 0 y la textura 0: los
  trazos se refieren a lo que hay en `Gpu` por su **posición** en cada lista. Después
  van la cámara, el **modelo** (dónde está y cómo está girado el objeto), de dónde
  viene la luz y un color que tiñe la textura.
- Las posiciones y los giros son **matrices**, listas de 16 números. No hace falta
  entenderlas para usarlas: `sandstorm.camera_matrix` sale de una `three.Camera` de `three`, y
  `sandstorm.translation_matrix`, `sandstorm.rotation_y` y `sandstorm.scale_matrix` mueven, giran y agrandan.
  `sandstorm.matrix_mul(a, b)` junta dos: primero `b`, después `a`.
- `ancho` y `alto` siguen siendo el tamaño de `Screen`, pero la tarjeta dibuja
  con todos los píxeles de la ventana. Si además escribes `Screen`, se dibuja
  encima, y los píxeles `sandstorm.transparent` dejan ver el 3D: así se hace el marcador.

Para mallas más grandes, `sandstorm.mesh_of_boxes` arma una sola malla con muchas cajas de
`three`, como los niveles de Bastión. [`examples/sandstorm/cubos.duna`](../examples/sandstorm/cubos.duna)
mueve la cámara con WASD entre 49 cubos y muestra los cuadros por segundo con
`Screen`.

### Transparencias y copias

Un color puede ser **transparente**: `sandstorm.with_transparency(c, 0.5)` es el color `c` a
medias, y `sandstorm.transparent`, invisible. Si el tinte de `sandstorm.basic_draw` es transparente,
el objeto también: sirve para vidrio, agua o un fantasma. La tarjeta dibuja primero
todo lo opaco y después lo transparente, en el orden de la lista; si dos objetos
transparentes se tapan, pon primero el más lejano. Para fuego o chispas, que suman
su luz a lo que hay detrás, cambia la mezcla: `basic_draw(...) with { blend:
sandstorm.blend_add }`.

Para dibujar **muchas veces la misma malla**, como un bosque, una multitud o
partículas, no hace falta un trazo por objeto: `sandstorm.instanced_draw` dibuja todas las
copias de una vez, y la tarjeta las reparte entre sus miles de núcleos. Cada
`sandstorm.Instance` tiene su posición, su giro, su escala y su color:

```duna-fragmento
// Cada cubo sube y baja con una ola, y gira.
fn cubo(i: int, t: float) sandstorm.Instance = {
    let x = float(i % 20 - 10) * 2.0
    let z = float(i / 20) * 2.0
    let y = -0.3 + 0.5 * sin(t * 1.5 + x * 0.4 + z * 0.3)
    sandstorm.Instance(three.v3(x, y, z), t * 0.5 + float(i), three.v3(1.0, 1.0, 1.0), graphics.rgb(255, 230 - i / 2, 200 + i % 50))
}
```

```duna-fragmento
    let cubos = sandstorm.instanced_draw(0, 0, 0, cam, sandstorm.identity_matrix(), range(400) |> map(i => cubo(i, J.t)), luz, graphics.white)
    let agua_m = sandstorm.matrix_mul(sandstorm.translation_matrix(three.v3(0.0, -0.4, 15.0)), sandstorm.scale_matrix(three.v3(44.0, 0.05, 50.0)))
    let agua = sandstorm.basic_draw(0, 0, 1, cam, agua_m, luz, sandstorm.with_transparency(graphics.rgb(60, 130, 210), 0.55))
    Drawing = Canvas(graphics.rgb(40, 50, 80), [piso, cubos, agua])
```

Son 400 cubos que flotan en un agua transparente: tres trazos en total. El programa
completo es [`examples/sandstorm/cubos.duna`](../examples/sandstorm/cubos.duna).

### Tus propios sombreadores

Un sombreador son dos programas cortos que corren en la tarjeta: uno ubica cada
vértice en la pantalla y el otro da el color de cada píxel. Se escriben en **GLSL**,
el lenguaje de OpenGL, dentro de un texto entre comillas invertidas `` `...` ``, que
puede ocupar varias líneas (capítulo 2). Este pinta cada cara según hacia dónde mira:

```duna-fragmento
fn colores() Shader = Shader(`
layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 normal;
uniform mat4 camara;
uniform mat4 modelo;
out vec3 n;

void main() {
    n = mat3(modelo) * normal;
    gl_Position = camara * modelo * vec4(pos, 1.0);
}
`, `
in vec3 n;
out vec4 color;

void main() {
    color = vec4(normalize(n) * 0.5 + 0.5, 1.0);
}
`, ["camara", "modelo"])
```

La lista del final dice en qué orden llegan los valores de cada trazo. Si
`colores()` es el segundo sombreador de `Gpu`, un trazo que lo usa es
`Draw(shader: 1, mesh: 0, values: cam + modelo)`: el sombreador 1, la malla 0
y los 16 números de la cámara seguidos de los 16 del modelo (`+` une dos listas).
Los campos que no se nombran valen cero, y cero es siempre lo más simple: sin
texturas, opaco, una sola copia.
[`ejemplos/cubos_gpu.duna`](ejemplos/cubos_gpu.duna) dibuja un cubo con cada
sombreador. Las
mallas de `three` traen en cada vértice la posición (`location = 0`), la normal (`1`),
las coordenadas de textura (`2`), el segundo par de coordenadas (`3`) y el material
(`4`).

El compilador de Duna no revisa el GLSL: lo compila la tarjeta cuando el programa
escribe `Gpu`.
Si tiene un error, el programa sigue, muestra el mensaje de OpenGL y no dibuja lo
que usa ese sombreador. Con `--live` puedes corregirlo y guardar.

### Dibujar en texturas

Hasta ahora todo se dibuja directo en la ventana. A veces conviene dibujar primero
en una **textura** y después usarla: para un efecto sobre toda la imagen (un
monitor antiguo, un desenfoque), un espejo, una cámara de seguridad que se ve en
una pantalla del juego, o para dibujar a baja resolución y agrandar.

Una textura sin píxeles es un **destino**: la tarjeta puede dibujar en ella.
`sandstorm.target_texture(80, 50, false)` arma una de 80 × 50 píxeles nítidos. Lo
que se dibuja en un destino va en el dato del sistema **`Passes`**, una lista de
**pasadas**: cada `Pass` dice en qué textura dibuja, con qué fondo y qué trazos,
igual que `Drawing`. Las pasadas se dibujan antes que `Drawing`, así que sus
trazos ya pueden usar esa textura:

```duna-fragmento
    Passes = [Pass(1, graphics.rgb(30, 30, 30), [cubo])]
    Drawing = Canvas(graphics.black, [Draw(shader: 1, mesh: 1, textures: [1])])
```

El cubo se dibuja en la textura 1, y la ventana muestra esa textura de borde a
borde con `sandstorm.screen_mesh()`, una malla que cubre todo, y un sombreador
hecho con `sandstorm.screen_shader`. Su sombreador de píxeles recibe `coord`, dónde
está el píxel (de 0, 0 arriba a la izquierda a 1, 1), y lee la textura con
`texture`:

```duna-fragmento
void main() {
    vec3 c = texture(texture0, coord).rgb;
    float brillo = dot(c, vec3(0.3, 0.6, 0.1));
    float linea = 0.7 + 0.3 * sin(coord.y * 50.0 * 6.2832);
    color = vec4(vec3(0.2, 1.0, 0.3) * brillo * linea, 1.0);
}
```

Como la textura es de 80 × 50, el cubo se ve con píxeles grandes, y el sombreador
lo pinta de verde con líneas, como un monitor antiguo. El programa completo es
[`ejemplos/monitor_gpu.duna`](ejemplos/monitor_gpu.duna), y
[`examples/sandstorm/retro.duna`](../examples/sandstorm/retro.duna) usa dos pasadas:
una cámara desde arriba que se ve en un monitor dentro de la escena. Un trazo no
puede usar la textura en la que está dibujando: el programa se detiene y lo dice.

## Cómo organizar un juego

Con gráficos es fácil terminar con todo mezclado en un proceso enorme. Lo que
funciona bien en Duna es separar en tres partes:

1. **El estado** en una arena: todo lo que cambia de un cuadro al siguiente.
2. **La lógica** en funciones puras: el estado siguiente a partir del estado
   actual, las teclas y `dt`, y los píxeles a partir del estado.
3. **Los procesos**, cortos, que solo conectan los datos del sistema con esas
   funciones.

[`ejemplos/atrapa_logica.duna`](ejemplos/atrapa_logica.duna) es un juego mínimo
hecho así: mueves un cuadrado con WASD y atrapas un punto. La simulación es una
función pura:

```duna-fragmento
fn mover(j: Juego, teclas: []string, dt: float) Juego = {
    let x = min(max(j.x + eje(teclas, "d", "a") * velocidad * dt, 0.0), float(ancho - 8))
    let y = min(max(j.y + eje(teclas, "s", "w") * velocidad * dt, 0.0), float(alto - 8))
    let atrapo = abs(x + 4.0 - float(j.ox)) < 6.0 and abs(y + 4.0 - float(j.oy)) < 6.0
    if atrapo { Juego(x, y, j.puntos + 1, punto_x(j.puntos + 1), punto_y(j.puntos + 1)) } else { j with { x: x, y: y } }
}
```

Y [`ejemplos/atrapa.duna`](ejemplos/atrapa.duna), el programa con ventana, no
tiene más que tres procesos cortos: `jugar` y `dibujar`, que son estos, y
`salir`, que termina con Esc como en el primer ejemplo del capítulo:

```duna-fragmento
process jugar
    on     changed(Frame)
    read   Frame, Keys
    update J
= {
    J = logica.mover(J, Keys, Frame.dt)
}

process dibujar
    on    changed(J)
    read  J
    write Screen
= {
    Screen = logica.cuadro(J)
}
```

La recompensa es que el juego se puede probar sin ventana:
[`ejemplos/atrapa_prueba.duna`](ejemplos/atrapa_prueba.duna) juega 60 cuadros con
teclas inventadas y revisa el resultado.

```duna-fragmento
fn teclas(k: int) []string = if k < 22 { ["a", "w"] } else if k < 38 { ["a"] } else { [] }

init {
    let j = range(60) |> fold(logica.juego_inicial(), (j, k) => logica.mover(j, teclas(k), 1.0 / 60.0))
```

```text
$ dunac run atrapa_prueba.duna
x 25, y 16, puntos 1, próximo punto en 63, 41
16000 píxeles; el centro del jugador es amarillo: true
```

## Cambiar el juego mientras corre (experimental)

Ajustar un juego es probar mucho: un poco más de velocidad, otro color. Cerrar,
compilar y volver a llegar al mismo lugar cada vez cansa. Con `--live`, `dunac`
vigila tus archivos y, al guardar uno, sigue con el código nuevo **sin perder el
estado**:

```text
$ dunac run --live atrapa.duna
[live] vigilando 3 archivos: guarda uno para recargar (experimental)
[live] recompilando...
[live] recargado
```

Cambia `velocidad` en `atrapa_logica.duna`, guarda, y el cuadrado sigue donde
estaba, con los mismos puntos, pero más rápido. Funciona por lo que separamos en
la sección anterior: el estado vive en las arenas y la lógica no guarda nada, así
que se puede cambiar una sin tocar la otra.

Lo que conviene saber:

- Se conservan las arenas que escriben los procesos; las demás se recalculan.
  Por eso cambiar `juego_inicial()` no tiene efecto: `J` ya existe.
- Si cambias un `type`, los campos se emparejan por nombre: uno nuevo empieza en
  cero y uno quitado se descarta.
- La ventana se cierra y se vuelve a abrir, porque `init` corre de nuevo.
- Si el código nuevo tiene errores, `dunac` los muestra y sigue la versión
  anterior.

Es una función experimental: puede cambiar, y por ahora no funciona en Windows.

## Ejercicios

1. Sin ventana: escribe `fn pixel(x: int, y: int) string` que devuelva `"#"` si
   el punto está a una distancia entre 6 y 9 del centro de un área de 24 × 12, y
   `"."` si no. Imprime el área. Como los caracteres de la terminal son el doble
   de altos que de anchos, multiplica la distancia vertical por 2.
   ([solución](soluciones/14-anillo.duna))
2. Agrega a la escena 3D una segunda caja, más chica, encima de la primera, y
   mueve la cámara para verla desde el otro lado. ([solución](soluciones/14-torre.duna))
3. Con sandstorm: agrega al cubo que gira un piso hecho con `sandstorm.mesh_of_boxes` y una
   segunda textura, y un marcador con `Screen` que diga cuántas vueltas dio.
   (Sin solución.)
4. Con ventana: agrega a Atrapa un tiempo límite de 30 segundos que se vea en el
   marcador, y que al terminar el cuadrado no se mueva más. Pruébalo primero con
   `atrapa_prueba.duna`, sin ventana, y después juega con `--live` para ajustar
   el tiempo. (Sin solución: hay muchas formas.)

Siguiente: [Proyecto final: el juego de la vida](15-proyecto-final.md).
