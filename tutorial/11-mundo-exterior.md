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

## Ejercicios

1. Lee números de la entrada, uno por línea, y al final muestra cuántos hubo, su
   suma y su promedio. Las líneas que no son números se ignoran.
   ([solución](soluciones/11-promedio.duna))
2. Haz un programa que guarde en `contador.txt` cuántas veces se corrió: al
   empezar carga la arena desde el archivo, suma 1 y la vuelve a guardar.
   ([solución](soluciones/11-veces.duna))

Siguiente: [Módulos y biblioteca estándar](12-modulos.md).
