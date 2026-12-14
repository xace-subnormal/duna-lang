# 11. El mundo exterior

Un programa necesita recibir cosas de afuera: argumentos, texto, teclas,
mensajes de red, archivos. En Duna, todo eso llega como **datos del sistema**,
que escribe el runtime y que los procesos leen como cualquier otro dato.

| Dato | Contenido | Uso típico |
|---|---|---|
| `Args: []string` | los argumentos del programa | `read Args` |
| `Line: string` | cada línea de la entrada estándar | `on each(Line)` |
| `InputEnd: bool` | se vuelve `true` al terminar la entrada | `on when(InputEnd)` |
| `Key: string` | cada tecla, sin esperar Enter | `on each(Key)` |
| `Time: float` | segundos desde el inicio | `read Time` |
| `Message: NetMessage` | cada línea recibida por red | `on each(Message)` |
| `Connections: int` | clientes de red conectados | `on changed(Connections)` |

Los procesos no pueden escribirlos: solo el runtime.

Cada vez que el runtime publica uno de estos datos empieza una oleada (capítulo
7): cada línea, cada tecla y cada mensaje tiene la suya, igual que cada tick.

Hay una excepción, que verás en el capítulo 14: los datos de los gráficos van en
la otra dirección. `Screen` (los píxeles de la ventana), `Gpu` (lo que la tarjeta
gráfica tiene que conocer) y `Drawing` (lo que dibuja en cada cuadro) los
**escribe el programa**, con `write`, y el runtime los lee para mostrarlos.

## Argumentos

Lo que va después de `--` en `dunac run` (o después del nombre de un ejecutable
hecho con `dunac build`) llega en `Args`:

```duna
// args: Ana 3
process saludar
    on   tick(10ms)
    read Args
= {
    let nombre = if len(Args) > 0 { Args[0] } else { "mundo" }
    let veces = if len(Args) > 1 { int(Args[1]) else 1 } else { 1 }
    print(range(veces) |> map(i => "hola, {nombre}"))
    exit()
}

init {
    start saludar
}
```

```salida
["hola, Ana", "hola, Ana", "hola, Ana"]
```

Este programa se corrió con `dunac run saludar.duna -- Ana 3`. No usa ninguna
arena propia: los datos del sistema siempre están cargados.

## Leer la entrada estándar

`each(Line)` se activa una vez por línea, en orden, y `when(InputEnd)` cuando
ya no quedan:

```duna
arena Conteo {
    data Lineas:   int = 0
    data Palabras: int = 0
}

process contar
    on     each(Line)
    read   Line
    update Lineas, Palabras
= {
    Lineas = Lineas + 1
    Palabras = Palabras + (split(Line, " ") |> filter(p => len(p) > 0) |> count)
}

process total
    on   when(InputEnd)
    read InputEnd, Lineas, Palabras
= print("{Lineas} líneas, {Palabras} palabras")

init {
    load Conteo
    start contar
    start total
}
```

```entrada
el camello cruza
la duna
  al atardecer
```

```salida
3 líneas, 7 palabras
```

Se usa así: `dunac run contar.duna < texto.txt`, o escribiendo líneas y
terminando con Ctrl-D. Mientras quede entrada por leer, el programa sigue
corriendo.

## Teclas

`Key` da cada tecla apenas se pulsa, sin esperar Enter: letras como `"a"` o
`"ñ"`, y nombres como `"enter"`, `"space"`, `"esc"`, `"up"`, `"down"`,
`"left"` y `"right"`. La terminal pasa a un modo especial mientras el
programa corre y se restaura al terminar.

```duna
arena Juego {
    data X: int = 3
}

process mover
    on     each(Key)
    read   Key
    update X
= {
    if Key == "q" { exit() }
    var dx = 0
    if Key == "d" or Key == "right" { dx = 1 }
    if Key == "a" or Key == "left" { dx = -1 }
    X = X + dx
    print(join(range(8) |> map(i => if i == X { "@" } else { "." }), ""))
}

init {
    load Juego
    start mover
}
```

```entrada
ddaq
```

```salida
....@...
.....@..
....@...
```

Un programa no puede leer `Line` y `Key` a la vez: son dos formas de leer la
misma entrada. Para un juego completo con teclado, física y dibujo en la
terminal, mira `examples/pong.duna`. Con una ventana (capítulo 14), `Key` trae
las teclas de la ventana.

## Archivos

Una arena se puede guardar en un archivo y cargarse desde uno. Es la forma de
guardar una partida, una configuración o el estado de un programa:

```duna
type Jugador { nombre: string, puntos: int }

arena Partida {
    data Nivel:     int = 1
    data Jugadores: []Jugador = []
}

init {
    load Partida
    Nivel = 3
    Jugadores = [Jugador("Ana", 120), Jugador("Luis", 80)]
    unload Partida to "partida.txt"
    load Partida
    print("recién cargada:", Nivel, Jugadores)
    load Partida from "partida.txt"
    print("desde el archivo:", Nivel, Jugadores)
    load Partida from "no-existe.txt"
    print("sin archivo:", Nivel, Jugadores)
}
```

```salida
recién cargada: 1 []
desde el archivo: 3 [Jugador(nombre: "Ana", puntos: 120), Jugador(nombre: "Luis", puntos: 80)]
sin archivo: 1 []
```

- `unload Partida to "partida.txt"` guarda los datos y libera la arena.
- `load Partida` la carga de nuevo, con los valores iniciales.
- `load Partida from "partida.txt"` la carga y toma del archivo los datos que
  encuentre; los que falten, o todos si el archivo no existe, toman su valor
  inicial.

El archivo es texto con la misma sintaxis de Duna, así que se puede leer y
editar a mano:

```text
// duna: guardado 1
Nivel = 3
Jugadores = [Jugador(nombre: "Ana", puntos: 120), Jugador(nombre: "Luis", puntos: 80)]
```

Dos garantías: un archivo mal formado hace fallar la carga sin cambiar nada de
la arena, y el guardado escribe primero en un archivo temporal y después lo
renombra, así que un corte a mitad nunca deja el archivo roto.

### Cuando el programa cambia

Un archivo guardado tiene que seguir sirviendo aunque el programa cambie. Por eso:

- **Los datos van por nombre.** Si agregas un dato a la arena, al cargar un
  archivo viejo toma su valor inicial; si quitas uno, su línea se ignora.
- **Los campos de un struct también.** Si `Jugador` gana un campo `vidas`, los
  jugadores de un archivo viejo lo cargan en cero (`0`, `""`, `false`, `[]`); si
  pierde uno, se ignora. El orden de los campos no importa.
- **Cambiar el tipo no se adivina.** Si `puntos` pasa de `int` a `string`, o
  quitas una variante de un enum que el archivo usa, la carga falla con la línea
  del archivo: mejor un error claro que un valor inventado.
- **La primera línea dice la versión del formato.** Un programa no carga un
  archivo de una versión más nueva que la que entiende, y lo dice. Un archivo sin
  esa línea se lee como uno de la versión 1.

Los nombres se escriben sin el prefijo del módulo: un archivo de una arena de
`geo.duna` tiene `Puntos = ...`, no `geo.Puntos = ...`, así que sigue sirviendo si
usas el módulo con otro nombre.

### Archivos propios

Guardar una arena es para el estado del programa. Para cualquier otro archivo (un
nivel hecho en otro programa, un informe, una imagen) están las funciones de
archivos:

```duna
init {
    make_dir("notas")
    write_file("notas/compras.txt", "pan\n")
    append_file("notas/compras.txt", "leche\n")
    let texto = read_file("notas/compras.txt") else ""
    print(split(trim(texto), "\n"))
    print(list_dir("notas") else [], file_exists("notas/otra.txt"))
    print(read_file("notas/otra.txt") else "(no está)")
}
```

```salida
["pan", "leche"]
["compras.txt"] false
(no está)
```

| Función | Hace |
|---|---|
| `read_file(ruta)` | lee todo el archivo como texto (`!string`) |
| `read_bytes(ruta)` | lo lee byte por byte (`![]u8`), para formatos que no son texto |
| `write_file(ruta, texto)`, `write_bytes(ruta, bytes)` | lo reemplaza, sin dejarlo nunca a medias |
| `append_file(ruta, texto)` | agrega al final |
| `file_exists(ruta)` | `true` si existe |
| `list_dir(ruta)` | los nombres de una carpeta, ordenados (`![]string`) |
| `make_dir(ruta)` | crea la carpeta (y las de arriba que falten) |
| `program_path(ruta)` | la ruta junto al programa, en vez de en la carpeta actual: para los archivos que acompañan a un programa (capítulo 16) |

Leer puede fallar como cualquier error del capítulo 6: con `else` das un valor
alternativo. Escribir en una carpeta que no existe hace fallar al proceso, por
eso el ejemplo la crea antes con `make_dir`. Como `print`, son efectos: van en
`init` o en procesos, no en una `fn`.

## Por qué las arenas

Ahora se ve para qué sirve agrupar datos en arenas: cada arena es un **tiempo de
vida**. Un juego tendría una arena `Motor` que vive todo el programa, una
`Partida` que dura una partida y una `Nivel` que se recarga en cada nivel desde
su archivo. Al descargar una arena se libera toda su memoria de una vez, sin
recolector de basura.

Los valores no se apuntan entre arenas: si guardas en `Motor` algo que vino de
`Nivel`, se copia. Por eso se puede descargar cualquier arena en cualquier
momento sin dejar nada roto. Un proceso que usa una arena descargada queda en
pausa hasta que se vuelve a cargar.

## Red

`listen(puerto)` abre un puerto TCP en esta máquina. Cada línea que llega es
un `Message` con el número de `client` y el `text`; `send(client, text)`
le responde a uno y `broadcast(text)` a todos. Un servidor de eco:

```duna
process eco
    on   each(Message)
    read Message
= {
    if Message.text == "salir" { exit() }
    send(Message.client, "eco: {Message.text}")
}

init {
    listen(9000)
    start eco
}
```

Pruébalo con `nc 127.0.0.1 9000` desde otra terminal. `examples/chat.duna` es un
chat completo.

`listen` solo acepta conexiones de esta misma máquina. Para que otros equipos se
conecten, `listen_public(puerto)`; conviene revisar lo que llega, porque cualquiera
en la red puede escribir. Y para conectarse a otro, `connect(host, puerto)`: devuelve
el número de la conexión (o un error, si no hay nadie), y sus líneas llegan por el
mismo `Message`. Un cliente que le pide algo a un servidor web:

```duna
process pedir
    on start
= {
    let c = connect("example.com", 80) else -1
    if c < 0 {
        print("no hay red")
        exit(1)
    }
    send(c, "HEAD / HTTP/1.0\nHost: example.com\n")
}

process respuesta
    on   each(Message)
    read Message
= print(Message.text)

process fin
    on   changed(Connections)
    read Connections
= if Connections == 0 { exit() }

init {
    start pedir
    start respuesta
    start fin
}
```

`disconnect(n)` cierra una conexión, y `Connections` cuenta las que hay abiertas.
No hay `https`: para eso hace falta una biblioteca de C, como en el capítulo 13.

## Sonido

`play_sound(muestras)` reproduce un sonido: un `[]f32` de muestras entre -1 y 1, a
44 100 por segundo. Un tono es una onda senoidal, que se calcula con una tubería:

```duna
const hz = 44100

// Una onda senoidal: f vueltas por segundo, durante 'segundos'.
fn tono(f: float, segundos: float) []f32 =
    range(int(segundos * float(hz))) |> map(i => f32(0.3 * sin(6.2831853 * f * float(i) / float(hz))))

process tocar
    on   each(Key)
    read Key
= match Key {
    "a" => play_sound(tono(440.0, 0.3)),
    "s" => play_sound(tono(494.0, 0.3)),
    "d" => play_sound(tono(523.0, 0.3)),
    "esc" => exit(),
    else => {}
}

init {
    print("toca a, s o d (esc para salir)")
    start tocar
}
```

Se pueden mezclar hasta 16 sonidos a la vez. `stop_sounds()` los corta, y
`load_sound("ruido.wav")` lee un `.wav` y lo convierte a muestras (`![]f32`), listo
para `play_sound`. El sonido usa SDL3, como la ventana del capítulo 14, pero no
necesita una ventana. Mientras algo suena, el programa no termina.

## Ejercicios

1. Lee números de la entrada, uno por línea, y al final muestra cuántos hubo, su
   suma y su promedio. Las líneas que no son números se ignoran.
   ([solución](soluciones/11-promedio.duna))
2. Haz un programa que guarde en `contador.txt` cuántas veces se corrió: al
   empezar carga la arena desde el archivo, suma 1 y la vuelve a guardar.
   ([solución](soluciones/11-veces.duna))

Siguiente: [Módulos, biblioteca estándar y paquetes](12-modulos.md).
