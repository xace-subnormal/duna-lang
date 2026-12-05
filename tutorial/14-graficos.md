# 14. Gráficos

Un juego necesita una ventana, el teclado, el ratón y una forma de dibujar 60
veces por segundo. En Duna todo eso son **datos del sistema**, como `Tecla` y
`Linea` (capítulo 11): el programa no llama a ninguna biblioteca de C ni usa
`unsafe`.

Al final del capítulo verás cómo usar la tarjeta gráfica con `sandstorm`.

Para abrir una ventana hace falta tener instalada **SDL3**: el runtime la carga
recién al abrirla, así que compilar no la necesita y los programas sin ventana
tampoco. En Void: `xbps-install SDL3`; en Debian y Ubuntu: `libsdl3-0`; en
MSYS2: `mingw-w64-ucrt-x86_64-sdl3`.

## Una ventana

`ventana(titulo, ancho, alto)` abre una ventana con ese tamaño en píxeles. El
runtime la agranda al mayor múltiplo entero que entre en el monitor, así que un
juego de 160 × 100 se ve nítido, con píxeles grandes. A partir de ahí hay cuatro
datos nuevos:

| Dato | Contenido |
|---|---|
| `Cuadro: Fotograma` | se publica una vez por cuadro del monitor: `{ numero: int, dt: float }`; `dt` son los segundos desde el anterior |
| `Pantalla: []i32` | la **escribe el programa**: ancho × alto colores, fila por fila |
| `Teclas: []string` | las teclas apretadas en este momento |
| `Raton: EstadoRaton` | `{ x, y, dx, dy: float, izquierdo, derecho, medio: bool, rueda: int }` |

Este programa pinta un degradé que se mueve con el tiempo y se aclara cerca del
ratón:

```duna
use grafico

fn ancho() int = 160
fn alto() int = 100

arena Escena {
    data T: float = 0.0
}

process avanzar
    on     changed(Cuadro)
    read   Cuadro
    update T
= {
    T = T + Cuadro.dt
}

process dibujar
    on    changed(T)
    read  T, Raton
    write Pantalla
= {
    Pantalla = range(ancho() * alto()) |> map(i => pixel(i % ancho(), i / ancho(), T, Raton))
}

fn pixel(x: int, y: int, t: float, r: EstadoRaton) i32 = {
    let ola = 0.5 + 0.5 * sin(float(x) / 20.0 + t * 2.0)
    let dx = float(x) - r.x
    let dy = float(y) - r.y
    let luz = max(1.0 - sqrt(dx * dx + dy * dy) / 40.0, 0.0)
    rgbf(0.2 + 0.6 * luz, 0.1 + 0.3 * ola + 0.5 * luz, 0.4 + 0.4 * ola)
}

process salir
    on   each(Tecla)
    read Tecla
= {
    if Tecla == "esc" { exit() }
}

init {
    ventana("Mi primera ventana", ancho(), alto())
    load Escena
    start avanzar
    start dibujar
    start salir
}
```

Fíjate en el bucle del juego: no hay ninguno. `Cuadro` cambia una vez por cuadro
del monitor; eso despierta a `avanzar`, que cambia `T`; eso despierta a
`dibujar`, que escribe `Pantalla`; y el runtime muestra `Pantalla` cuando cambia.
Es el mismo modelo de datos y procesos de los capítulos 7 y 8, con otra fuente de
eventos. Cerrar la ventana termina el programa.

Si `Pantalla` no tiene exactamente ancho × alto elementos, el programa falla con
un mensaje que dice cuántos tiene y cuántos debería tener.

## Dibujar es calcular

Cada píxel es una función pura de su posición y de los datos: `pixel(x, y, t,
r)`. Por eso `Pantalla` se calcula con un `map`, y como vimos en el capítulo 9,
un `map` grande se reparte entre todos los núcleos. No hay que hacer nada para
que el dibujo sea paralelo.

Para los gráficos hay cinco funciones matemáticas incluidas, además de `sqrt` y
`abs`: `sin`, `cos`, `tan`, `atan2(y, x)` y `floor`.

Que el dibujo sea una función pura tiene otra ventaja: se puede probar sin
ventana. Este programa usa la fuente de [`lib/grafico`](../lib/grafico.duna) y,
en vez de mandar los píxeles a la pantalla, los imprime con `#` y `.`:

```duna
use grafico

fn fila(t: Texto, y: int) string = range(ancho_texto(t.n, 1)) |> map(x => if en_texto(t, x, y) { "#" } else { "." }) |> join("")

init {
    let t = texto("¡Hola!", 0, 0, 1, blanco())
    print(range(alto_texto(1)) |> map(y => fila(t, y)) |> join("\n"))
    let violeta = mezclar_color(rgb(255, 0, 0), rgb(0, 0, 255), 0.5)
    print(rojo(violeta), verde(violeta), azul(violeta))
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

## La biblioteca grafico

`use grafico` trae lo básico para dibujar en 2D:

- **Colores.** Un color es un `i32` con la forma `0xRRGGBB`. `rgb(r, g, b)` va
  de 0 a 255 y `rgbf` de 0.0 a 1.0; `rojo`, `verde` y `azul` lo desarman.
  `mezclar_color(a, b, t)`, `escalar_color(c, k)` y `sumar_color(a, b)` sirven
  para sombras, luces y transparencias.
- **Imágenes.** `imagen(ancho, alto, f)` crea una `Imagen` llamando a
  `f(x, y)` por cada píxel: así se generan texturas con código. `muestrear(img,
  u, v)` lee el color en las coordenadas `u` y `v` (de 0 a 1, y se repiten).
- **Texto.** `texto(s, x, y, escala, color)` prepara un texto con una fuente de
  5 × 7 píxeles que tiene acentos, ñ, ¿ y ¡. `en_texto(t, x, y)` dice si el
  píxel `(x, y)` cae sobre una letra, y `sobre_texto(t, x, y, fondo)` da su
  color: el del texto si cae encima y `fondo` si no. `ancho_texto(n, escala)` y
  `alto_texto(escala)` miden un texto de `n` caracteres. Las letras
  minúsculas se dibujan como mayúsculas.

Prepara los textos **una vez por cuadro**, fuera del `map`, y pásalos a la
función de cada píxel. Si los preparas dentro, se calculan una vez por píxel.

## Teclado y ratón

Hay dos formas de leer el teclado, y sirven para cosas distintas:

- `Teclas` dice qué está apretado **ahora**. Es lo que sirve para moverse:
  mientras `"w"` esté en la lista, el personaje avanza. Los nombres son de la
  posición física de la tecla (en un teclado francés, la tecla de la W también es
  `"w"`), y los especiales son `"espacio"`, `"shift"`, `"ctrl"`, `"alt"`, `"esc"`,
  `"enter"` y las flechas.
- `Tecla` llega **una vez por pulsación**, con `on each(Tecla)`, igual que en la
  terminal. Es lo que sirve para acciones: pausar, saltar, escribir. Con una
  ventana abierta, las teclas vienen de la ventana.

`Raton` tiene la posición en píxeles de tu `Pantalla` (no de la ventana
agrandada), cuánto se movió desde el cuadro anterior (`dx`, `dy`), los botones y
la rueda. `capturar_raton(true)` esconde el cursor y lo deja fijo, para mirar
alrededor como en un juego en primera persona: ahí solo importan `dx` y `dy`.

## 3D con tres

`use tres` dibuja en 3D por software: le das triángulos, una cámara y una
función que decide el color de cada píxel, y devuelve los píxeles. Los
triángulos se arman fácil con cajas: `triangulos_de_cajas`. Esta escena es una
caja sobre un piso, dibujada en 48 × 20 caracteres:

```duna
use tres
use grafico

fn ancho() int = 48
fn alto() int = 20

// Cuánta luz recibe cada punto: depende del ángulo entre su cara y la luz.
fn sombrear(f: Fragmento) i32 = if f.tri < 0 { negro() } else {
    let luz = unitario(v3(-0.8, 0.5, -0.6))
    let k = 0.15 + 0.85 * max(punto(f.normal, luz), 0.0)
    rgbf(k, k, k)
}

fn caracter(c: i32) string = {
    let tonos = " .:-=+*#%@"
    tonos[min(rojo(c) * len(tonos) / 256, len(tonos) - 1)]
}

fn fila(px: []i32, y: int) string = range(ancho()) |> map(x => caracter(px[y * ancho() + x])) |> join("")

init {
    let caja = Caja(v3(-1.0, 0.0, -1.0), v3(1.0, 2.0, 1.0), 1, 1.0)
    let piso = Caja(v3(-4.0, -0.2, -4.0), v3(4.0, 0.0, 4.0), 1, 1.0)
    let cam = Camara(v3(3.0, 3.0, -4.5), -0.6, -0.4, 1.2)
    let px = dibujar3d(triangulos_de_cajas([caja, piso]), cam, ancho(), alto(), sombrear)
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

- Una `Caja` va de la esquina `lo` a la `hi`; el tercer campo es su material (un
  número que tu sombreador interpreta como quiera) y el cuarto, cada cuántos
  metros se repite la textura.
- La `Camara` tiene posición, `yaw` (girar a los lados), `pitch` (mirar arriba o
  abajo) y el ángulo de visión horizontal, en radianes.
- El sombreador recibe un `Fragmento`: qué triángulo se ve en ese píxel (`tri`, o
  -1 si no hay ninguno), su `material`, el punto del mundo (`pos`), la `normal`
  de la cara, la distancia (`prof`) y las coordenadas de textura (`u`, `v`).

`dibujar3d` recorta los triángulos que cruzan la cámara, descarta las caras de
espaldas, parte la pantalla en bloques y, en cada píxel, se queda con el
triángulo más cercano. Todo son `map`, así que corre en todos los núcleos. Con
eso se puede hacer bastante: [`examples/bastion/`](../examples/bastion/) es un
juego de disparos estilo Quake con texturas, luces con sombras, enemigos y HUD.

## 3D en la tarjeta gráfica: sandstorm

`tres` dibuja con el procesador: cada píxel lo calcula una función tuya, repartida
entre los núcleos. Es simple y se puede probar sin ventana, pero el costo crece con
la cantidad de píxeles, y por eso Bastión usa una resolución baja.

`use sandstorm` dibuja con la **tarjeta gráfica** (la GPU), que está hecha para eso:
la ventana se ve a su resolución real y con miles de triángulos. Tu programa sigue
siendo solo Duna, y la idea es la misma que con `Pantalla`: no llamas a funciones de
dibujo, escribes datos. Son dos:

- **`Gpu`**: lo que la tarjeta tiene que conocer. Las **mallas** (las formas, hechas
  de triángulos), las **texturas** (las imágenes que se pegan sobre ellas) y los
  **sombreadores** (los programas que deciden el color de cada píxel). Se escribe
  pocas veces, por ejemplo en `init`.
- **`Dibujo`**: lo que se dibuja en este cuadro. Un color de fondo y una lista de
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
    on     changed(Cuadro)
    read   Cuadro
    update Angulo
= {
    Angulo = Angulo + Cuadro.dt
}

process dibujar
    on    changed(Angulo)
    read  Angulo
    write Dibujo
= {
    let cam = matriz_camara(Camara(v3(0.0, 1.5, -3.0), 0.0, -0.4, 1.2), float(ancho()) / float(alto()))
    let modelo = matriz_giro_y(Angulo)
    Dibujo = Lienzo(rgb(30, 40, 70), [trazo_basico(0, 0, 0, cam, modelo, v3(0.3, 1.0, -0.5), blanco())])
}

process salir
    on   each(Tecla)
    read Tecla
= {
    if Tecla == "esc" { exit() }
}

init {
    ventana("Un cubo en la GPU", ancho(), alto())
    Gpu = RecursosGpu([malla_cubo()], [textura_de(imagen(32, 32, ajedrez), false)], [sombreador_basico()])
    load Escena
    start girar
    start dibujar
    start salir
}
```

Las piezas:

- `RecursosGpu(mallas, texturas, sombreadores)` son tres listas. Aquí, un cubo, una
  textura de ajedrez hecha con `imagen` (como en `grafico`) y el sombreador que trae
  la biblioteca, con textura y una luz.
- `trazo_basico(0, 0, 0, ...)` usa el sombreador 0, la malla 0 y la textura 0: los
  trazos se refieren a lo que hay en `Gpu` por su **posición** en cada lista. Después
  van la cámara, el **modelo** (dónde está y cómo está girado el objeto), de dónde
  viene la luz y un color que tiñe la textura.
- Las posiciones y los giros son **matrices**, listas de 16 números. No hace falta
  entenderlas para usarlas: `matriz_camara` sale de una `Camara` de `tres`, y
  `matriz_traslacion`, `matriz_giro_y` y `matriz_escala` mueven, giran y agrandan.
  `matriz_por(a, b)` junta dos: primero `b`, después `a`.
- `ancho()` y `alto()` siguen siendo el tamaño de `Pantalla`, pero la tarjeta dibuja
  con todos los píxeles de la ventana. Si además escribes `Pantalla`, se dibuja
  encima, y los píxeles `transparente()` dejan ver el 3D: así se hace el marcador.

Para mallas más grandes, `malla_de_cajas` arma una sola malla con muchas cajas de
`tres`, como los niveles de Bastión. [`examples/sandstorm/cubos.duna`](../examples/sandstorm/cubos.duna)
mueve la cámara con WASD entre 49 cubos y muestra los cuadros por segundo con
`Pantalla`.

### Transparencias y copias

Un color puede ser **transparente**: `con_transparencia(c, 0.5)` es el color `c` a
medias, y `transparente()`, invisible. Si el tinte de `trazo_basico` es transparente,
el objeto también: sirve para vidrio, agua o un fantasma. La tarjeta dibuja primero
todo lo opaco y después lo transparente, en el orden de la lista; si dos objetos
transparentes se tapan, pon primero el más lejano. Para fuego o chispas, que suman
su luz a lo que hay detrás, cambia la mezcla: `trazo_basico(...) with { mezcla:
mezcla_suma() }`.

Para dibujar **muchas veces la misma malla**, como un bosque, una multitud o
partículas, no hace falta un trazo por objeto: `trazo_copias` dibuja todas las
copias de una vez, y la tarjeta las reparte entre sus miles de núcleos. Cada
`Copia` tiene su posición, su giro, su escala y su color:

```duna-fragmento
// Cada cubo sube y baja con una ola, y gira.
fn cubo(i: int, t: float) Copia = {
    let x = float(i % 20 - 10) * 2.0
    let z = float(i / 20) * 2.0
    let y = -0.3 + 0.5 * sin(t * 1.5 + x * 0.4 + z * 0.3)
    Copia(v3(x, y, z), t * 0.5 + float(i), v3(1.0, 1.0, 1.0), rgb(255, 230 - i / 2, 200 + i % 50))
}
```

```duna-fragmento
    let cubos = trazo_copias(0, 0, 0, cam, matriz_identidad(), range(400) |> map(i => cubo(i, J.t)), luz, blanco())
    let agua_m = matriz_por(matriz_traslacion(v3(0.0, -0.4, 15.0)), matriz_escala(v3(44.0, 0.05, 50.0)))
    let agua = trazo_basico(0, 0, 1, cam, agua_m, luz, con_transparencia(rgb(60, 130, 210), 0.55))
    Dibujo = Lienzo(rgb(40, 50, 80), [piso, cubos, agua])
```

Son 400 cubos que flotan en un agua transparente: tres trazos en total. El programa
completo es [`examples/sandstorm/cubos.duna`](../examples/sandstorm/cubos.duna).

### Tus propios sombreadores

Un sombreador son dos programas cortos que corren en la tarjeta: uno ubica cada
vértice en la pantalla y el otro da el color de cada píxel. Se escriben en **GLSL**,
el lenguaje de OpenGL, dentro de un texto entre comillas invertidas `` `...` ``, que
puede ocupar varias líneas (capítulo 2). Este pinta cada cara según hacia dónde mira:

```duna-fragmento
fn colores() Sombreador = Sombreador(`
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
`Trazo(sombreador: 1, malla: 0, valores: cam + modelo)`: el sombreador 1, la malla 0
y los 16 números de la cámara seguidos de los 16 del modelo (`+` une dos listas).
Los campos que no se nombran valen cero, y cero es siempre lo más simple: sin
texturas, opaco, una sola copia.
[`ejemplos/cubos_gpu.duna`](ejemplos/cubos_gpu.duna) dibuja un cubo con cada
sombreador. Las
mallas de `tres` traen en cada vértice la posición (`location = 0`), la normal (`1`),
las coordenadas de textura (`2`), el segundo par de coordenadas (`3`) y el material
(`4`).

El compilador de Duna no revisa el GLSL: lo compila la tarjeta cuando el programa
escribe `Gpu`.
Si tiene un error, el programa sigue, muestra el mensaje de OpenGL y no dibuja lo
que usa ese sombreador. Con `--vivo` puedes corregirlo y guardar.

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
    on     changed(Cuadro)
    read   Cuadro, Teclas
    update J
= {
    J = mover(J, Teclas, Cuadro.dt)
}

process dibujar
    on    changed(J)
    read  J
    write Pantalla
= {
    Pantalla = cuadro(J)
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
compilar y volver a llegar al mismo lugar cada vez cansa. Con `--vivo`, `dunac`
vigila tus archivos y, al guardar uno, sigue con el código nuevo **sin perder el
estado**:

```text
$ dunac run --vivo atrapa.duna
[vivo] vigilando 3 archivos: guarda uno para recargar (experimental)
[vivo] recompilando...
[vivo] recargado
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
3. Con sandstorm: agrega al cubo que gira un piso hecho con `malla_de_cajas` y una
   segunda textura, y un marcador con `Pantalla` que diga cuántas vueltas dio.
   (Sin solución.)
4. Con ventana: agrega a Atrapa un tiempo límite de 30 segundos que se vea en el
   marcador, y que al terminar el cuadrado no se mueva más. Pruébalo primero con
   `atrapa_prueba.duna`, sin ventana, y después juega con `--vivo` para ajustar
   el tiempo. (Sin solución: hay muchas formas.)

Siguiente: [Proyecto final: el juego de la vida](15-proyecto-final.md).
