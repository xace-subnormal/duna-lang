# Fricciones

Lo que estorbó al escribir bibliotecas en Duna (rama `bibliotecas`: sqlite, png,
regex, redis y websocket). Cada una con un ejemplo mínimo, qué pasa, cómo se
esquivó y qué ayudaría. No son errores del compilador (salvo donde se dice): son
lugares donde el lenguaje obliga a dar un rodeo.

## 1. Un puntero de C no puede guardarse, y no se convierte a `int`

```duna
extern fn malloc(n: int) *u8
arena A {
    data P: *u8 = malloc(8)     // error: un dato no puede ser un puntero
}
```

Tampoco hay `int(p)` («'int' necesita un número, pero recibió *u8»), ni punteros a
punteros (`**u8`: «se esperaba el tipo al que apunta»). Una biblioteca de C que
devuelve un objeto (`sqlite3*`, `sqlite3_stmt*`) no tiene dónde dejarlo entre una
llamada y otra, y las funciones que lo devuelven por un parámetro
(`sqlite3_open(ruta, &db)`) piden un `sqlite3**`.

**Cómo se esquivó** (`packages/sqlite`): el objeto se declara como `int` en los
`extern fn` (`extern fn sqlite3_step(st: int) i32`), que en 64 bits se pasa igual
que un puntero; el `sqlite3**` es una celda de 8 bytes de `malloc` vista como
`*int`, y el objeto se guarda en un struct (`type Db { handle: int }`), que sí puede
ir en un dato. Funciona, pero el compilador ya no distingue un número de un
puntero, y el que devuelve un `char*` por parámetro (como `pzTail` de
`sqlite3_prepare_v2`) no se puede leer como texto: se usó `sqlite3_sql(st)` para
saber dónde terminó la sentencia.

**Qué ayudaría:** un tipo opaco para objetos de C que pueda ir en datos (como un
`int` con nombre propio, sin aritmética), o al menos `int(p)` y `*u8(n)` dentro de
`unsafe`, y `**T`.

## 2. Un `!T` no puede ser parámetro

```duna
fn mostrar(r: !int) string = match r {      // error: un parámetro no puede ser !int
    ok(n) => "{n}"
    error(e) => e
}
```

Para probar una biblioteca hay que imprimir el error de muchas llamadas distintas.
Como el resultado no se puede pasar a una función que lo muestre, cada llamada
repite su `match ... { ok(x) => ..., error(e) => e }`, o se escribe un envoltorio por
cada función de la biblioteca (`tests/sqlite/sqlite.duna` tiene `consulta`,
`ejecutar` y `guion`, que solo se diferencian en qué llaman).

**Qué ayudaría:** aceptar `!T` como parámetro (el valor ya está manejado por quien
llama: es un dato más), o una función incluida `describe(r)` que dé el valor o el
mensaje.

## 3. `acc + [x]` copia todo `acc` cuando `x` reserva memoria

```duna
fn crecer(n: int, acc: [][]int) [][]int = if n == 0 { acc } else { crecer(n - 1, acc + [[n]]) }
init { print(len(crecer(20000, []))) }    // ~1 s; con 50 000, «sin memoria»
```

`acc + [x]` agrega en su lugar solo si `acc` es lo último reservado en la memoria
temporal (`duna_slice_concat`). Con `[]int`, `[]string` de literales o structs sin
slices, eso se cumple y tres millones de vueltas toman 0,1 s. Pero si calcular `x`
reserva memoria (un slice, un texto leído, un `[]Value` con textos), `x` queda
después de `acc`, y cada vuelta copia `acc` entero: cuadrático en tiempo y en
memoria. Leer las filas de una consulta de SQLite así se quedaba sin memoria a las
50 000 filas.

**Cómo se esquivó** (`sqlite.leer`): las filas se leen en tandas de 64, 128,
256... con un `map` por tanda (cada `map` arma su slice de una vez), y al final un
`fold(tandas, [], (acc, t) => acc + t)` junta las tandas, que ya existen, así que
ese sí agrega en su lugar. Un millón de filas: 0,8 s. Como el `map` no puede parar
a la mitad, una celda de C (`*int`) anota cuándo terminó la sentencia y las vueltas
que sobran no hacen nada.

**Qué ayudaría:** que `acc + [x]` copie solo `x` al final cuando `acc` es del bucle
(como el `with` de un `fold` dueño del acumulador), o un constructor de slices con
capacidad (ya anotado en `docs/madurez.md`).

## 4. `[]` dentro de una tupla no toma el tipo de la otra rama

```duna
fn g() (int, []int) = (1, [2])
init {
    let (a, b) = if true { g() } else { (0, []) }
    print(a, b)
}
```

```text
error: no puedo deducir $1 al crear (2): los argumentos no lo dicen
  = ayuda: escribe el tipo donde lo guardas, por ejemplo: let x: (2)[int, int] = ...
```

Un `[]` suelto en una rama sí toma el tipo de la otra; dentro de una tupla, no. Y
el mensaje muestra nombres internos (`$1`, `(2)`): la tupla es un struct genérico
del sistema por dentro, y el error habla de él. **Esto sí parece un error del
compilador** (del mensaje, al menos). Se esquivó anotando:
`let r: (int, [][]Value) = if ... ; let (fin, filas) = r`.

## 5. Un proceso de fondo no puede llamar a C

Un proceso que llama a un `extern fn` (o a una `fn` con `unsafe`) corre solo y en
su oleada, y uno `background` no puede llamarlos. Es lo correcto para C que no
es seguro entre hilos, pero SQLite sí lo es (compilado en modo serializado), y una
consulta larga congela todas las oleadas mientras dura. No hay forma de decir «esta
biblioteca de C se puede llamar desde un hilo de fondo».

**Qué ayudaría:** una marca para `extern fn` seguras entre hilos (o por paquete,
en `duna.toml`), que permita usarlas en procesos de fondo.

## 6. `else` atrapa la tubería que sigue

```duna
fn xs() ![]int = [3, 1, 2]
init {
    print(xs() else [] |> map(x => x * 2))
}
```

```text
error: no puedo saber de qué tipo es este slice vacío
```

Se lee como `xs() else ([] |> map(...))`: el valor alternativo se lleva la tubería
entera, y la tubería no se aplica al resultado bueno. Con un valor alternativo que
no es `[]` compila, y entonces el error pasa en silencio: `nums() else [0] |>
map(f)` aplica `f` solo cuando falla. Se esquivó con paréntesis:
`(list_dir(carpeta) else []) |> filter(...)` (`tests/png/png.duna`), y en
`tests/sqlite` con un `let` anotado.

**Qué ayudaría:** que `|>` ate más fuerte que `else` del lado derecho, o un aviso
cuando el valor alternativo de un `else` empieza una tubería.

## 7. Las llaves de un patrón se interpolan en silencio

```duna
init {
    print("\\d{4}-\\d{2}")      // imprime \d4-\d2
}
```

Una expresión regular usa llaves para repetir (`\d{4}`), y en un texto normal
`{4}` es una interpolación válida: el número 4. El patrón cambia sin ningún aviso
y busca otra cosa (`\d4` es «un dígito y después un 4»). Pasó en la primera
versión de `tests/lib/regex.duna`. Con `{n,m}` sí hay error (`{3,1}` no es una
expresión), pero con `{n}` no. Además cada `\` del patrón va doble.

**Cómo se esquivó:** los patrones van en textos crudos `` `\d{4}` ``, sin escapes ni
interpolación; la BIBLIA y el tutorial lo recomiendan. Pero un patrón que necesita
interpolar algo (`"^{prefijo}\\d+"`) vuelve a tener el problema: hay que escribir
`{{4}}`.

**Qué ayudaría:** un aviso cuando lo interpolado es solo un literal (`{4}`,
`{"x"}`), que casi nunca es lo que se quiso.

## 8. Una palabra reservada no puede ser nombre de función ni de campo

`regex.match(re, s)` era el nombre natural (el pedido decía `match`), pero `match`
es palabra clave: `fn match(...)` da «'match' es una palabra reservada». Lo mismo
con un campo `start` (`Match { start, end }`, como en Python): `start` también es
palabra clave, y `m.start` no se puede escribir. En `packages/png` pasó con
`Chunk { start }`. Quedaron `regex.matches` y `Match { begin, end }`. En
`lib/websocket.duna`, la variante `Binary(conn, data)` tampoco se pudo escribir
(`data` es palabra clave): quedó `Binary(conn, bytes)`.

Dentro de un módulo, el nombre siempre va con prefijo (`regex.match`) o detrás de un
punto (`m.start`), donde una palabra clave no es ambigua.

**Qué ayudaría:** aceptar palabras clave como nombres de `fn` de módulo y de campos,
que siempre se usan con prefijo o después de `.`.

## 9. Un módulo con procesos obliga a cargar su arena, y no reexporta tipos

`lib/redis.duna` tiene una arena (`Client`) y procesos. Un programa que solo quiere
armar un comando o leer bytes de RESP, sin red, no puede usarlo:

```duna
use redis
init { print(redis.command(["PING"])) }
```

```
error: el proceso 'redis.deliver' usa datos de la arena 'redis.Client', pero esa
arena nunca se carga, así que el proceso nunca correría
```

**Cómo se esquivó:** lo puro quedó en otro módulo, `lib/resp.duna`, y `redis` lo
usa. Pero un módulo no puede reexportar los tipos de otro, así que quien nombra
`resp.Value` (en una firma o en un `match` con prefijo) tiene que escribir
`use redis` **y** `use resp`. `redis` repite a mano las funciones más usadas
(`fn as_int(v: resp.Value) !int = resp.as_int(v)`).

**Qué ayudaría:** que un proceso de un módulo cuya arena no se carga sea un aviso
(o nada) en lugar de un error, cuando el programa tampoco lo inicia; y alguna forma
de reexportar (`pub use resp`).

## 10. Las conexiones de líneas no sirven para protocolos binarios

RESP (Redis) y WebSocket son protocolos de bytes con su propio formato. Con lo que
había:

- `connect` (líneas): quita el `\r` antes de cada `\n` y `send` agrega un `\n`. Un
  valor de Redis con `\r\n` adentro (`SET k "a\r\nb"`), o los bytes de un frame de
  WebSocket, se corrompen.
- `connect_binary`: pone 4 bytes de largo delante de cada mensaje y los espera al
  leer. Ningún servidor Redis ni WebSocket habla así.

**Cómo se resolvió:** este sí era un cambio imprescindible en el runtime y el
compilador, el único de la rama: conexiones **de flujo** (`listen_stream`,
`listen_stream_public`, `connect_stream`), binarias sin el largo. Lo que llega se
publica en `Packet` tal cual y `send_bytes` escribe tal cual; un `Packet` vacío es
el fin del flujo. Son unas 60 líneas en `runtime/binario.inc` (que reutilizan todo
lo de las binarias) y las tres entradas en `sema.cpp`/`codegen.cpp`.

## 11. Un evento por activación: publicar varios necesita una cola

Un trozo de red puede traer varias respuestas de Redis. `on each(redis.Reply)`
debería ver cada una, pero un proceso publica un solo valor por dato en cada
activación: si `receive` asigna `Reply` tres veces, `each` solo ve la última.
Tampoco sirve que el proceso se active a sí mismo (escribir un dato que él mismo
lee con `on changed`): no se repite.

```duna
process publicar
    on    each(Packet)
    write Reply
= {
    Reply = 1
    Reply = 2   // on each(Reply) ve solo el 2
}
```

**Cómo se esquivó:** `receive` encola las respuestas en un dato privado y hace
`start deliver`; `deliver` es `on next`, publica una por oleada y se detiene con
`stop deliver` cuando la cola queda vacía. Funciona, y el orden se conserva, pero
son dos procesos y una cola para algo que se dice en una línea.

**Qué ayudaría:** una forma de publicar varios eventos de una vez (por ejemplo,
asignar un slice a un dato `event` y que cada elemento sea una activación de
`each`).

## 12. print no escapa \r dentro de un texto en un struct

`print(resp.Bulk("a\r\nb"))` muestra `resp.Bulk(s: "a` + un retorno de carro real +
`\nb")`: el `\n` sale escapado, pero el `\r` sale crudo. En una terminal la línea
se pisa, y en un archivo de salida esperada queda un byte invisible.

**Cómo se esquivó:** `tests/redis_cliente.duna` cambia `"\r"` por `"\\r"` antes de
imprimir.

**Qué ayudaría:** escapar `\r` y `\t` (y los demás controles) igual que `\n`.

Una nota más sobre la 3: en `lib/resp.duna`, `saltar` leía el largo de cada valor
con `parse_int(from_bytes(...))`, que arma un texto. Con eso el acumulador de
`posiciones` dejaba de crecer en su lugar y leer 200 000 respuestas tardaba 50 s; leer
el número directamente de los bytes (sin reservar nada) lo bajó a 0,3 s. Nada avisa
que una función llamada en el paso cambió la complejidad del todo.

## 13. `each` ve el valor inicial al cargar la arena

Un dato que se usa como evento (`redis.Reply`, `websocket.Incoming`) dispara
`on each` una vez al cargar la arena, con su valor inicial, aunque nadie lo haya
publicado:

```duna
arena A { data Evento: int = 5 }
process ver
    on   each(Evento)
    read Evento
= print("llegó", Evento)    // imprime "llegó 5" sin que nadie escriba Evento
init {
    load A
    start ver
}
```

**Cómo se esquivó:** los valores iniciales son reconocibles (`Response(0, Nil)`,
`Closed(0, 0, "")`: la conexión 0 no existe) y los programas los saltan
(`if redis.Reply.n > 0`). La documentación lo avisa, pero es fácil de olvidar.

**Qué ayudaría:** una forma de declarar un dato como evento (`event Reply:
Response`), que no tenga valor hasta que alguien lo publique.

## 14. No hay una fuente de azar del sistema

Un cliente WebSocket tiene que enmascarar cada frame con 4 bytes impredecibles, y la
clave del saludo también tendría que serlo. `lib/random` es un PCG32 que necesita
una semilla, y la BIBLIA anuncia un dato del sistema `Random` que todavía no existe.
`read_bytes("/dev/urandom")` lee el archivo entero (no termina), y no sirve en
Windows.

**Cómo se esquivó:** `websocket.dial` siembra un generador con `Now` (en
microsegundos) y el número de la conexión, y cada frame usa los siguientes 4 bytes.
Para lo que protege la máscara (que un script hostil en un navegador no controle los
bytes que ve un proxy) alcanza en un cliente que no corre código ajeno, pero no es
azar del sistema; así quedó documentado en la BIBLIA.

**Qué ayudaría:** el dato `Random` (o una función `random_bytes(n)` en procesos), del
generador del sistema operativo.

## 15. Un `if` sin `else` como brazo de `match`, antes de `else =>`

```duna
match e {
    Closed(c) => if c != 0 { print(c) }
    else => {}           // error: se esperaba '{' o 'if' después de else
}
```

El `else =>` del último brazo se lee como el `else` del `if` de arriba. También: un
brazo que es una asignación (`Text(c, s) => Send = [...]`) da «se esperaba ',' o un
salto de línea entre casos»; necesita llaves.

**Cómo se esquivó:** llaves alrededor del brazo (`Closed(c) => { if ... }`), con un
comentario en `examples/websocket/chat.duna`.

**Qué ayudaría:** que el parser no tome `else` como continuación de un `if` cuando
lo sigue `=>`.

## 16. Detalles más chicos

- `contains(xs, x)` con un slice no existe (solo textos y diccionarios): quedó
  `xs |> filter(g => g == c) |> count > 0`. Ya existe `lists.has`, pero hay que
  usar otro módulo para algo tan básico, y el mensaje de error no lo sugiere.
- `b == range(n) |> map(f)` da «no se puede comparar []u8 con flujo de u8»: el
  resultado de una tubería todavía no es un slice. Hay que guardarlo antes en un
  `let x: []u8 = ...`. Pasa lo mismo cuando un brazo de `match` devuelve
  `xs |> map(f)` y otro devuelve un slice («los casos del match producen tipos
  distintos: []Inst y flujo de Inst», en el `(?i:...)` de `lib/regex.duna`).
- Una `fn` no puede llamar a `connect_stream` (es un efecto), así que un ayudante
  para «conectar y armar el `Dial`» no se puede escribir: el `connect_stream` se
  repite en cada proceso que conecta (`tests/websocket_cliente.duna`).
