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
juego de 160 × 100 se ve nítido, con píxeles grandes. A partir de ahí hay cuatro
datos nuevos:

| Dato | Contenido |
|---|---|
| `Frame: FrameInfo` | se publica una vez por cuadro del monitor: `{ number: int, dt: float }`; `dt` son los segundos desde el anterior |
| `Screen: []i32` | la **escribe el programa**: ancho × alto colores, fila por fila |
| `Keys: []string` | las teclas apretadas en este momento |
| `Mouse: MouseState` | `{ x, y, dx, dy: float, left, right, middle: bool, wheel: int }` |

Este programa pinta un degradé que se mueve con el tiempo y se aclara cerca del
ratón:

```duna
use graphics

fn ancho() int = 160
fn alto() int = 100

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
    Screen = range(ancho() * alto()) |> map(i => pixel(i % ancho(), i / ancho(), T, Mouse))
}

fn pixel(x: int, y: int, t: float, r: MouseState) i32 = {
    let ola = 0.5 + 0.5 * sin(float(x) / 20.0 + t * 2.0)
    let dx = float(x) - r.x
    let dy = float(y) - r.y
    let luz = max(1.0 - sqrt(dx * dx + dy * dy) / 40.0, 0.0)
    rgbf(0.2 + 0.6 * luz, 0.1 + 0.3 * ola + 0.5 * luz, 0.4 + 0.4 * ola)
}

process salir
    on   each(Key)
    read Key
= {
    if Key == "esc" { exit() }
}

init {
    window("Mi primera ventana", ancho(), alto())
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

fn fila(t: Text, y: int) string = range(text_width(t.n, 1)) |> map(x => if in_text(t, x, y) { "#" } else { "." }) |> join("")

init {
    let t = text("¡Hola!", 0, 0, 1, white())
    print(range(text_height(1)) |> map(y => fila(t, y)) |> join("\n"))
    let violeta = mix_color(rgb(255, 0, 0), rgb(0, 0, 255), 0.5)
    print(red(violeta), green(violeta), blue(violeta))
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

`text` devuelve un `Text`, que guarda el texto ya convertido en puntos y su
posición, escala y color. Su campo `t.n` es la cantidad de caracteres: por eso
`text_width(t.n, 1)` da el ancho en píxeles del texto, y `fila` recorre esa
cantidad de columnas.

## La biblioteca graphics

`use graphics` trae lo básico para dibujar en 2D:

- **Colores.** Un color es un `i32` con la forma `0xRRGGBB`. `rgb(r, g, b)` va
  de 0 a 255 y `rgbf` de 0.0 a 1.0; `red`, `green` y `blue` lo desarman.
  `mix_color(a, b, t)`, `scale_color(c, k)` y `add_color(a, b)` sirven
  para sombras, luces y transparencias.
- **Imágenes.** `image(ancho, alto, f)` crea una `Image` llamando a
  `f(x, y)` por cada píxel: así se generan texturas con código. `sample(img,
  u, v)` lee el color en las coordenadas `u` y `v` (de 0 a 1, y se repiten).
- **Texto.** `text(s, x, y, escala, color)` prepara un texto con una fuente de
  5 × 7 píxeles que tiene ñ, ¿ y ¡ (las vocales con tilde salen sin tilde). `in_text(t, x, y)` dice si el
  píxel `(x, y)` cae sobre una letra, y `over_text(t, x, y, fondo)` da su
  color: el del texto si cae encima y `fondo` si no. `text_width(n, escala)` y
  `text_height(escala)` miden un texto de `n` caracteres. Las letras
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

## 3D con three

`use three` dibuja en 3D por software: le das triángulos, una cámara y una
función que decide el color de cada píxel, y devuelve los píxeles. Los
triángulos se arman fácil con cajas: `box_triangles`. Esta escena es una
caja sobre un piso, dibujada en 48 × 20 caracteres:

```duna
use three
use graphics

fn ancho() int = 48
fn alto() int = 20

// Cuánta luz recibe cada punto: depende del ángulo entre su cara y la luz.
fn sombrear(f: Fragment) i32 = if f.tri < 0 { black() } else {
    let luz = normalize(v3(-0.8, 0.5, -0.6))
    let k = 0.15 + 0.85 * max(dot(f.normal, luz), 0.0)
    rgbf(k, k, k)
}

fn caracter(c: i32) string = {
    let tonos = " .:-=+*#%@"
    tonos[min(red(c) * len(tonos) / 256, len(tonos) - 1)]
}

fn fila(px: []i32, y: int) string = range(ancho()) |> map(x => caracter(px[y * ancho() + x])) |> join("")

init {
    let caja = Box(v3(-1.0, 0.0, -1.0), v3(1.0, 2.0, 1.0), 1, 1.0)
    let piso = Box(v3(-4.0, -0.2, -4.0), v3(4.0, 0.0, 4.0), 1, 1.0)
    let cam = Camera(v3(3.0, 3.0, -4.5), -0.6, -0.4, 1.2)
    let px = draw3d(box_triangles([caja, piso]), cam, ancho(), alto(), sombrear)
    print(range(alto()) |> map(y => fila(px, y)) |> join("\n"))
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

- Una `Box` va de la esquina `lo` a la `hi`; el tercer campo es su material (un
  número que tu sombreador interpreta como quiera) y el cuarto, cada cuántos
  metros se repite la textura.
- La `Camera` tiene posición, `yaw` (girar a los lados), `pitch` (mirar arriba o
  abajo) y el ángulo de visión horizontal, en radianes.
- El sombreador recibe un `Fragment`: qué triángulo se ve en ese píxel (`tri`, o
  -1 si no hay ninguno), su `material`, el punto del mundo (`pos`), la `normal`
  de la cara, la distancia (`depth`) y las coordenadas de textura (`u`, `v`).

`draw3d` recorta los triángulos que cruzan la cámara, descarta las caras de
espaldas, parte la pantalla en bloques y, en cada píxel, se queda con el
triángulo más cercano. Todo son `map`, así que corre en todos los núcleos. Con
eso se puede hacer bastante: [`examples/bastion/`](../examples/bastion/) es un
juego de disparos estilo Quake con texturas, luces con sombras, enemigos y HUD.

## 3D en la tarjeta gráfica: sandstorm

`three` dibuja con el procesador: cada píxel lo calcula una función tuya, repartida
entre los núcleos. Es simple y se puede probar sin ventana, pero el costo crece con
la cantidad de píxeles, y por eso Bastión usa una resolución baja.

`use sandstorm` dibuja con la **tarjeta gráfica** (la GPU), que está hecha para eso:
la ventana se ve a su resolución real y con miles de triángulos. `use sandstorm`
trae también `three` y `graphics`, porque las usa: por eso el ejemplo de abajo
puede usar `Camera` y `v3` de `three`, y `rgb`, `image` y `white` de `graphics`,
sin escribir sus `use`. Tu programa sigue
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

fn ancho() int = 320
fn alto() int = 200

fn ajedrez(x: int, y: int) i32 = if (x / 8 + y / 8) % 2 == 0 { rgb(230, 180, 60) } else { rgb(120, 60, 30) }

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
    let cam = camera_matrix(Camera(v3(0.0, 1.5, -3.0), 0.0, -0.4, 1.2), float(ancho()) / float(alto()))
    let modelo = rotation_y(Angulo)
    Drawing = Canvas(rgb(30, 40, 70), [basic_draw(0, 0, 0, cam, modelo, v3(0.3, 1.0, -0.5), white())])
}

process salir
    on   each(Key)
    read Key
= {
    if Key == "esc" { exit() }
}

init {
    window("Un cubo en la GPU", ancho(), alto())
    Gpu = GpuResources([cube_mesh()], [texture_of(image(32, 32, ajedrez), false)], [basic_shader()])
    load Escena
    start girar
    start dibujar
    start salir
}
```

Las piezas:

- `GpuResources(meshes, textures, shaders)` son tres listas. Aquí, un cubo, una
  textura de ajedrez hecha con `image` (como en `graphics`) y el sombreador que trae
  la biblioteca, con textura y una luz.
- `basic_draw(0, 0, 0, ...)` usa el sombreador 0, la malla 0 y la textura 0: los
  trazos se refieren a lo que hay en `Gpu` por su **posición** en cada lista. Después
  van la cámara, el **modelo** (dónde está y cómo está girado el objeto), de dónde
  viene la luz y un color que tiñe la textura.
- Las posiciones y los giros son **matrices**, listas de 16 números. No hace falta
  entenderlas para usarlas: `camera_matrix` sale de una `Camera` de `three`, y
  `translation_matrix`, `rotation_y` y `scale_matrix` mueven, giran y agrandan.
  `matrix_mul(a, b)` junta dos: primero `b`, después `a`.
- `ancho()` y `alto()` siguen siendo el tamaño de `Screen`, pero la tarjeta dibuja
  con todos los píxeles de la ventana. Si además escribes `Screen`, se dibuja
  encima, y los píxeles `transparent()` dejan ver el 3D: así se hace el marcador.

Para mallas más grandes, `mesh_of_boxes` arma una sola malla con muchas cajas de
`three`, como los niveles de Bastión. [`examples/sandstorm/cubos.duna`](../examples/sandstorm/cubos.duna)
mueve la cámara con WASD entre 49 cubos y muestra los cuadros por segundo con
`Screen`.

### Transparencias y copias

Un color puede ser **transparente**: `with_transparency(c, 0.5)` es el color `c` a
medias, y `transparent()`, invisible. Si el tinte de `basic_draw` es transparente,
el objeto también: sirve para vidrio, agua o un fantasma. La tarjeta dibuja primero
todo lo opaco y después lo transparente, en el orden de la lista; si dos objetos
transparentes se tapan, pon primero el más lejano. Para fuego o chispas, que suman
su luz a lo que hay detrás, cambia la mezcla: `basic_draw(...) with { blend:
blend_add() }`.

Para dibujar **muchas veces la misma malla**, como un bosque, una multitud o
partículas, no hace falta un trazo por objeto: `instanced_draw` dibuja todas las
copias de una vez, y la tarjeta las reparte entre sus miles de núcleos. Cada
`Instance` tiene su posición, su giro, su escala y su color:

```duna-fragmento
// Cada cubo sube y baja con una ola, y gira.
fn cubo(i: int, t: float) Instance = {
    let x = float(i % 20 - 10) * 2.0
    let z = float(i / 20) * 2.0
    let y = -0.3 + 0.5 * sin(t * 1.5 + x * 0.4 + z * 0.3)
    Instance(v3(x, y, z), t * 0.5 + float(i), v3(1.0, 1.0, 1.0), rgb(255, 230 - i / 2, 200 + i % 50))
}
```

```duna-fragmento
    let cubos = instanced_draw(0, 0, 0, cam, identity_matrix(), range(400) |> map(i => cubo(i, J.t)), luz, white())
    let agua_m = matrix_mul(translation_matrix(v3(0.0, -0.4, 15.0)), scale_matrix(v3(44.0, 0.05, 50.0)))
    let agua = basic_draw(0, 0, 1, cam, agua_m, luz, with_transparency(rgb(60, 130, 210), 0.55))
    Drawing = Canvas(rgb(40, 50, 80), [piso, cubos, agua])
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
    let x = min(max(j.x + eje(teclas, "d", "a") * velocidad() * dt, 0.0), float(ancho() - 8))
    let y = min(max(j.y + eje(teclas, "s", "w") * velocidad() * dt, 0.0), float(alto() - 8))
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
    J = mover(J, Keys, Frame.dt)
}

process dibujar
    on    changed(J)
    read  J
    write Screen
= {
    Screen = cuadro(J)
}
```

La recompensa es que el juego se puede probar sin ventana:
[`ejemplos/atrapa_prueba.duna`](ejemplos/atrapa_prueba.duna) juega 60 cuadros con
teclas inventadas y revisa el resultado.

```duna-fragmento
fn teclas(k: int) []string = if k < 22 { ["a", "w"] } else if k < 38 { ["a"] } else { [] }

init {
    let j = range(60) |> fold(juego_inicial(), (j, k) => mover(j, teclas(k), 1.0 / 60.0))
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

Cambia `velocidad()` en `atrapa_logica.duna`, guarda, y el cuadrado sigue donde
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
3. Con sandstorm: agrega al cubo que gira un piso hecho con `mesh_of_boxes` y una
   segunda textura, y un marcador con `Screen` que diga cuántas vueltas dio.
   (Sin solución.)
4. Con ventana: agrega a Atrapa un tiempo límite de 30 segundos que se vea en el
   marcador, y que al terminar el cuadrado no se mueva más. Pruébalo primero con
   `atrapa_prueba.duna`, sin ventana, y después juega con `--live` para ajustar
   el tiempo. (Sin solución: hay muchas formas.)

Siguiente: [Proyecto final: el juego de la vida](15-proyecto-final.md).
