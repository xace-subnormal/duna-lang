# 16. Un juego 3D: el leñador

En este capítulo armamos, paso a paso, un juego 3D chico: un leñador camina por una
isla y tala pinos a hachazos, con sonido y música. Al final lo empaquetamos para que
otra persona lo juegue sin instalar Duna.

Los modelos y los sonidos no se hacen con código: son de otras personas, como en
casi cualquier juego. Son de [Kenney](https://kenney.nl) y de nene (OpenGameArt), con
licencia **CC0**: se pueden usar, cambiar y publicar sin pedir permiso. Los créditos
están en [`juego3d/recursos/CREDITOS.txt`](juego3d/recursos/CREDITOS.txt).

Cada paso es un programa completo en [`juego3d/`](juego3d/), que se corre y se ve:

| Paso | Programa | Qué agrega |
|---|---|---|
| 1 | [`1-suelo.duna`](juego3d/1-suelo.duna) | cargar modelos y dibujarlos: la isla, las rocas y los pinos |
| 2 | [`2-personaje.duna`](juego3d/2-personaje.duna) | un leñador que camina con WASD, con física y animaciones |
| 3 | [`3-arboles.duna`](juego3d/3-arboles.duna) | árboles y rocas sólidos, y un hacha en la mano |
| 4 | [`4-talar.duna`](juego3d/4-talar.duna) | hachazos, árboles que caen y un marcador |
| 5 | [`5-sonido.duna`](juego3d/5-sonido.duna) | sonidos y música |
| 6 | [`duna.toml`](juego3d/duna.toml) | empaquetar el juego |

```sh
cd tutorial/juego3d
dunac run 1-suelo.duna
```

Usa lo del capítulo 14 (la ventana, `Keys`, `Screen`, `Gpu` y `Drawing`) y presenta
los módulos que hacen falta para un juego así: `gltf` (modelos 3D), `physics` y
`collide` (choques), `geom` (posiciones y giros), y `audio`, `wav` y `qoa` (sonido).
El capítulo muestra todo lo que cambia en cada paso.

Esos módulos no están en la biblioteca estándar: son un **paquete** (capítulo 12), el
motor `duna-engine`. El `duna.toml` de esta carpeta ya lo pide, y con `[replace]` usa
la copia que viene en el repositorio:

```text
[deps]
"github.com/xace-subnormal/duna-engine" = "v0.1.0"

[replace]
"github.com/xace-subnormal/duna-engine" = "../../packages/engine"
```

En un juego tuyo, en otra carpeta, no hace falta `[replace]`: basta con
`dunac pkg add github.com/xace-subnormal/duna-engine`, que lo descarga.

## Probar sin jugar

Cada paso se corre con `dunac run` y se juega con el teclado. Para comprobar un
cambio rápido, sin jugar a mano, hay tres variables de entorno:

- `DUNA_FRAMES=N` termina el programa después del cuadro `N` (hay unos 60 cuadros
  por segundo).
- `DUNA_KEYS` aprieta teclas inventadas: `desde-hasta:tecla`, con los dos cuadros
  incluidos, separados por `;`, y varias teclas a la vez con `+`. Los nombres son los
  de `Keys` (capítulo 14): `"w"`, `"e"`, `"space"`, `"esc"`.
- `DUNA_CAPTURE=archivo.ppm` guarda el último cuadro como imagen, al tamaño real de
  la ventana (que puede ser más grande que `ancho × alto`). PPM es un formato simple
  que abren GIMP y la mayoría de los visores de imágenes.

```sh
DUNA_FRAMES=300 DUNA_KEYS="20-140:w;150-152:e;190-192:e;230-232:e" DUNA_CAPTURE=final.ppm dunac run 5-sonido.duna
```

camina hacia adelante del cuadro 20 al 140, da tres hachazos y guarda el cuadro 300
en `final.ppm`: con el juego terminado, el marcador dice `TALADOS: 1 DE 8`. Sirve
desde el paso 1 (`DUNA_FRAMES=60 DUNA_CAPTURE=isla.ppm dunac run 1-suelo.duna`).

## Los recursos

```text
juego3d/
  1-suelo.duna ... 5-sonido.duna
  duna.toml
  recursos/
    bosque/       tree.glb, tree-tall.glb, tree-trunk.glb, tree-log.glb, rock-a.glb,
                  tool-axe.glb, patch-grass-large.glb y Textures/colormap.png
    personaje/    character-male-a.glb y Textures/colormap.png
    sonidos/      hachazo.wav, crujido.wav, paso.wav
    musica.qoa
```

Los modelos están en **glTF** (`.glb`), el formato que exportan Blender y casi todos
los programas de 3D. Un `.glb` puede traer adentro la imagen de su textura o, como
estos, usar una aparte: por eso cada carpeta tiene su `Textures/`, que hay que copiar
junto con los modelos. (Los dos `colormap.png` son distintos: cada paquete de Kenney
va en su propia carpeta.)

Antes de usar un modelo conviene mirarlo con `dunac gltf`, que dice su tamaño en
metros, si está parado en el suelo, qué huesos tiene y qué animaciones:

```text
$ dunac gltf recursos/bosque/tree.glb recursos/personaje/character-male-a.glb
recursos/bosque/tree.glb: 0.55 × 1.41 × 0.53 m (x × y × z), it stands on y = 0
  1 parts, 1 materials, textures: Textures/colormap.png
  no skeleton
  no animations
recursos/personaje/character-male-a.glb: 0.77 × 0.67 × 0.34 m (x × y × z), it stands on y = 0
  2 parts, 1 materials, textures: Textures/colormap.png
  a skeleton of 7 joints: root, leg-left, leg-right, torso, arm-left, arm-right, head
  32 animations: static (0.10 s), idle (1.33 s), walk (0.67 s), sprint (0.50 s), ...
```

El personaje mide 0,67 m y el pino 1,41 m: son de juguete. En el juego los
agrandamos 2,7 veces, para que el leñador mida 1,8 m. Usaremos tres de sus
animaciones: `idle` (quieto), `walk` (caminar) y `attack-melee-right` (un golpe con
la derecha). Si un modelo tiene un problema (le falta la textura, la textura es JPEG
en vez de PNG), `dunac gltf` lo dice y explica qué hacer. Para hacer tus propios
modelos en Blender, [`docs/blender.md`](../docs/blender.md) cuenta cómo exportarlos.

Los sonidos son WAV, que Duna lee con `wav`. La música es **QOA**, un formato
comprimido: en WAV pesaría cinco veces más. Para pasar un WAV a QOA no hace falta
escribir código:

```text
$ dunac qoa musica.wav
musica.qoa: 70.0 s, mono, 22050 Hz, 610 KB (the WAV had 3015 KB)
```

Con `--mono` junta los dos canales de un WAV estéreo en uno (la mitad de tamaño), y
con `-o` elige el nombre del archivo. Un sonido en OGG o MP3 se pasa antes a WAV, por
ejemplo con Audacity o `ffmpeg -i sonido.ogg sonido.wav`.

## Paso 1: la isla

[`1-suelo.duna`](juego3d/1-suelo.duna) carga los modelos y dibuja la isla con sus
rocas y sus pinos, vistos desde una cámara quieta. Aquí va completo, por partes y en
orden (en Duna el orden de las declaraciones no importa, pero así se lee mejor).
Empieza con las bibliotecas y el tamaño de la ventana:

```duna-fragmento
use "github.com/xace-subnormal/duna-engine/gltf"
use three
use graphics
use sandstorm

const ancho: int = 480
const alto: int = 270
```

### Encontrar los archivos

`read_bytes("recursos/bosque/tree.glb")` busca la ruta desde la **carpeta actual**,
la que tenías en la terminal al correr el programa: desde otra carpeta, el juego no
encontraría nada. `program_path(ruta)` da la ruta **junto al programa**: con `dunac
run`, en la carpeta del `.duna`; con un ejecutable, en la carpeta del ejecutable. Así
el juego encuentra sus archivos desde donde lo corras, y también cuando lo empaquetemos
en el paso 6.

### Cargar

Los modelos van en una lista, y una constante dice la posición de cada uno:

```duna-fragmento
const pasto: int = 0
const roca: int = 1
const arbol: int = 2
const tocon: int = 3
const persona: int = 4
const hacha: int = 5
const archivos: []string = [
    "recursos/bosque/patch-grass-large.glb",
    "recursos/bosque/rock-a.glb",
    "recursos/bosque/tree.glb",
    "recursos/bosque/tree-trunk.glb",
    "recursos/personaje/character-male-a.glb",
    "recursos/bosque/tool-axe.glb",
]
```

El paso 1 dibuja solo los tres primeros, pero los carga todos: así la lista no cambia
de un paso al siguiente. Como vimos con `dunac gltf`, son chicos:

```duna-fragmento
// Los modelos de Kenney son chicos (el personaje mide 0,67 m): se agrandan 2,7 veces.
const tamaño: float = 2.7
const tamaño_isla: float = 25.0
```

Leer archivos es un efecto, así que lo hace un proceso al empezar:

```duna-fragmento
process cargar
    on    start
    write R, Gpu
= {
    let modelos = archivos |> map(n => {
        let src = try read_bytes(program_path(n))
        try gltf.open(n, src, gltf.needs(n, src) |> map(f => (f, try read_bytes(program_path(f)))))
    })
    let r = try gltf.resources(modelos)
    R = r
    Gpu = r.gpu
}
```

Por cada archivo:

- `gltf.needs(n, src)` dice qué otros archivos pide el modelo (aquí, su textura,
  `recursos/bosque/Textures/colormap.png`), con la ruta junto al modelo. El proceso
  los lee también, en pares `(nombre, bytes)`.
- `gltf.open(n, src, otros)` arma el modelo (un `gltf.Model`) con esos archivos y
  revisa sus texturas.

Después, `gltf.resources(modelos)` junta todas las mallas y las texturas en un solo
`GpuResources`, `r.gpu`, que va a `Gpu` como en el capítulo 14. También guarda los
modelos y dónde quedó cada uno en `Gpu`; eso va a la arena, para dibujar:

```duna-fragmento
arena Recursos {
    data R: gltf.Resources = gltf.no_resources
}
```

`gltf.no_resources` es lo que hay antes de cargar: ningún modelo.

Si algo falla, `try` detiene el proceso (capítulo 10) con un mensaje que dice qué
archivo y qué pasó. Por ejemplo, si falta un pino:

```text
error en tiempo de ejecución (proceso 'cargar'): línea 50: no pude leer '.../juego3d/recursos/bosque/tree.glb': No such file or directory; el proceso se detiene
```

### Dibujar

```duna-fragmento
process dibujar
    on    changed(R)
    read  R
    write Drawing
= {
    let cam = gltf.camera(vista, float(ancho) / float(alto))
    let isla = gltf.draw_model(R, pasto, gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, tamaño_isla), cam)
    let piedras = fold(rocas, [], (ds, p) => ds + gltf.draw_model(R, roca, gltf.place(p, 0.0, tamaño), cam))
    let bosque = fold(arboles, [], (ds, p) => ds + gltf.draw_model(R, arbol, gltf.place(p, 0.0, tamaño), cam))
    Drawing = Canvas(graphics.rgb(150, 200, 240), isla + piedras + bosque)
}
```

- `gltf.camera(cámara, ancho / alto)` convierte una `three.Camera` (capítulo 14) en
  la matriz que usa `gltf`, como `sandstorm.camera_matrix`.
- `gltf.place(posición, giro, tamaño)` dice dónde va un modelo: en qué lugar, cuánto
  girado alrededor de la vertical (en radianes; con 0 mira hacia +z) y cuántas veces
  más grande.
- `gltf.draw_model(R, k, lugar, cámara)` da los trazos (`[]Draw`) del modelo `k`. Los
  trazos son listas, así que se juntan con `+`, y con `fold` se juntan los de todas
  las rocas y todos los pinos.

La isla es un parche de pasto agrandado 25 veces. Las posiciones de los pinos y de
las rocas, y la cámara, son constantes:

```duna-fragmento
const arboles: []three.V3 = [
    three.V3(4.0, 0.0, 6.0), three.V3(-5.0, 0.0, 4.0), three.V3(7.0, 0.0, -3.0), three.V3(-3.0, 0.0, -6.0),
    three.V3(0.0, 0.0, 10.0), three.V3(-9.0, 0.0, -1.0), three.V3(9.0, 0.0, 5.0), three.V3(3.0, 0.0, -9.0),
]
const rocas: []three.V3 = [three.V3(-12.0, 0.0, 0.0), three.V3(8.0, 0.0, -9.0), three.V3(2.0, 0.0, 12.0)]
```

```duna-fragmento
// La cámara: en (0, 12, -22), mirando hacia +z y un poco hacia abajo.
const vista: three.Camera = three.Camera(three.V3(0.0, 12.0, -22.0), 0.0, -0.45, 1.2)
```

`dibujar` corre con `changed(R)`: cuando los modelos terminan de cargarse. `Drawing`
queda en la pantalla hasta que alguien lo vuelve a escribir. Falta salir con Esc, como
en el capítulo 14, y el `init`:

```duna-fragmento
process salir
    on   each(Key)
    read Key
= {
    if Key == "esc" { exit() }
}
```

```duna-fragmento
init {
    window("El leñador", ancho, alto)
    load Recursos
    start cargar
    start salir
    start dibujar
}
```

Córrelo: se ve la isla, con ocho pinos y tres rocas. Prueba a cambiar `tamaño` o el
giro de los pinos.

## Paso 2: el leñador camina

En [`2-personaje.duna`](juego3d/2-personaje.duna) el leñador camina por la isla con
WASD, mueve las piernas y la cámara lo sigue.

### El estado

Arriba se agregan los `use` de `geom` y `physics`, también de `duna-engine`, y unas
constantes:

```duna-fragmento
const inicio: three.V3 = three.V3(0.0, 1.0, 0.0)
const radio: float = 0.3     // el leñador es una cápsula de 0,3 m de radio
const altura: float = 1.8    // y 1,8 m de alto
const velocidad: float = 4.0 // metros por segundo
```

```duna-fragmento
type Leñador {
    c: physics.Character
    mira: float // hacia dónde mira: 0 es +z
    t: float    // segundos desde que empezó: el reloj de las animaciones
}
```

```duna-fragmento
arena Juego {
    data Mundo: physics.World = physics.world(three.V3(0.0, -9.8, 0.0))
    data J: Leñador = Leñador(physics.character(inicio), 0.0, 0.0)
}
```

`physics.World` es el mundo físico: la **gravedad** (9,8 m/s² hacia abajo), el
**nivel** (los triángulos del suelo, que no se mueven) y los **cuerpos** (en el paso
3). Un `physics.Character` es un personaje: su posición `pos` (el centro), su
velocidad `vel` y si está parado en el suelo, `on_ground`. `physics.character(inicio)`
lo pone quieto en `inicio`, un metro arriba del centro de la isla.

### El suelo

Para que el leñador pise la isla, sus triángulos son el nivel. Lo agrega `cargar`, que
ahora también actualiza `Mundo`:

```duna-fragmento
process cargar
    on     start
    update Mundo
    write  R, Gpu
= {
    let modelos = archivos |> map(n => {
        let src = try read_bytes(program_path(n))
        try gltf.open(n, src, gltf.needs(n, src) |> map(f => (f, try read_bytes(program_path(f)))))
    })
    let r = try gltf.resources(modelos)
    R = r
    Gpu = r.gpu
    Mundo = physics.with_level(Mundo, gltf.collision_mesh(modelos[pasto], gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, tamaño_isla)))
}
```

`gltf.collision_mesh(modelo, lugar)` da los triángulos del modelo puesto en ese lugar,
el mismo que usa `dibujar` para la isla.

### Caminar

Las teclas se leen como en Atrapa (capítulo 14):

```duna-fragmento
fn apretada(teclas: []string, k: string) bool = len(teclas |> filter(x => x == k)) > 0

fn eje(teclas: []string, mas: string, menos: string) float =
    (if apretada(teclas, mas) { 1.0 } else { 0.0 }) - (if apretada(teclas, menos) { 1.0 } else { 0.0 })

// Hacia dónde quiere ir con WASD: w es +z, hacia el fondo de la pantalla.
fn direccion(teclas: []string) three.V3 = geom.normalize_or_zero(three.V3(eje(teclas, "d", "a"), 0.0, eje(teclas, "w", "s")))
```

`geom.normalize_or_zero` deja la dirección con largo 1 (en diagonal, sin eso, iría más
rápido), o en cero si no hay teclas. La lógica de caminar es una función pura:

```duna-fragmento
fn caminar(j: Leñador, mundo: physics.World, teclas: []string, dt: float) Leñador = {
    let quiere = direccion(teclas)
    let v = quiere * velocidad
    let c = physics.move_character(mundo, j.c with { vel: three.V3(v.x, j.c.vel.y, v.z) }, radio, altura, dt, 0.8)
    let mira = if three.length(quiere) > 0.0 { atan2(quiere.x, quiere.z) } else { j.mira }
    // si se cae de la isla, vuelve al centro
    Leñador(if c.pos.y < -10.0 { physics.character(inicio) } else { c }, mira, j.t + dt)
}
```

- `quiere * velocidad` multiplica un struct por un número, campo a campo (capítulo 5).
- La velocidad horizontal sale de las teclas; la vertical, `j.c.vel.y`, se conserva:
  es la de la gravedad.
- `physics.move_character(mundo, personaje, radio, alto, dt, pendiente)` mueve al
  personaje, que es una cápsula de ese radio y ese alto, `dt` segundos: le suma la
  gravedad, lo para sobre el suelo, lo desliza por las paredes y lo deja subir rampas
  de hasta `0.8` radianes (unos 45°).
- `atan2(x, z)` es el ángulo de la dirección en que camina: hacia ahí mira. Quieto,
  sigue mirando hacia donde miraba.

El proceso que la usa es corto:

```duna-fragmento
process jugar
    on     changed(Frame)
    read   Frame, Keys, Mundo
    update J
= {
    J = caminar(J, Mundo, Keys, min(Frame.dt, 0.05))
}
```

`min(Frame.dt, 0.05)`: si un cuadro tarda mucho (al cargar, por ejemplo), el leñador
no da un salto tan grande que atraviese el suelo.

### La cámara y las animaciones

```duna-fragmento
fn camara(j: Leñador) three.Camera = three.Camera(j.c.pos + three.V3(0.0, 5.0, -8.0), 0.0, -0.45, 1.2)
```

La cámara va 5 m más arriba y 8 m más atrás que el leñador, mirando hacia +z y un
poco hacia abajo.

```duna-fragmento
fn pose(m: gltf.Model, j: Leñador) []geom.Transform =
    if three.length(three.V3(j.c.vel.x, 0.0, j.c.vel.z)) > 0.5 { gltf.animate(m, "walk", j.t) }
    else { gltf.animate(m, "idle", j.t) }
```

Un modelo animado tiene un esqueleto: los **huesos** que mueven la malla.
`gltf.animate(m, nombre, t)` da la **pose** (dónde está cada hueso, un
`[]geom.Transform`) en el segundo `t` de una animación, que se repite: con el reloj
`j.t` las piernas no paran. Si se mueve, camina; si no, la animación de estar quieto.

```duna-fragmento
fn dibujar_leñador(r: gltf.Resources, j: Leñador, cam: geom.Mat4) []Draw = {
    let m = gltf.model_of(r, persona)
    let p = pose(m, j)
    let lugar = gltf.place(j.c.pos - three.V3(0.0, altura / 2.0, 0.0), j.mira, tamaño)
    gltf.draw_model_posed(r, persona, p, lugar, cam)
}
```

- `gltf.model_of(r, k)` es el modelo `k` (uno vacío si todavía no se cargó).
- La posición del personaje es el centro de la cápsula, pero el modelo tiene el origen
  en los pies: por eso se le resta media altura.
- `geom.Mat4` es el tipo de lo que dan `gltf.place` y `gltf.camera`: una matriz. Como
  en el capítulo 14, no hace falta entenderla para usarla.
- `gltf.draw_model_posed` es como `draw_model`, con una pose.

`dibujar` ahora corre con `changed(J)`, en cada cuadro, mira con la cámara del
leñador y suma sus trazos:

```duna-fragmento
process dibujar
    on    changed(J)
    read  J, R
    write Drawing
= {
    let cam = gltf.camera(camara(J), float(ancho) / float(alto))
    let isla = gltf.draw_model(R, pasto, gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, tamaño_isla), cam)
    let piedras = fold(rocas, [], (ds, p) => ds + gltf.draw_model(R, roca, gltf.place(p, 0.0, tamaño), cam))
    let bosque = fold(arboles, [], (ds, p) => ds + gltf.draw_model(R, arbol, gltf.place(p, 0.0, tamaño), cam))
    Drawing = Canvas(graphics.rgb(150, 200, 240), isla + piedras + bosque + dibujar_leñador(R, J, cam))
}
```

La constante `vista` ya no hace falta. `init` carga la arena nueva y arranca `jugar`:

```duna-fragmento
init {
    window("El leñador", ancho, alto)
    load Recursos
    load Juego
    start cargar
    start jugar
    start salir
    start dibujar
}
```

Córrelo y camina: el leñador pisa la isla y, si se sale, cae
y vuelve al centro. Pero atraviesa los pinos.

## Paso 3: árboles sólidos y un hacha

En [`3-arboles.duna`](juego3d/3-arboles.duna) los pinos y las rocas son **cuerpos**
del mundo físico, y `move_character` no deja que el leñador los atraviese. Arriba se
agrega el `use` de `collide`, y:

```duna-fragmento
// Un obstáculo que no se mueve: una cápsula parada en p.
fn obstaculo(p: three.V3, r: float, h: float) physics.Body = physics.static_body(collide.capsule(r, h, p + three.V3(0.0, h / 2.0, 0.0)))
```

`collide.capsule(r, h, centro)` es una cápsula (un cilindro con las puntas redondas)
de radio `r` y alto `h`; el centro está `h / 2` más arriba que `p`, para que quede
parada en el suelo. `physics.static_body` la vuelve un cuerpo que no se mueve.
`cargar` agrega uno por pino y uno por roca: estas tres líneas reemplazan a la última
de `cargar` (la de `physics.with_level`):

```duna-fragmento
    let suelo = physics.with_level(Mundo, gltf.collision_mesh(modelos[pasto], gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, tamaño_isla)))
    let con_arboles = fold(arboles, suelo, (m, p) => physics.add_body(m, obstaculo(p, 0.4, 4.0)))
    Mundo = fold(rocas, con_arboles, (m, p) => physics.add_body(m, obstaculo(p, 0.7, 1.0)))
```

Para el choque basta una forma simple: el tronco es una cápsula de 0,4 m de radio,
aunque las ramas se vean más anchas.

El hacha va en la mano. `dunac gltf` mostró los huesos del personaje, y `arm-right`
es el brazo derecho, que se mueve con las animaciones:

```duna-fragmento
fn dibujar_leñador(r: gltf.Resources, j: Leñador, cam: geom.Mat4) []Draw = {
    let m = gltf.model_of(r, persona)
    let p = pose(m, j)
    let lugar = gltf.place(j.c.pos - three.V3(0.0, altura / 2.0, 0.0), j.mira, tamaño)
    // el hacha va en la mano derecha: el nodo arm-right, corrida hasta la mano y girada
    let mano = gltf.on_node(m, p, lugar, "arm-right", gltf.lean(three.V3(0.25, 0.0, -0.06), 0.0, PI / 2.0, 1.5))
    gltf.draw_model_posed(r, persona, p, lugar, cam) + gltf.draw_model(r, hacha, mano, cam)
}
```

- `gltf.on_node(modelo, pose, lugar, hueso, ajuste)` da dónde está ese hueso, con el
  modelo en esa pose y en ese lugar, y después movido por `ajuste`.
- `gltf.lean(posición, giro, inclinación, tamaño)` es como `place`, pero además
  inclina hacia adelante. Aquí corre el hacha 0,25 a lo largo del brazo, hasta la
  mano; la inclina 90° (`PI / 2`), para que el mango apunte hacia adelante; y la hace
  1,5 veces más grande.

El ajuste se mide **en los ejes del hueso** y en las medidas del modelo, antes de
agrandarlo 2,7 veces. En este personaje, el x de `arm-right` va a lo largo del brazo,
del hombro hacia la mano (la mano está a unos 0,25), el y hacia arriba y el z hacia
adelante: -0,06 la corre un poco hacia atrás. Con otro modelo los ejes pueden ser
otros, y esos números se encuentran probando. `dunac run --live` (capítulo 14)
ayuda: cambias un número, guardas y lo ves.

## Paso 4: talar

[`4-talar.duna`](juego3d/4-talar.duna) agrega los hachazos. El leñador tiene un
campo más, y cada pino tiene su estado:

```duna-fragmento
type Leñador {
    c: physics.Character
    mira: float    // hacia dónde mira: 0 es +z
    t: float       // segundos desde que empezó: el reloj de las animaciones
    hachazo: float // segundos desde que empezó un hachazo (-1: no está dando uno)
}

type Arbol {
    base: three.V3
    golpes: int
    cayendo: float // segundos desde que empezó a caer (-1: está en pie)
    hacia: float   // hacia dónde cae
}
```

En la arena `Juego`, `J` empieza sin hachazo y cada pino, en pie y sin golpes:

```duna-fragmento
    data J: Leñador = Leñador(physics.character(inicio), 0.0, 0.0, -1.0)
    data Arboles: []Arbol = arboles |> map(p => Arbol(p, 0, -1.0, 0.0))
```

Y una constante más, junto a `velocidad`:

```duna-fragmento
const golpes_para_talar: int = 3
```

### El hachazo

La tecla E llega por `Key`, una vez por pulsación (capítulo 14):

```duna-fragmento
process teclas
    on     each(Key)
    read   Key
    update J, Arboles
= {
    if Key == "esc" { exit() }
    if Key == "e" and J.hachazo < 0.0 {
        J = J with { hachazo: 0.0 }
        let i = al_alcance(Arboles, J)
        if i >= 0 { Arboles = Arboles with [i: golpear(Arboles[i], J)] }
    }
}
```

`teclas` reemplaza a `salir` (bórralo): también termina con Esc. Si no está dando otro
hachazo, empieza uno, y si hay un pino al alcance, le pega.
`Arboles with [i: ...]` es la lista con el pino `i` cambiado (capítulo 4). Qué pino
está al alcance lo deciden funciones puras:

```duna-fragmento
fn adelante(j: Leñador) three.V3 = three.V3(sin(j.mira), 0.0, cos(j.mira))

// Si el hacha llega a p: a menos de 2 m, y adelante del leñador.
fn alcanza(j: Leñador, p: three.V3) bool = {
    let d = three.V3(p.x - j.c.pos.x, 0.0, p.z - j.c.pos.z)
    three.length(d) < 2.0 and three.dot(geom.normalize_or_zero(d), adelante(j)) > 0.5
}

// El árbol en pie que el hacha alcanza (-1 si no hay ninguno).
fn al_alcance(arboles: []Arbol, j: Leñador) int =
    fold(range(len(arboles)), -1, (elegido, i) => if arboles[i].cayendo < 0.0 and alcanza(j, arboles[i].base) { i } else { elegido })
```

`three.dot` de dos direcciones de largo 1 es 1 si apuntan igual, 0 si forman un
ángulo recto y -1 si son opuestas: con más de 0,5, el pino está adelante (a menos de
60° de hacia donde mira).

```duna-fragmento
// Un golpe más. Con el último, el árbol empieza a caer hacia el otro lado.
fn golpear(a: Arbol, j: Leñador) Arbol = {
    let golpes = a.golpes + 1
    let d = a.base - j.c.pos
    if golpes < golpes_para_talar { a with { golpes: golpes } } else { Arbol(a.base, golpes, 0.0, atan2(d.x, d.z)) }
}
```

Mientras da el hachazo, el leñador no camina, y el hachazo termina a los 0,6 s:

```duna-fragmento
fn caminar(j: Leñador, mundo: physics.World, teclas: []string, dt: float) Leñador = {
    let hachando = j.hachazo >= 0.0
    let quiere = if hachando { three.V3(0.0, 0.0, 0.0) } else { direccion(teclas) }
    let v = quiere * velocidad
    let c = physics.move_character(mundo, j.c with { vel: three.V3(v.x, j.c.vel.y, v.z) }, radio, altura, dt, 0.8)
    let mira = if three.length(quiere) > 0.0 { atan2(quiere.x, quiere.z) } else { j.mira }
    let hachazo = if hachando and j.hachazo + dt < 0.6 { j.hachazo + dt } else { -1.0 }
    // si se cae de la isla, vuelve al centro
    Leñador(if c.pos.y < -10.0 { physics.character(inicio) } else { c }, mira, j.t + dt, hachazo)
}
```

Y la animación del golpe se ve una sola vez, con `gltf.animate_once` (al terminar se
queda en su última pose, en vez de repetirse):

```duna-fragmento
fn pose(m: gltf.Model, j: Leñador) []geom.Transform =
    if j.hachazo >= 0.0 { gltf.animate_once(m, "attack-melee-right", j.hachazo) }
    else if three.length(three.V3(j.c.vel.x, 0.0, j.c.vel.z)) > 0.5 { gltf.animate(m, "walk", j.t) }
    else { gltf.animate(m, "idle", j.t) }
```

### El pino cae

`jugar` adelanta el reloj de los pinos que están cayendo:

```duna-fragmento
process jugar
    on     changed(Frame)
    read   Frame, Keys, Mundo
    update J, Arboles
= {
    let dt = min(Frame.dt, 0.05)
    J = caminar(J, Mundo, Keys, dt)
    Arboles = Arboles |> map(a => if a.cayendo >= 0.0 { a with { cayendo: a.cayendo + dt } } else { a })
}
```

Y la caída se dibuja con `gltf.lean`: el pino gira sobre su base, inclinado hacia
`hacia`, y donde estaba queda un tocón:

```duna-fragmento
fn dibujar_arbol(r: gltf.Resources, a: Arbol, cam: geom.Mat4) []Draw =
    if a.cayendo < 0.0 {
        gltf.draw_model(r, arbol, gltf.place(a.base, 0.0, tamaño), cam)
    } else {
        // cae cada vez más rápido, hasta quedar acostado (PI / 2) en un segundo
        let k = min(a.cayendo, 1.0)
        gltf.draw_model(r, arbol, gltf.lean(a.base, a.hacia, k * k * PI / 2.0, tamaño), cam)
            + gltf.draw_model(r, tocon, gltf.place(a.base, 0.0, tamaño), cam)
    }
```

El pino caído no choca con nada: la cápsula del paso 3 sigue en su lugar, y ahora es
la del tocón. `dibujar` dibuja los pinos de `Arboles` con esa función:

```duna-fragmento
process dibujar
    on    changed(J)
    read  J, Arboles, R
    write Drawing
= {
    let cam = gltf.camera(camara(J), float(ancho) / float(alto))
    let isla = gltf.draw_model(R, pasto, gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, tamaño_isla), cam)
    let piedras = fold(rocas, [], (ds, p) => ds + gltf.draw_model(R, roca, gltf.place(p, 0.0, tamaño), cam))
    let bosque = fold(Arboles, [], (ds, a) => ds + dibujar_arbol(R, a, cam))
    Drawing = Canvas(graphics.rgb(150, 200, 240), isla + piedras + bosque + dibujar_leñador(R, J, cam))
}
```

### El marcador

Como en el capítulo 14, el texto va en `Screen`, con fondo transparente, encima del
3D:

```duna-fragmento
process marcador
    on    start, changed(Arboles)
    read  Arboles
    write Screen
= {
    let talados = len(Arboles |> filter(a => a.cayendo >= 0.0))
    let t = graphics.text("TALADOS: {talados} DE {len(Arboles)}    WASD: CAMINAR    E: HACHAZO", 6, 6, 1, graphics.white)
    Screen = range(ancho * alto) |> map(i => graphics.over_text(t, i % ancho, i / ancho, sandstorm.transparent))
}
```

En `init`, `start teclas` en vez de `start salir`, y `start marcador`:

```duna-fragmento
init {
    window("El leñador", ancho, alto)
    load Recursos
    load Juego
    start cargar
    start jugar
    start teclas
    start dibujar
    start marcador
}
```

Córrelo, acércate a un pino y aprieta E tres veces.

## Paso 5: sonido y música

`play_sound` (capítulo 11) sirve para un pitido, pero un juego necesita varios
sonidos a la vez, música larga y saber cuándo termina cada uno. Para eso está el
**mezclador**, que se maneja con datos, como la tarjeta gráfica:

| Dato | Qué es | Como |
|---|---|---|
| `Sounds` | los sonidos cargados (`[]AudioClip`) | `Gpu` |
| `Mixer` | lo que suena ahora: las voces y la música | `Drawing` |
| `Playing` | cómo va cada voz; lo escribe el runtime | `Frame` |

`Sounds`, `Mixer` y `Playing` son datos del sistema, como `Gpu`: no se declaran.

[`5-sonido.duna`](juego3d/5-sonido.duna) agrega los `use` de `audio`, `wav` y `qoa`, y
dos datos a la arena `Juego`: los efectos que están sonando y la música.

```duna-fragmento
    data Efectos: audio.Effects = audio.effects()
    data Musica: qoa.Music = qoa.no_music
```

`qoa.no_music` es una música que no suena: la que hay antes de cargar la de verdad.
Después carga los sonidos y la música en `cargar`, que ahora también escribe `Sounds` y
`Musica`:

```duna-fragmento
process cargar
    on     start
    update Mundo
    write  R, Gpu, Sounds, Musica
```

y, al final de su cuerpo:

```duna-fragmento
    Sounds = ["hachazo", "crujido"] |> map(n => try wav.decode(try read_bytes(program_path("recursos/sonidos/{n}.wav"))))
    let m = try qoa.music(1, try read_bytes(program_path("recursos/musica.qoa")))
    Musica = qoa.music_volume(m with { looping: true, ahead: 1.0 }, 0.4, 0.0)
```

`wav.decode` convierte los bytes de un WAV en un `AudioClip`: `Sounds[0]` es el
hachazo y `Sounds[1]` el crujido, y para no recordar los números hay dos constantes:

```duna-fragmento
// Los sonidos, por su posición en Sounds
const golpe: int = 0
const crujido: int = 1
```

La música no se convierte entera: `qoa.music(1, bytes)` la prepara para decodificarla
de a poco mientras suena, con el número 1 para reconocerla en `Playing`. Se repite (`looping`), guarda un segundo por adelantado
(`ahead`) y suena al 40 % (`music_volume(m, volumen, balance)`).

Un **efecto** es un sonido que suena una vez: un hachazo, un crujido.
`audio.play(efectos, sonido, volumen)` agrega uno, y `audio.tidy(efectos, Playing)`
quita los que ya terminaron. `teclas` los agrega cuando el hacha le pega a un pino: el
golpe, y el crujido si el pino empieza a caer. (`audio.tidy` necesita `Playing` para
saber cuáles terminaron.)

```duna-fragmento
process teclas
    on     each(Key)
    read   Key, Playing
    update J, Arboles, Efectos
= {
    if Key == "esc" { exit() }
    if Key == "e" and J.hachazo < 0.0 {
        J = J with { hachazo: 0.0 }
        let i = al_alcance(Arboles, J)
        if i >= 0 {
            let a = golpear(Arboles[i], J)
            Arboles = Arboles with [i: a]
            let fx = audio.play(audio.tidy(Efectos, Playing), golpe, 1.0)
            Efectos = if a.cayendo >= 0.0 { audio.play(fx, crujido, 0.8) } else { fx }
        }
    }
}
```

Y un proceso nuevo, que `init` arranca con `start sonar`, escribe `Mixer` en cada
cuadro:

```duna-fragmento
process sonar
    on     changed(Frame)
    read   Playing, Efectos
    update Musica
    write  Mixer
= {
    Musica = qoa.feed(Musica, Playing)
    Mixer = Mix(Efectos.voices, [Musica.stream])
}
```

`Mix(voces, flujos)` es lo que suena. Las **voces** son sonidos de `Sounds`:
`Efectos.voices` es la lista de las voces de los efectos. Un **flujo** es audio que
llega de a pedazos: `Musica.stream` es el de la música. `qoa.feed` mira en `Playing`
cuánto le queda al flujo y, si es poco, le pone el pedazo siguiente.

Si la computadora no tiene sonido, el juego avisa una vez y sigue, en silencio.

## Paso 6: empaquetar

Para que otra persona juegue no hace falta que instale Duna: `dunac dist` arma una
carpeta con todo. Los archivos que lee el juego se declaran en
[`duna.toml`](juego3d/duna.toml), junto al programa:

```toml
[package]
name = "lenador"

[dist]
# Los archivos que el juego lee con program_path: van junto al ejecutable.
files = "recursos"
```

`files` es una lista separada por espacios (`"recursos musica.qoa"`); una carpeta va
entera. Para dejar algo afuera está `exclude = ".gitkeep *.blend"`.

```text
$ dunac dist 5-sonido.duna
lenador-linux: listo para distribuir (copia la carpeta entera)
```

```text
lenador-linux/
  lenador          el juego
  libSDL3.so.0     la biblioteca de la ventana y el sonido
  recursos/        los modelos, los sonidos, la música y CREDITOS.txt
  LICENSES/        las licencias de Duna y de SDL3
```

Comprime la carpeta y compártela; quien la recibe corre `lenador` (en Windows,
`lenador.exe`). Como el juego busca sus archivos con `program_path`, anda desde
cualquier carpeta.

- En Windows, `dunac dist` arma `lenador-windows`, con `SDL3.dll`.
- `libSDL3.so.0` (o `SDL3.dll`) es una copia de la SDL3 que tiene tu sistema; el
  juego la busca primero en su carpeta, así que no hace falta que quien juega la
  tenga instalada.
- En Linux, el ejecutable usa la biblioteca de C del sistema donde se armó: uno armado
  en una distribución con musl (Alpine, Void musl) solo anda en otras con musl. Para
  que ande en la mayoría, ármalo con `dunac dist --glibc`, que se prepara una vez con
  `make glibc`. Los detalles están en la [BIBLIA](../BIBLIA.md#distribuir-un-programa).
- Los recursos son CC0, así que se pueden repartir. Con recursos de otra licencia,
  revisa lo que pide (por ejemplo, dar crédito).

## Ejercicios

Parte del paso 5 en cada uno.

1. Que se oigan los pasos: cada 0,35 s mientras camina por el suelo, que suene
   `recursos/sonidos/paso.wav`, más bajo que el hachazo. Pista: compara `floor(t /
   0.35)` antes y después de `caminar`; otro proceso, además de `teclas`, puede
   actualizar `Efectos` (capítulo 8: varios escritores).
   ([solución](juego3d/ejercicio-pasos.duna))
2. Agrega pinos altos (`recursos/bosque/tree-tall.glb`): que los pinos de posición
   impar en `arboles` lo sean y pidan cinco golpes en vez de tres.
   ([solución](juego3d/ejercicio-pinos.duna))
3. Que el leñador salte con la barra espaciadora (`"space"` en `Keys`), solo si está
   en el suelo, con la animación `jump` mientras está en el aire. Pista: una velocidad
   vertical de 5 m/s. ([solución](juego3d/ejercicio-saltar.duna))
4. Haz que cada pino caído deje un tronco (`recursos/bosque/tree-log.glb`) y que el
   leñador lo junte con la tecla R, sumando leña en el marcador. (Sin solución.)

Volver al [índice](README.md).
