# 12. Módulos, biblioteca estándar y paquetes

Cuando un programa crece, conviene repartirlo en archivos. Cada archivo es un
**módulo**, y con `use` un archivo puede usar lo que declara otro, siempre con el
nombre del módulo delante: `math.gcd(84, 36)`, `geometria.Punto(1.0, 2.0)`. Así
siempre se ve de dónde viene cada cosa, y dos módulos pueden tener una función con
el mismo nombre sin chocar.

## La biblioteca estándar

`use nombre` carga un módulo de la biblioteca estándar, que después se usa con ese
nombre:

| Módulo | Contenido |
|---|---|
| `math` | `pi`, `tau`, `clamp`, `clamp_int`, `lerp`, `sign`, `radians`, `degrees`, `pow`, `pow_int`, `gcd`, `lcm`, `factorial`, `is_prime`, `mean` |
| `lists` | para slices de cualquier tipo (genéricas): `all`, `any`, `count_if`, `position`, `index_of`, `has`, `reverse`, `take`, `skip`, `step_range` |
| `text` | `repeat`, `pad_left`, `pad_right`, `capitalize`, `count_of`, `reverse_text`, `words` |
| `graphics` | colores (`rgb`, `mix_color`...), imágenes y texto para dibujar (capítulo 14) |
| `three` | 3D por software: vectores, cámara, cajas y `draw3d` (capítulo 14) |
| `sandstorm` | 3D en la tarjeta gráfica: mallas, texturas, sombreadores y matrices (capítulo 14) |
| `regex` | expresiones regulares: `compile`, `matches`, `find`, `find_all`, `replace`, `split` |
| `redis`, `resp` | cliente de Redis (las respuestas llegan como eventos) y su protocolo, RESP |
| `websocket` | WebSocket, cliente y servidor (los mensajes llegan como eventos) |

```duna
use math
use lists
use text

init {
    print(math.gcd(84, 36), math.is_prime(97), math.pow_int(2, 10), math.clamp(7.5, 0.0, 5.0))
    let xs = [3, 8, 1, 9, 4]
    print(lists.any(xs, x => x > 8), lists.reverse(xs), lists.take(xs, 2))
    print(text.repeat("ab", 3), text.pad_left("7", 3, "0"), text.capitalize("árbol"))
}
```

```salida
12 true 1024 5.0
true [4, 9, 1, 8, 3] [3, 8]
ababab 007 Árbol
```

La biblioteca está escrita en Duna, en la carpeta `lib/` del proyecto (o donde
diga la variable `DUNA_LIB`). Leerla es una buena forma de ver código idiomático:
casi todo es recursión de cola y tuberías.

### Expresiones regulares: regex

`use regex` busca y cambia trozos de texto con patrones. Se compila el patrón una
vez y se usa muchas; conviene escribirlo como texto crudo, entre `` ` ``, porque en
un texto normal las llaves de `\d{4}` se interpolarían:

```duna
use regex

init {
    let fecha = try regex.compile(`(\d{4})-(\d\d)-(\d\d)`)
    print(regex.matches(fecha, "2026-12-12"), regex.matches(fecha, "ayer"))
    let texto = "del 2026-12-12 al 2027-01-05"
    print(regex.find_all(fecha, texto) |> map(m => m.groups[0]))
    print(regex.replace(fecha, texto, `$3/$2/$1`))
}
```

```salida
true false
["2026", "2027"]
del 12/12/2026 al 05/01/2027
```

`matches` pide que coincida el texto entero; `find` da la primera coincidencia
(`!regex.Match`, con su posición y sus grupos) y `find_all`, todas. No retrocede:
el tiempo crece en línea con el largo del texto, sin importar el patrón. Para no
distinguir mayúsculas, el patrón empieza con `(?i)`: `(?i)hola` encuentra `Hola` y
`HOLA`.

### Redis: respuestas como eventos

Redis y WebSocket no están en la biblioteca: son paquetes del repositorio de Duna, en
`packages/`. Cómo se agregan a un proyecto está más abajo, en
[Paquetes](#paquetes-módulos-de-otros).

El paquete `duna-redis` habla con un servidor Redis. Los comandos se mandan con `send_bytes` por
una conexión de flujo (`connect_stream`, que deja pasar los bytes tal cual) y cada
respuesta llega como un evento en el dato `redis.Reply`, una por oleada, así que se
leen con `on each`:

```
use "github.com/xace-subnormal/duna-redis"

process conectar
    on    start
    write redis.Conn
= {
    let c = try connect_stream("127.0.0.1", 6379)
    send_bytes(c, redis.command(["INCR", "visitas"]))
    c
}

process respuesta
    on   each(redis.Reply)
    read redis.Reply
= if redis.Reply.n > 0 { print("visita número", redis.as_int(redis.Reply.value) else 0) }

init {
    load redis.Client
    start redis.receive
    start conectar
    start respuesta
}
```

(La respuesta `n = 0` es el valor inicial, que `each` ve al cargar la arena.) El
módulo trae su arena (`redis.Client`) y su proceso (`redis.receive`, que junta
los trozos que llegan por la red); el programa los carga e inicia como los suyos.
Un error de Redis no corta nada: llega como el valor `resp.Err(...)` de esa
respuesta. Lo que no usa la red (armar comandos, leer respuestas de unos bytes)
está en `use "github.com/xace-subnormal/duna-redis/resp"`. Más en la BIBLIA, en «redis y resp».

### WebSocket: un chat

El paquete `duna-websocket` habla WebSocket, el protocolo que usa el navegador para mantener una
conexión abierta con un servidor. Como `redis`, trae una arena y procesos: los
mensajes llegan como eventos en `websocket.Incoming` y se mandan escribiendo un
slice en `websocket.Send`, así que reenviarle un mensaje a todos es un `map`:

```
use "github.com/xace-subnormal/duna-websocket"

arena Sala {
    data Gente: []int = []
}

process charla
    on     each(websocket.Incoming)
    read   websocket.Incoming
    update Gente
    write  websocket.Send
= match websocket.Incoming {
    Open(c, _) => {
        Gente = Gente + [c]
    }
    Text(c, s) => {
        websocket.Send = Gente |> map(g => websocket.text(g, "{c}: {s}"))
    }
    else => {}
}

process abrir
    on    start
    write websocket.Serve
= {
    listen_stream(8001)
    true
}

init {
    load websocket.Sockets
    load Sala
    start websocket.receive
    start websocket.dial
    start websocket.transmit
    start charla
    start abrir
}
```

`examples/websocket/chat.duna` es este chat completo, con la página para el
navegador. Un cliente se conecta con `connect_stream` y escribe
`websocket.Connect`. Más en la BIBLIA, en «websocket».

## Tus propios módulos

`use "archivo.duna"` carga un archivo tuyo; la ruta es relativa al archivo que lo
usa, y el módulo se llama como el archivo, sin carpeta ni `.duna`. Un módulo puede
declarar tipos, funciones, constantes, arenas y procesos, pero no `init`: el
`init` es del programa principal.

Este es [`ejemplos/geometria.duna`](ejemplos/geometria.duna):

```duna-fragmento
type Punto { x: float, y: float }

fn distancia(a: Punto, b: Punto) float = {
    let dx = b.x - a.x
    let dy = b.y - a.y
    sqrt(dx * dx + dy * dy)
}

fn perimetro(puntos: []Punto) float =
    range(len(puntos)) |> map(i => distancia(puntos[i], puntos[(i + 1) % len(puntos)])) |> sum
```

Y [`ejemplos/figuras.duna`](ejemplos/figuras.duna) lo usa:

```duna-fragmento
use "geometria.duna"
use math

init {
    let triangulo = [geometria.Punto(0.0, 0.0), geometria.Punto(3.0, 0.0), geometria.Punto(3.0, 4.0)]
    print("perímetro:", geometria.perimetro(triangulo))
    print("circunferencia de radio 1:", 2.0 * math.pi)
}
```

```text
$ dunac run figuras.duna
perímetro: 12.0
circunferencia de radio 1: 6.283185307179586
```

Dentro de `geometria.duna`, `perimetro` llama a `distancia` sin prefijo: un
módulo usa sus propios nombres tal cual. El prefijo es para lo que viene de otro
archivo. Si lo olvidas, el compilador te lo sugiere:

```duna-error
// espera: ¿quisiste decir 'math.gcd'?
use math

init {
    print(gcd(84, 36))
}
```

Con `as` le das otro nombre a un módulo, más corto o para que no choque con uno
tuyo:

```duna
use math as m

init {
    print(m.pi > 3.0, m.clamp_int(15, 0, 10))
}
```

```salida
true 10
```

Algunas reglas:

- Cada archivo usa solo los módulos que nombra en sus propios `use`. Si
  `figuras.duna` usa `geometria.duna`, y `geometria.duna` usa `math`, `figuras.duna`
  necesita su propio `use math` para escribir `math.pi`.
- Todo lo que declara un módulo se puede usar desde afuera, salvo lo que lleva
  `private` (lo vemos enseguida): tipos (`geometria.Punto`), funciones,
  constantes, variantes de enums, y también sus datos, arenas y procesos
  (`read reloj.Vueltas`, `load reloj.Reloj`, `start reloj.girar`).
- En un `match`, las variantes se pueden escribir sin el prefijo: el tipo del valor
  ya dice de qué módulo son.
- Las funciones incluidas (`print`, `len`, `sqrt`...) y los datos del sistema
  (`Key`, `Screen`...) no llevan prefijo, en ningún archivo.
- Cada archivo se carga una sola vez, aunque varios lo usen.
- Los errores señalan el archivo donde ocurren, no el que hizo `use`.

## Lo privado: private

Un módulo suele tener piezas internas: funciones auxiliares, constantes, datos
que solo usan sus propios procesos. Con `private` delante, una declaración solo se
puede usar dentro de su archivo:

```duna-fragmento
private const LIMITE = 10
private fn doble(x: int) int = x * 2

fn publica(x: int) int = doble(x) + LIMITE

arena Estado {
    data Visible: int = 0
    private data Interno: int = 1
}
```

`private` va delante de `type`, `arena`, `fn`, `const`, `extern` y `process`, y
dentro de una arena, delante de un `data`. Una arena privada tiene todos sus datos
privados, y un enum privado, todas sus variantes. Desde otro archivo, usar
`caja.doble` es un error:

```text
error: 'caja.doble' es privado de su módulo
  = ayuda: lo que se declara con private solo se puede usar dentro de su archivo
```

Así puedes cambiar lo privado de un módulo sin romper los programas que lo usan:
solo dependen de lo público. Un valor de un tipo privado sí puede salir del
módulo (si una función pública lo devuelve), pero desde afuera no se puede
nombrar su tipo ni crear uno. Y como los módulos no tienen `init`, un proceso
privado lo tiene que iniciar con `start` otro proceso de su propio módulo.

## Paquetes: módulos de otros

Un módulo que escribió otra persona, publicado en un repositorio git, es un
**paquete**. Se nombra por la dirección del repositorio, sin `https://`, y se
usa igual que un módulo, con su nombre delante:

```text
use "github.com/ana/json"

init {
    print(json.parse("[1, 2]"))
}
```

Las versiones de un paquete son los tags de su repositorio: `v1.0.0`,
`v1.2.3`... Lo que usa un proyecto se anota en un archivo **`duna.toml`**, en
la carpeta del proyecto, y lo maneja `dunac pkg`:

```sh
dunac pkg init                        # crea duna.toml
dunac pkg add github.com/ana/json     # agrega la última versión
dunac run programa.duna
```

```text
[package]
name = "mi_juego"
version = "v0.1.0"

[deps]
"github.com/ana/json" = "v1.2.0"
```

`dunac pkg add` baja el paquete una sola vez a una carpeta compartida por todos
tus proyectos, y anota en **`duna.lock`** la versión exacta y una huella de sus
archivos. Si alguien cambiara esa versión después (moviendo el tag, por
ejemplo), la huella ya no coincidiría y `dunac pkg` no la usaría. Compilar no
descarga nada ni revisa las huellas: si a otra computadora le falta un paquete,
`dunac pkg sync` lo baja, y `dunac pkg verify` revisa que nadie haya tocado los
archivos de la carpeta compartida.

| Comando | Hace |
|---|---|
| `dunac pkg add ruta@v1.2.3` | agrega una versión dada |
| `dunac pkg update` | sube los paquetes a su última versión, sin saltar de `v1` a `v2` |
| `dunac pkg remove ruta` | lo quita |
| `dunac pkg list` | muestra los paquetes, también los que piden tus paquetes y los de `[replace]` |
| `dunac pkg vendor` | copia los paquetes en `vendor/`, dentro del proyecto |

Un paquete también puede usar otros paquetes. Si dos piden versiones distintas
del mismo, se usa la mayor: una versión nueva de la misma serie (`v1.x`) tiene
que seguir sirviendo a quien pedía una más vieja. Si piden series distintas
(`v1` y `v2`), no se mezclan sin aviso: es un error hasta que elijas una con
`dunac pkg add ruta@v2.0.0`, y entonces `dunac pkg` te avisa a qué paquete le
pidieron la otra.

Para publicar tu propio paquete: un repositorio con un `duna.toml` cuyo `name`
diga el nombre del módulo, un archivo `<name>.duna` con lo que se usa, y un tag
`v1.0.0`. En el IDE de Android, los paquetes se agregan desde el menú ⋯ del
proyecto, en **Paquetes…**.

### Paquetes que usan C: sqlite

Un paquete puede llamar a una biblioteca de C (capítulo 13) y declararla en su
`duna.toml`, con `libs = "sqlite3"`: quien lo usa no tiene que hacer nada más. Uno
así es `duna-sqlite`, para guardar datos en una base SQLite (hace falta tener
instalada la biblioteca, con sus archivos de desarrollo):

```text
dunac pkg add github.com/xace-subnormal/duna-sqlite
```

Los ejemplos del repositorio de Duna usan la copia de `packages/`, con `[replace]`,
que apunta a una carpeta en vez de descargar. Sirve también para probar un cambio en
un paquete antes de publicarlo:

```text
[replace]
"github.com/xace-subnormal/duna-sqlite" = "../duna/packages/sqlite"
```

Lo importante de una base de datos es **no armar el SQL con los datos**: si el
nombre viene del usuario y se pega en el texto, un nombre como
`x'); drop table gente; --` cambia lo que hace la sentencia. Por eso las
sentencias llevan `?` y los valores van aparte, en una lista:

```text
use "github.com/xace-subnormal/duna-sqlite"

init {
    let db = sqlite.open(":memory:") else sqlite.Db(path: "")
    let _ = sqlite.script(db, "create table gente(nombre text, nota real)") else 0
    let _ = sqlite.exec(db, "insert into gente values (?, ?)", [sqlite.Text("Ana"), sqlite.Real(7.5)]) else 0
    let rs = sqlite.query(db, "select nombre from gente where nota > ?", [sqlite.Real(5.0)]) else sqlite.Rows([], [])
    print(rs.rows |> map(f => sqlite.as_text(f[0]) else ""))     // ["Ana"]
    let cerrada = sqlite.close(db)
}
```

Cada valor es un `sqlite.Value` (`Null`, `Int`, `Real`, `Text` o `Blob`), y
`sqlite.as_text`, `as_int`... lo leen, con un error si es de otra clase. La base
abierta es un valor más (`sqlite.Db`), así que puede ir en un dato de una arena y
usarse desde varios procesos; como llaman a C, esos procesos corren solos.
`examples/agenda/` es una agenda completa en unas 60 líneas.

Otro ejemplo del repositorio, `packages/png_c`, lee imágenes PNG (con zlib, otra
biblioteca de C) a una `graphics.Image`, la misma que usan `graphics`, `three` y
`sandstorm` (capítulo 14):

```text
use "github.com/xace-subnormal/duna-png-c"

let img = try png_c.decode(try read_bytes("pasto.png"))
```

`examples/png_cube/` pone una imagen en las caras de un cubo que gira. Está para
mostrar cómo se envuelve una biblioteca de C: en un programa tuyo, `use png`, de la
biblioteca estándar, hace lo mismo sin C ni paquetes.

## Pruebas: dunac test

Un bloque `test "nombre" { ... }` comprueba que tu código hace lo que debe. Adentro
se escribe como en `init` (puedes usar `let`, llamar a tus `fn` e imprimir), más
`assert(condición)` o `assert(condición, "mensaje")`. Un test no carga arenas ni
arranca procesos: prueba las `fn` y los valores.

```duna
fn promedio(xs: []float) float = sum(xs) / float(len(xs))

test "promedio de tres" {
    assert(promedio([1.0, 2.0, 6.0]) == 3.0)
}

test "promedio de uno" {
    assert(promedio([5.0]) == 4.0, "un solo número")
}
```

`dunac test archivo.duna` los corre, cada uno en su propio proceso y varios a la vez,
y muestra un informe. Cuando un `assert` de una comparación falla, dice los dos
valores:

```salida
ok    promedio de tres (0 ms)
FALLA promedio de uno (0 ms)
      assert falló: línea 8: assert(promedio([5.0]) == 4.0): esperaba 4.0, fue 5.0 (un solo número)
1 bien, 1 mal
```

`dunac run` y `dunac build` no compilan los tests, así que pueden vivir junto al
código, también dentro de un módulo (`dunac test mimodulo.duna`). Si prefieres
separarlos, ponlos en un archivo que termine en `_test.duna`, que use el módulo y
no necesite `init`. `dunac test carpeta` busca en la carpeta (y sus subcarpetas)
todos los archivos con tests. Con `--filter texto` corre solo los tests cuyo nombre
lo contiene, y `-j 2` limita cuántos corren a la vez.

## Ejercicios

1. Escribe un módulo `temperaturas.duna` con funciones para convertir entre
   Celsius y Fahrenheit, y un programa que lo use para mostrar una tabla de 0 a
   100 grados Celsius de 20 en 20.
   ([solución](soluciones/12-temperaturas.duna) y su
   [módulo](soluciones/modulos/temperaturas.duna))
2. Lee `lib/text.duna` y explica cómo funciona `reverse_text`. Después
   escribe `es_palindromo(s: string) bool` usándola (sin distinguir mayúsculas).
   ([solución](soluciones/12-palindromo.duna))

Siguiente: [unsafe y C](13-unsafe.md).
