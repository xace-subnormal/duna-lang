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
`Chunk { start }`. Quedaron `regex.matches` y `Match { begin, end }`.

Dentro de un módulo, el nombre siempre va con prefijo (`regex.match`) o detrás de un
punto (`m.start`), donde una palabra clave no es ambigua.

**Qué ayudaría:** aceptar palabras clave como nombres de `fn` de módulo y de campos,
que siempre se usan con prefijo o después de `.`.
