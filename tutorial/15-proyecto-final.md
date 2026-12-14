# 15. Proyecto final: el juego de la vida

El proyecto final junta todo el tutorial en un programa de unas cien líneas: el
**juego de la vida** de John Conway. Es un tablero de celdas vivas o muertas
que evoluciona por generaciones con dos reglas:

- una celda viva sigue viva si tiene 2 o 3 vecinas vivas;
- una celda muerta nace si tiene exactamente 3 vecinas vivas.

El programa completo está en [`proyecto/vida.duna`](proyecto/vida.duna). Aquí lo
recorremos por partes.

## Cómo se usa

El patrón inicial llega por la entrada estándar: `#` es una celda viva y `.` una
muerta. [`proyecto/vida.entrada`](proyecto/vida.entrada) tiene un **planeador**,
una figura que se desplaza en diagonal:

```text
.#......
..#.....
###.....
........
........
........
```

```text
$ dunac run vida.duna -- 4 < vida.entrada
generación 0: 5 vivas
.#......
..#.....
###.....
...
generación 4: 5 vivas
........
..#.....
...#....
.###....
........
........
```

Cuatro generaciones después, el planeador tiene la misma forma, una casilla más
abajo y una más a la derecha. La salida completa está en
[`proyecto/vida.txt`](proyecto/vida.txt).

## Las reglas: funciones puras (capítulos 3 y 4)

Toda la lógica del juego son funciones puras. La regla de Conway se lee casi
igual que en castellano:

```duna-fragmento
fn regla(viva: bool, vecinas: int) bool =
    if viva { vecinas == 2 or vecinas == 3 } else { vecinas == 3 }
```

El tablero es un `[]bool` de `ancho * alto` celdas, fila tras fila: la celda
`(x, y)` está en la posición `y * ancho + x`. Para contar las vecinas se recorren
las 9 celdas de un cuadrado de 3×3 y se descarta la del centro. Sumar `alto` o
`ancho` antes de `%` hace que el tablero dé la vuelta en los bordes, como si
fuera una dona:

```duna-fragmento
fn viva(celdas: []bool, ancho: int, alto: int, x: int, y: int) int = {
    let i = (y + alto) % alto * ancho + (x + ancho) % ancho
    if celdas[i] { 1 } else { 0 }
}
```

```duna-fragmento
fn vecinas(celdas: []bool, ancho: int, alto: int, i: int) int = {
    let x = i % ancho
    let y = i / ancho
    range(9) |> filter(k => k != 4) |> map(k => viva(celdas, ancho, alto, x + k % 3 - 1, y + k / 3 - 1)) |> sum
}
```

Y la generación siguiente es un `map` sobre todas las celdas:

```duna-fragmento
fn siguiente(celdas: []bool, ancho: int, alto: int) []bool =
    range(len(celdas)) |> map(i => regla(celdas[i], vecinas(celdas, ancho, alto, i)))
```

Ese `map` es la parte pesada del programa, y no hay que hacer nada para que
corra en paralelo: como cada celda se calcula sola y el resultado es un
`[]bool`, el runtime lo reparte entre los hilos cuando el tablero tiene 10 000
celdas o más (capítulo 9).

## El estado: una arena (capítulo 7)

```duna-fragmento
arena Mundo {
    data Filas:      []string = []
    data Celdas:     []bool = []
    data Ancho:      int = 0
    data Alto:       int = 0
    data Generacion: int = 0
}
```

## Los procesos: una tubería de eventos (capítulos 8 y 11)

El programa son cuatro procesos, y cada uno hace una sola cosa.

`leer` junta las líneas del patrón con `each(Line)`, para no perder ninguna:

```duna-fragmento
process leer
    on     each(Line)
    read   Line
    update Filas
= if len(trim(Line)) > 0 { Filas + [trim(Line)] } else { Filas }
```

`preparar` arma el tablero cuando se acaba la entrada. Escribe tres datos, y
gracias a la publicación atómica nadie ve un `Ancho` nuevo con unas `Celdas`
viejas:

```duna-fragmento
process preparar
    on    when(InputEnd)
    read  InputEnd, Filas
    write Celdas, Ancho, Alto
= {
    Ancho = len(Filas[0])
    Alto = len(Filas)
    Celdas = armar(Filas)
}
```

`avanzar` calcula una generación por tick. Mientras no haya tablero, no hace
nada:

```duna-fragmento
process avanzar
    on     tick(10ms)
    read   Ancho, Alto
    update Celdas, Generacion
= if len(Celdas) > 0 {
    Celdas = siguiente(Celdas, Ancho, Alto)
    Generacion = Generacion + 1
}
```

`dibujar` reacciona a `changed(Celdas)` y termina el programa al llegar a la
generación pedida en los argumentos:

```duna-fragmento
process dibujar
    on   changed(Celdas)
    read Celdas, Ancho, Alto, Generacion, Args
= if len(Celdas) > 0 {
    let vivas = Celdas |> filter(c => c) |> count
    print("generación {Generacion}: {vivas} vivas")
    print(join(range(Alto) |> map(y => fila(Celdas, Ancho, y)), "\n"))
    let ultima = if len(Args) > 0 { int(Args[0]) else 4 } else { 4 }
    if Generacion >= ultima { exit() }
}
```

Y `init`, como siempre, solo prepara:

```duna-fragmento
init {
    load Mundo
    start leer
    start preparar
    start avanzar
    start dibujar
}
```

Corre `dunac plan vida.duna` para ver el orden que eligió el compilador:
`dibujar` siempre va después de `avanzar` y `preparar`, porque lee lo que ellos
escriben.

¿Puede haber una carrera entre `preparar` y `avanzar`? Los dos escriben `Celdas`,
pero nunca corren a la vez: `preparar` escribe `Ancho` y `Alto`, que `avanzar`
lee, así que siempre va en un nivel anterior. Queda otra duda: si el fin de la
entrada y un tick llegaran juntos, `avanzar` calcularía la generación 1 en la
misma oleada en que se armó el tablero, y `dibujar` nunca mostraría la 0. Eso
tampoco pasa, porque cada evento de afuera tiene su propia oleada (capítulo 7):
cada línea, el fin de la entrada y cada tick. En la oleada del fin de
la entrada solo se activan `preparar` y, después, `dibujar`; `avanzar` espera al
tick siguiente. Por eso la salida es la misma con cualquier cantidad de hilos y
aunque la entrada llegue lenta.

Puedes comprobarlo con la traza de oleadas (capítulo 7):

```text
$ DUNA_TRACE=1 dunac run vida.duna -- 1 < vida.entrada
...
── oleada 7: Line ........
   nivel 0  leer  cambia: Filas
── oleada 8: InputEnd
   nivel 1  preparar  cambia: Celdas, Ancho, Alto
generación 0: 5 vivas
...
   nivel 3  dibujar
── oleada 9: tick avanzar
   nivel 2  avanzar  cambia: Celdas, Generacion
...
```

## Un detalle: el patrón vacío

Si la entrada está vacía, `Filas[0]` no existe y `preparar` falla con un índice
fuera de rango. Con el supervisor por defecto, el proceso se detiene, nada se
publica, y el programa termina solo con código 101 y un mensaje que dice la
línea. Un buen primer ejercicio es convertir ese pánico en un mensaje claro.

## Ejercicios

Estos no tienen solución en `soluciones/`: son el comienzo de tu propio
proyecto.

1. Si la entrada está vacía, haz que el programa diga `"el patrón está vacío"` y
   termine con `exit(1)`. Comprueba también que todas las filas tengan el mismo
   largo.
2. Agrega una arena `Guardado` con los datos del tablero, y haz que al terminar
   se guarde con `unload Guardado to "vida.guardado"`; al empezar, si no hay
   entrada, que continúe desde ese archivo con `load Guardado from
   "vida.guardado"` (capítulo 11). No uses `vida.txt`: es la salida esperada que
   comprueba `make test`.
3. Genera un tablero de 300×300 al azar (con un script o a mano) y mide cuánto
   tarda con `DUNA_THREADS=1` y con `DUNA_THREADS=8`. Para que el tiempo lo domine el
   cálculo y no la espera, baja el tick a `1ms`. ¿La salida cambia?
4. Haz que se pueda pausar con la tecla espacio y salir con `q` (capítulo 11).
   Recuerda que no se puede leer `Line` y `Key` a la vez: el patrón tendrá que
   venir de un archivo, con `load ... from`, o de los argumentos.

## ¿Y ahora?

Ya conoces todo el lenguaje y su biblioteca. Para seguir:

- `examples/` tiene programas más grandes: un pong en la terminal, un chat por
  red, una simulación de partículas y, con ventana, `ventana.duna` y Bastión
  (`bastion/`), un juego de disparos en 3D.
- `lib/` es la biblioteca estándar, escrita en Duna.
- `BIBLIA.md`, en la raíz del proyecto, es la referencia completa del lenguaje.
- `tests/errores/` muestra, uno por archivo, cada error que detecta el
  compilador.

Siguiente: [Un juego 3D: el leñador](16-juego-3d.md).
