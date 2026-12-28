# La biblia de Duna

Todo (o casi todo) lo que hay que saber de Duna en un solo lugar: el lenguaje
completo, la biblioteca, los gráficos y la GPU, el paralelismo, la memoria, las
herramientas y cómo está hecho el compilador. Para aprender desde cero, mejor el
tutorial [Duna: de cero a experto](tutorial/README.md); esto es para consultar.

El lenguaje se escribe en inglés: las palabras clave, los datos del sistema
(`Screen`, `Keys`, `Frame`...), las funciones incorporadas y la biblioteca
estándar. Los mensajes de error salen en inglés, o en español si el sistema está en
español (`LANG=es_...`); `DUNA_LANG=es` o `--lang=es` (y `en`) lo eligen a mano.
Este documento está en español, con los mensajes en español.

- [Instalar](#instalar)
- [Comandos](#comandos)
- [El lenguaje en una página](#el-lenguaje-en-una-página)
- [Biblioteca estándar](#biblioteca-estándar)
- [Paquetes del repositorio](#paquetes-del-repositorio)
- [Gráficos](#gráficos)
- [GPU: sandstorm](#gpu-sandstorm)
- [Recarga en caliente (experimental)](#recarga-en-caliente-experimental)
- [Paralelismo](#paralelismo)
- [unsafe](#unsafe)
- [Archivos](#archivos)
- [Memoria](#memoria)
- [Lo que revisa el compilador](#lo-que-revisa-el-compilador)
- [Respuestas a las preguntas abiertas](#respuestas-a-las-preguntas-abiertas)
- [Benchmark: 3 millones de cubos](#benchmark-3-millones-de-cubos)
- [Herramientas](#herramientas)
- [Dialecto MLIR](#dialecto-mlir)
- [Cómo está hecho](#cómo-está-hecho)
- [Plataformas](#plataformas)

## Instalar

En Linux (x86_64, con glibc 2.35 o posterior, o con musl) y en Windows 10 y 11 (en
PowerShell), los binarios del último release se instalan con:

```sh
curl -fsSL https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.sh | sh
```

```powershell
irm https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.ps1 | iex
```

Los dos comprueban la suma SHA-256 de la descarga y que `dunac` ande antes de reemplazar
una instalación anterior. Repetir el comando actualiza.

| | Linux | Windows |
|---|---|---|
| Dónde queda | `~/.local/share/duna`, con un enlace en `~/.local/bin/dunac` | `%LOCALAPPDATA%\Duna`, con su `bin` en el PATH del usuario |
| Otra carpeta | `DUNA_HOME`, y `DUNA_BIN` para el enlace | `$env:DUNA_HOME` |
| Otra versión | `DUNA_VERSION=0.14.3` | `$env:DUNA_VERSION = '0.14.3'` |
| Quitarla | `curl ... \| sh -s -- --uninstall` | `$env:DUNA_UNINSTALL = 1` y el mismo comando |

En Linux las variables van delante de `sh`: `curl ... | DUNA_VERSION=0.14.3 sh`.

Es la versión JIT (ver [release/LEEME.md](release/LEEME.md)): `dunac jit` no necesita nada
más; `dunac run` y `dunac build` necesitan un compilador de C. Para compilar Duna desde el
código, ver el [README](README.es.md#compilar-desde-el-código).

## Comandos

`make install PREFIX=...` instala `PREFIX/bin/dunac` y `PREFIX/lib/duna/` (el
runtime `duna_rt.o` y la biblioteca estándar en `std/`); `make uninstall PREFIX=...`
los quita. `DUNA_RT` y `DUNA_LIB` permiten usar otros.

| Comando                          | Qué hace                                    |
|----------------------------------|---------------------------------------------|
| `dunac run prog.duna`            | compila y ejecuta                           |
| `dunac jit prog.duna`            | compila en memoria y ejecuta dentro de `dunac`, sin enlazar (ver abajo) |
| `dunac build prog.duna -o prog`  | genera un ejecutable                        |
| `dunac dist prog.duna [-o carpeta]` | arma una carpeta para distribuir el programa (ver [Distribuir un programa](#distribuir-un-programa)) |
| `dunac qoa música.wav [-o x.qoa] [--mono]` | convierte un WAV a QOA (ver [wav, qoa y audio](#wav-qoa-y-audio)) |
| `dunac gltf modelo.glb ...` | revisa modelos 3D: tamaño, texturas, esqueleto y animaciones (ver [gltf](#gltf)) |
| `dunac check prog.duna`          | solo revisa errores y avisos                |
| `dunac check --json prog.duna`   | lo mismo, como datos para un editor (archivo, línea, columnas, mensaje) |
| `dunac ir prog.duna [--opt]`     | muestra el LLVM IR, sin o con optimizar     |
| `dunac plan prog.duna`           | muestra el orden de los procesos y cuáles corren en paralelo |
| `dunac test [archivo o carpeta]` | corre los bloques `test "..."` (ver [Pruebas](#pruebas-dunac-test)) |
| `-O0`                            | desactiva las optimizaciones                |
| `-march=native`                  | usa todas las instrucciones de este procesador (AVX2, AVX-512...) |
| `-lfoo`                          | enlaza una biblioteca de C (para `extern fn`) |
| `--lang=es` / `--lang=en`        | idioma de los mensajes (también `DUNA_LANG`; por omisión, el del sistema) |

Al ejecutar, `DUNA_THREADS=n` fija la cantidad de hilos (`1` = todo secuencial) y
`DUNA_TRACE=1` muestra cada oleada (ver [Oleadas](#oleadas)).

## El lenguaje en una página

```
// Comentarios con //. Las instrucciones se separan con saltos de línea (o ;).

arena Estado {                       // datos con el mismo tiempo de vida
    data Contador: int = 0           // todo dato lleva valor inicial
    data Muestras: []float = []
}

const lado = 8                       // constante: un valor fijo, sin paréntesis al usarla

fn doble(x: int) int = x * 2         // función pura, de una expresión
fn cuadrado(x: float) = x * x        // el tipo de retorno se puede deducir

process contar                       // proceso: trigger + datos que usa + cuerpo
    on     tick(100ms)
    update Contador
= Contador + 1                       // el valor se guarda en el único dato escrito

process mostrar
    on changed(Contador)             // los datos del trigger se pueden leer
= {
    let mitad = Contador / 2         // let: inmutable
    var veces = 1                    // var: cambia (solo dentro de procesos)
    if Contador > 3 { veces = 2 }
    print("contador:", Contador, mitad, veces)
    if Contador >= 5 { exit() }
}

init {                               // configuración inicial, no es un main
    load Estado
    start contar
    start mostrar
}
```

**Palabras clave (30):** `use type arena data fn const extern process on read write update
init load unload start stop let var if else and or not true false try unsafe with match`.

**Tipos:** `int` (i64), `float` (f64), `bool`, `string`, structs declarados con
`type`, tuplas (`(int, string)`) y slices de todos ellos: `[]int`, `[]string`, `[]Vec2`... También se aceptan `i64` y `f64`.
Los slices se anidan: `[][]int` (`[[1, 2], [], [3]]`), `[][]string`, `[][string: int]`
(un slice de diccionarios) o `[][][]float`. `m[i][j]` toma un elemento; se imprimen,
comparan (`==`), ordenan (en orden lexicográfico), pasan por las tuberías y los
genéricos (`fn f[T](xs: [][]T)`), van en campos, variantes y diccionarios, y al
publicarlos, guardarlos o mandarlos por `each` se copian enteros (copia profunda).
Un slice no se modifica: `xs with [2: 9, 0: 1]` es una copia con esas posiciones
cambiadas (cada una debe existir, como en `xs[i]`; los valores se calculan con el
`xs` de antes, así que `xs with [0: xs[1], 1: xs[0]]` intercambia dos). En un
`fold` cuya función solo devuelve el acumulador (solo o con `acc with [...]`) y lo
lee con `acc[i]` o `len(acc)`, el compilador lo copia una vez y lo cambia en su
lugar, así que llenar una tabla con `fold(ceros, (t, x) => t with [f(x): x])`
cuesta lo mismo por elemento con 10 que con un millón.
Un `[]` vacío (o un `[:]`) toma su tipo del contexto: los otros elementos de un
literal (`[[1], []]`), el tipo anotado del `let`, el que devuelve la función, el
del parámetro o campo que lo recibe, la otra rama de un `if` o los otros casos de
un `match`, el otro lado de `==` o `+`, y en `fold([], f)` lo que `f` hace con el
acumulador (`fold([], (acc, x) => acc + [x * x])`, `fold([:], (m, w) => m with
[w: (m[w] else 0) + 1])`). Dentro de una tupla también: en
`if ok { g() } else { (0, []) }`, el `[]` toma el tipo del segundo elemento de
`g()`. Si nada lo dice, es un error que pide anotarlo.
Para ahorrar memoria hay `i32`, `u8` (de 0 a 255) y `f32`: un `[]u8` ocupa un
byte por elemento. Un número literal toma el tipo que hace falta (`x * 2` con
`x: float`, `b + 1` con `b: u8`), y es un error si no cabe (`let b: u8 = 300`).
Entre variables la conversión es explícita: `float(n)`, `int(x)`, `i32(x)`,
`u8(x)`, `f32(x)`. Los enteros dan la vuelta al desbordarse (`u8(250) + 10` es 4;
`u8(300)` es 44, y el mínimo dividido entre -1 es el mismo mínimo); de real a entero
se trunca hacia cero. Una expresión no puede anidarse más de 1000 niveles
(paréntesis, bloques o una cadena `a + b + ...`): divídela con `let` o en funciones.
Los literales enteros pueden llevar `_` como separador (`1_000_000`) y escribirse en
hexadecimal (`0xff`, `0xCBF2_9CE4`) o en binario (`0b1010`). Los hexadecimales y
binarios son el **patrón de 64 bits**: `0xFFFFFFFFFFFFFFFF` es `-1` y
`0x8000000000000000` es el mínimo de `int`, lo útil en hashes. Más de 64 bits es un
error. `dunac fmt` los deja como están escritos.

**Expresiones:** `+ - * / %`, `== != < <= > >=`, `and or not`, `xs[i]`
(con comprobación de rango), trozos `xs[a:b]`, `xs[a:]`, `xs[:b]` (sin copiar),
`[1, 2, 3]`, `xs + ys` (concatena), bloques `{ ... }` cuyo valor es la última
expresión, e `if c { a } else { b }` como expresión.

**Strings:** texto UTF-8 inmutable.

```
let nombre = "Ana"
"hola {nombre}, tienes {edad + 1} años"   // interpolación; {{ y }} escriben llaves
"\e[2J"                                   // \n, \t, \r, \", \\ y \e (ESC, para códigos ANSI de la terminal)
"\u{F1}and\u{FA} \u{1F600}"               // un carácter Unicode por su código (1 a 6 dígitos hex), en UTF-8
"\x0d\x0a"                                // un byte por su valor (2 dígitos hex): puede no ser UTF-8
`varias
líneas {sin} \interpolar`                // texto crudo, como en Go: tal cual, sin escapes
"a" + "b"                                 // concatenación
a == b, a < b                             // comparación (orden lexicográfico)
str(x)                                    // cualquier valor, con el formato de print
int("42") else 0, try float(s)            // leer números: devuelven !int y !float
```

`\u{...}` da un error de compilación si el código no es un carácter (más allá de
`10FFFF` o un sustituto `D800`–`DFFF`). Como en Go, un texto crudo `` `...` `` no
interpreta escapes y además **descarta los `\r`**: así un archivo guardado con
finales de línea de Windows (`\r\n`) da el mismo texto que uno de Unix. Para un
`\r` de verdad, usa `"\r"`.

| Función | Resultado |
|---|---|
| `len(s)` | cantidad de caracteres (no de bytes): `len("ñandú")` es 5 |
| `s[i]`, `s[a:b]`, `s[a:]`, `s[:b]` | un carácter o un trozo; las posiciones cuentan caracteres |
| `find(s, t)` | posición (en caracteres) de la primera aparición de `t`, o -1 |
| `contains(s, t)`, `starts_with(s, t)`, `ends_with(s, t)` | `bool` |
| `split(s, sep)` | `[]string`; con `sep` vacío, separa en caracteres |
| `join(xs, sep)` | une un `[]string` |
| `trim(s)` | sin espacios ni saltos de línea al principio y al final |
| `upper(s)`, `lower(s)` | también con tildes, diéresis y ñ |
| `replace(s, viejo, nuevo)` | reemplaza todas las apariciones |
| `chars(s)` | `[]string`: cada carácter UTF-8 por separado: `chars("ñu")` es `["ñ", "u"]` |
| `lines(s)` | `[]string`: las líneas, sin el `\n` ni el `\r` de un `\r\n`; un `\n` al final no agrega una línea vacía |
| `parse_int(s, base)` | `!int`: un entero en base 2 a 36 (`parse_int("ff", 16)` es 255), con signo y espacios opcionales; falla si no lo es o no cabe en `int` |
| `fixed(x, d)` | `x` con `d` decimales (0 a 20), como `printf("%.*f")`: `fixed(3.14159, 2)` es `"3.14"` (un medio exacto va al par: `fixed(2.5, 0)` es `"2"`). Para rellenar: `text.pad_left(s, n, "0")` |
| `bytes(s)` | los bytes UTF-8 del texto, como `[]u8` (una copia) |
| `from_bytes(b)` | `!string`: el texto de esos bytes; falla si no son UTF-8 válido, con la posición del primer byte malo |
| `code(s)` | `int`: el código Unicode del primer carácter (`code("ñ")` es 241); un texto vacío es un error en ejecución, y un byte que no es UTF-8 válido da 65533 (U+FFFD) |
| `char(n)` | el texto de un carácter desde su código (`char(65)` es `"A"`); un código que no es un carácter (negativo, más allá de U+10FFFF o un sustituto U+D800–U+DFFF) da el carácter de reemplazo `"�"` (U+FFFD) |

Los strings pueden ir en datos, variables, parámetros, campos de structs y slices.
`print` los muestra tal cual, y entre comillas dentro de structs y slices. Ver
`examples/textos.duna`.

**Structs:**

```
type Vec2 { x: float, y: float }      // campos separados por coma o salto de línea

let a = Vec2(1.0, 2.0)                // por posición
let b = Vec2(y: 5.0)                  // por nombre; los campos omitidos valen cero
a.x                                   // acceso a campo (también Dato.campo)
a + b, a - b, -a                      // campo a campo
a * 2.0, 2.0 * a, a / 2.0             // por un número del mismo tipo que los campos
a == b, a != b
a with { y: 0.0 }                     // copia de a con esos campos cambiados
xs |> map(p => p.pos) |> sum          // sum y fold también funcionan con structs; fold, también con slices y diccionarios
```

Los structs pueden anidarse (`Particula { pos: Vec2, vel: Vec2 }`) y tener campos
slice (`Equipo { nombre: string, jugadores: []Jugador }`): al publicarse, sus
elementos se copian a la arena del dato junto con los strings. Los `[]Struct`
guardan los elementos uno tras otro (AoS). Un dato no se modifica campo a campo:
se asigna un valor completo (`Local = Local with { jugadores: Local.jugadores + [j] }`).
Dos slices son iguales (`==`) si tienen el mismo largo y los mismos elementos.

**soa:** `data Ps: soa []Particula = []` guarda el dato por columnas (un arreglo por
campo escalar, aplanando los structs anidados). Las tuberías que lo recorren leen
solo las columnas que usan, lo que ayuda a vectorizar, y las de `map` que lo
asignan escriben directo en las columnas, repartidas entre hilos. `Ps[i]` y
`len(Ps)` leen solo lo necesario; usarlo como valor común (pasarlo entero a una
fn) arma una copia AoS. Los campos deben ser números o
bool, y `each` todavía no admite datos soa.

**Enums y match:** si las llaves de un `type` no empiezan con `campo:`, es un enum:
una lista de variantes, cada una con sus propios datos (o ninguno).

```
type Forma {
    Circulo(r: float)
    Rect(w: float, h: float)
    Vacio
}
let f = Circulo(2.0)                  // o Circulo(r: 2.0); Vacio no lleva paréntesis

fn area(f: Forma) float = match f {
    Circulo(r) => 3.14 * r * r        // r toma el campo de la variante
    Rect(w, _) => w * w               // _ ignora un campo
    Vacio => 0.0
}
fn nombre(n: int) string = match n { 0 => "cero", 1 => "uno", else => "muchos" }
```

`match` es una expresión: cada caso es una variante, un valor (entero, string o
bool) o `else`. El compilador exige cubrir todas las variantes de un enum (o poner
`else`), y `else` con números y strings. Los enums se pueden comparar con `==`,
guardar en datos y slices, enviar por `each` y guardar en archivos.

**Tipos recursivos:** un struct o un enum puede contenerse a sí mismo a través de
un slice o de un diccionario, que pueden estar vacíos:

```
type Nodo { nombre: string, hijos: []Nodo }
type Json {
    Null
    Num(v: float)
    Arr(items: []Json)
    Obj(campos: [string: Json])
}
fn contar(n: Nodo) int = 1 + (n.hijos |> map(h => contar(h)) |> sum)
```

Se usan como cualquier otro tipo: `print`, `==`, `with`, `match`, datos, `each`,
archivos y genéricos (`type Arbol[T] { v: T, hijos: []Arbol[T] }`). Directamente
(`type Nodo { siguiente: Nodo }`, una variante que guarda su propio enum, o `A`
dentro de `B` y `B` dentro de `A`) es un error: ocuparía memoria sin fin. Por
dentro, imprimir, comparar y copiar un valor así son funciones que se llaman a sí
mismas, y en el formato de los archivos el tipo se describe con referencias hacia
atrás.

**Módulos, al estilo de Go:** cada archivo es un módulo. `use "geometria.duna"`
usa otro archivo (la ruta es relativa al archivo que lo usa) y `use math`, un
módulo de la biblioteca estándar (`lib/`, o la carpeta de `DUNA_LIB`). Lo que
declara un módulo se usa **siempre con su nombre delante**: `math.gcd(84, 36)`,
`geometria.Punto(1.0, 2.0)`, `let c: three.Camera = ...`, `read reloj.Vueltas`,
`load reloj.Reloj`, `start reloj.girar`. Dentro de un módulo, sus propios nombres
van sin prefijo. El nombre es el de la biblioteca o el del archivo sin carpeta ni
`.duna`; `use "atrapa_logica.duna" as logica` lo cambia. Cada archivo ve solo los
módulos de sus propios `use` (no los de los módulos que usa), así que dos módulos
pueden declarar el mismo nombre sin chocar. Todo es público salvo lo que lleva
**`private`** delante (`private fn`, `private const`, `private type`, `private
arena`, `private process` y, dentro de una arena, `private data`): eso solo se usa
dentro de su archivo, y nombrarlo desde otro es un error («'caja.doble' es
privado de su módulo»). Un enum privado tiene sus variantes privadas, y una arena
privada, sus datos. `private` no es palabra clave: solo cuenta delante de una
declaración. Las funciones
incluidas (`print`, `len`...), los datos del sistema (`Key`, `Screen`...) y sus
tipos (`Mesh`, `FrameInfo`...) no llevan prefijo. Una `fn` de un módulo puede
llamarse como una función incluida (`path.join`); desde afuera se llama con prefijo,
y dentro del módulo el nombre sin prefijo sigue siendo la incluida (para usar la
propia ahí, dale también otro nombre). En el programa principal no se puede. En un `match`, las variantes de un
enum de otro módulo se pueden escribir sin prefijo. Cada archivo se carga una sola
vez aunque varios lo usen, y los errores señalan el archivo donde ocurren. Un
módulo puede declarar tipos, constantes, arenas, `fn` y procesos, pero no `init`.
Por dentro, cada declaración se renombra con su prefijo (`graphics.rgb`), y así
aparece en los mensajes y en `dunac plan`.

**Paquetes, también al estilo de Go:** un paquete es un repositorio git que se
nombra por su ruta, y sus versiones son sus tags `v1.2.3`. `use
"github.com/ana/json"` usa el archivo de entrada del paquete (`<name>.duna`, con
el `name` del `duna.toml` del paquete), y `use "github.com/ana/json/extra"`, su
archivo `extra.duna`. El nombre del módulo es ese `name` o el del archivo. Las
dependencias de un proyecto van en su `duna.toml` (se busca subiendo desde la
carpeta del programa):

```toml
[package]
name = "juego"
version = "v0.1.0"

[deps]
"github.com/ana/json" = "v1.2.0"

[replace]                               # opcional: una copia local
"github.com/ana/json" = "../json"
```

Un paquete que usa una biblioteca de C (con `extern fn`) la declara en el
`[package]` de su `duna.toml`, con nombres separados por espacios:
`libs = "sqlite3 z"`. Quien lo usa no tiene que pasar `-lsqlite3`: `dunac build`
y `run` la enlazan, y `dunac jit` la carga (también con los `-l` de la línea de
comandos). Solo se aceptan nombres simples, no opciones del enlazador. En Linux,
si solo está instalada la biblioteca con versión (`libsqlite3.so.0`, sin el paquete
de desarrollo), se enlaza con esa.

Cada versión de `[deps]` es la **mínima** que se pide: de cada paquete (también
de los que piden los paquetes) se elige la mayor de las versiones pedidas, como
en Go. Lo elegido queda en `duna.lock`, con el hash de los archivos de cada
paquete. Los paquetes se descargan una sola vez en la caché (`DUNA_CACHE`, o
`~/.cache/duna/pkg`), compartida entre proyectos; compilar no descarga nada.

El hash se comprueba en los comandos de `dunac pkg` que eligen versiones (`add`,
`remove`, `update`, `sync` y `vendor`): una versión que cambió (un tag movido, o un
archivo tocado en la caché) da un error y no se usa. `dunac pkg verify` compara
toda la caché (y `vendor/`) con `duna.lock`. **Compilar no recalcula los hashes**:
usa lo que haya en la caché, así que un archivo cambiado ahí a mano se compila
hasta que un `dunac pkg` lo note.

**Versiones mayores.** `v1` y `v2` de un paquete no son compatibles (un cambio de
mayor puede romper a quien lo usa), y en un programa hay una sola copia de cada
paquete. Por eso no se mezclan sin aviso: si dos paquetes piden mayores distintas
del mismo (`util` `v0.1.0` y `v1.0.0`), es un error que dice quién pide cuál. Lo
resuelve el proyecto eligiendo una en su `[deps]` (`dunac pkg add
ejemplo.com/beto/util@v1.0.0`): se usa la mayor versión pedida de esa serie y cada
`dunac pkg` avisa a qué paquetes les pidieron otra, que quizá no compilen. Pasar
un paquete del proyecto a otra mayor también se marca (`v1.0.0 -> v2.0.0 (otra
versión mayor...)`). Con `[replace]` se usa la copia local y no se comprueba.

| Comando | Qué hace |
|---|---|
| `dunac pkg init [nombre]` | crea `duna.toml` en la carpeta actual |
| `dunac pkg add <ruta>[@v1.2.3]` | agrega un paquete (sin versión, la última) |
| `dunac pkg remove <ruta>` | lo quita |
| `dunac pkg update [ruta...]` | sube a la última versión de la misma mayor (`v1.x`, no `v2`) |
| `dunac pkg sync` | descarga lo que falta y rehace `duna.lock` (tras editar `duna.toml` a mano) |
| `dunac pkg list` | los paquetes elegidos, con los indirectos marcados, y los de `[replace]` con su carpeta (`ruta v1.2.0 => ../json`; marca si no se usa o si la carpeta no existe) |
| `dunac pkg verify` | compara los archivos de la caché con `duna.lock` |
| `dunac pkg vendor` | copia los paquetes en `vendor/`, dentro del proyecto: se compila con ellos, sin la caché ni la red (así viajan en un zip, como al IDE de Android) |

Descarga con `git` (`https://<ruta>`; `DUNA_REPOS` cambia la base, por ejemplo
`file:///home/ana/repos` para probar sin red).

| Módulo | Contenido |
|---|---|
| `math` | `pi`, `tau`, `clamp`, `clamp_int`, `lerp`, `sign`, `radians`, `degrees`, `pow`, `pow_int`, `gcd`, `lcm`, `factorial`, `is_prime`, `mean` |
| `lists` | para slices de cualquier tipo (genéricas): `all`, `any`, `count_if`, `position`, `index_of`, `has`, `reverse`, `take`, `skip`, `step_range` |
| `text` | `repeat`, `pad_left`, `pad_right`, `capitalize`, `count_of`, `reverse_text`, `words` |
| `base64`, `hex` | codificar y decodificar bytes y textos: ver [Biblioteca estándar](#biblioteca-estándar) |
| `csv` | leer y escribir CSV: ver [Biblioteca estándar](#biblioteca-estándar) |
| `hash` | `crc32`, FNV-1a, SHA-1 y SHA-256: ver [Biblioteca estándar](#biblioteca-estándar) |
| `json` | leer, consultar y escribir JSON: ver [Biblioteca estándar](#biblioteca-estándar) |
| `random` | números al azar con semilla (PCG32): ver [Biblioteca estándar](#biblioteca-estándar) |
| `regex` | expresiones regulares en tiempo lineal: `matches`, `find`, `find_all`, `replace`, `split`... ver [Biblioteca estándar](#biblioteca-estándar) |
| `time` | fechas y calendario en UTC: ver [Biblioteca estándar](#biblioteca-estándar) |
| `path` | rutas, sin tocar el disco: `join` (`path.join("datos", "a.txt")` es `"datos/a.txt"`; si la segunda es absoluta, gana), `join_all`, `base` (`"a.txt"`), `dir` (`"datos"`, o `"."` si no hay carpeta), `ext` (`".txt"`, con el punto; `".bashrc"` no tiene), `stem` (`"a"`), `is_abs`. Une con `/` y acepta `\` al leer |

**Constantes:** `const nombre = valor` o `const nombre: tipo = valor`, fuera de
las funciones. Se usan sin paréntesis en funciones, procesos, `init` y valores
iniciales de datos. El valor es una expresión pura, como el cuerpo de una `fn`
sin parámetros (de hecho, se compila así y el optimizador lo reduce a un
literal): puede usar otras constantes y llamar funciones, pero no leer datos ni
`Time`. Puede ser un slice o un diccionario (`const precios = ["pan": 3, "leche": 2]`):
esas se calculan una sola vez, antes de `init`, y se guardan en memoria que dura
todo el programa, así que cada uso las lee sin rearmarlas y los procesos las
comparten sin copiarlas. No puede depender de sí misma, tampoco a través de
funciones.

**Funciones genéricas:** `fn nombre[T](xs: []T) T = ...`. Los tipos genéricos
van entre corchetes después del nombre y se deducen de los argumentos; cada uno
tiene que aparecer en algún parámetro que no sea función (como `T` o `[]T`). Cada
combinación de tipos crea una versión de la función (monomorfización), así que no
hay costo en tiempo de ejecución. El cuerpo se revisa en cada versión: si algo no
vale para ese tipo (comparar structs con `<`, por ejemplo), el error se muestra en
el cuerpo y en la llamada, «'mayor' no funciona con T = Punto». Una genérica no
se puede pasar por nombre; usa una función anónima.

**Tipos genéricos:** `type Par[A, B] { a: A, b: B }` y `type Quizas[T] { Hay(v: T),
Nada }`. Al usar el tipo se escriben sus tipos (`Par[string, int]`,
`[]Quizas[float]`); al crear un valor se deducen de los argumentos (`Par("Ana",
30)`) o, si no alcanzan, del tipo esperado (`let q: Quizas[int] = Nada`, el
resultado de una `fn`, el otro lado de `==`). Si no se pueden deducir, el error
pide escribir el tipo. Una función genérica los recibe y deduce sus tipos de ellos
(`fn o_si_no[T](q: Quizas[T], otro: T) T`). Cada combinación de tipos es una
versión aparte (monomorfización), con el nombre completo en los errores
(`Par[string, int]`) y el corto al imprimir (`Par(a: "Ana", b: 30)`).

```
fn ultimo[T](xs: []T) T = xs[len(xs) - 1]
fn par[A, B](a: A, b: B) string = "{a} y {b}"
ultimo(["sol", "luna"])                   // T = string
```

**Diccionarios:** `[K: V]` asocia claves `int`, `string`, enums o tuplas de ellas
(`[(int, int): Celda]`, para una grilla o un mapa de juego; `[Color: int]`) con valores de
cualquier tipo. Se escriben `["pan": 3, "leche": 2]`, y vacío `[:]` (con el tipo
anotado o deducido del contexto, como `[]`). Leer una clave puede fallar, así que `m[k]` es `!V` y se
maneja como cualquier error: `m["pan"] else 0` o `try m["pan"]`; si la clave no
está, el error dice «no hay "pan" en el diccionario». Como todo valor, un
diccionario no se modifica: `m with ["pan": 4, "sal": 1]` es una copia con esas
claves cambiadas o agregadas, y `remove(m, "pan")` una sin esa clave.
`contains(m, k)` dice si está, `len(m)` cuántas hay, y `keys(m)` y `values(m)`
las dan como slices.

```
let stock = ["pan": 3, "leche": 2]
let n = stock["pan"] else 0               // 3
let mas = stock with ["sal": 1]           // ["leche": 2, "pan": 3, "sal": 1]
mas |> filter(e => e.value > 1) |> map(e => e.key)   // ["leche", "pan"]
```

Las claves están siempre **ordenadas** (números de menor a mayor, textos por
bytes, tuplas elemento por elemento: `(0, 5)` va antes que `(1, 0)`; enums por
variante, en el orden en que se declaran, y en la misma variante por sus campos:
`Peon(1)` antes que `Peon(3)` y que `Torre`), sin importar en qué orden se agregaron, así que imprimir, recorrer y
comparar con `==` dan lo mismo en cada corrida. Si una clave se repite en un
literal, gana la última. Por dentro, un diccionario es un slice ordenado de
entradas `{ key, value }`: buscar una clave es una búsqueda binaria, recorrerlo
con `map`/`filter` recorre las entradas (`e.key`, `e.value`), y `with` y `remove`
arman uno nuevo (costo lineal, como `Filas + [x]`). Excepción: en un `fold` que arma
un diccionario (`fold([:], (m, w) => m with [w: (m[w] else 0) + 1])`), si la función
solo lee `m` con `m[k]`, `len(m)` o `contains(m, k)` y lo devuelve (solo o con
`with`), el compilador sabe que nadie más lo ve y lo modifica en su lugar: mientras
dura el `fold`, las entradas se guardan en el orden en que llegan, con un índice hash,
así que agregar o actualizar una clave cuesta lo mismo con 10 que con un millón de
claves, y al terminar se ordenan una vez. El resultado es el mismo; el valor inicial
nunca se toca. Pueden ser datos de una arena,
campos de un struct, ir por `each` y guardarse en archivos, y las funciones
genéricas los aceptan (`fn tamano[K, V](m: [K: V]) int`). No hay `+` entre
diccionarios ni cortes `m[a:b]`; las claves no pueden ser `float` ni structs (sí tuplas de `int` y `string`, y enums
cuyas variantes solo guarden claves: `type Pieza { Peon(fila: int), Torre }` sirve,
uno con un campo `float`, no).

**Tuplas:** varios valores juntos sin declarar un struct. Se escriben entre
paréntesis, `(1, "uno")`, y su tipo igual, `(int, string)`; llevan de 2 a 8
elementos de cualquier tipo (también slices, diccionarios y otras tuplas). Los
elementos se leen por posición, desde 0, y `let (a, b) = t` (o `var`, en un
proceso) los toma de una vez, con `_` para ignorar uno.

```
fn divmod(a: int, b: int) (int, int) = (a / b, a % b)
let (q, r) = divmod(17, 5)                // 3 y 2
let t = divmod(20, 6)
t.0, t.1                                  // 3 y 2
let s = fold(xs, (0, 0), (acc, x) => (acc.0 + x, acc.1 + 1))   // suma y cantidad
data Pares: [](string, int) = [("a", 1), ("b", 2)]
```

Son valores como los structs: se comparan con `==`, van en slices, datos,
diccionarios (también como clave, si sus elementos son `int`, `string` o enums: `[(x, y):
Celda]`), `each` y archivos, y `print` los muestra como se escriben, `(3, "x")`.
`(1,)` no es una tupla: llevan al menos 2 elementos. Los literales toman el tipo esperado (`let w: (float, int) = (1, 2)`).
Por dentro, una tupla es un struct genérico del sistema con campos `0`, `1`...
(monomorfización, como `Par[A, B]`), así que no cuesta más que un struct.

**Funciones que reciben funciones:** un parámetro puede tener tipo función,
`fn(tipos) resultado`. Se le pasa una función anónima o el nombre de una `fn`:

```
fn aplicar(f: fn(int) int, x: int) int = f(x)
fn contar_si(xs: []int, p: fn(int) bool) int = xs |> filter(p) |> count
fn mejor(xs: []Vec2, clave: fn(Vec2) float) Vec2 =
    fold(xs, xs[0], (a, b) => if clave(b) > clave(a) { b } else { a })

aplicar(x => x + k, 1)                // la función anónima puede usar k
contar_si(xs, x => x > limite)
mejor(puntos, p => p.y)
```

Estas `fn` se expanden en cada llamada, igual que las funciones anónimas de `map`:
no hay punteros a función ni memoria para capturar variables, y el optimizador ve
todo junto. Los parámetros función solo se pueden llamar o pasar a otra función
(no guardar en variables ni datos). Una de estas `fn` puede llamarse a sí misma
solo como último paso (recursión de cola) y pasando las mismas funciones que
recibió, en la misma posición: la expansión se vuelve un bucle. Cualquier otra
llamada a sí misma, o un ciclo entre varias, se expandiría sin fin, y es un error.

```
fn hasta(listo: fn(int) bool, paso: fn(int) int, x: int) int =
    if listo(x) { x } else { hasta(listo, paso, paso(x)) }
```

**Triggers:**

| Trigger | Se activa |
|---|---|
| `changed(Dato)` | cuando el dato cambia. Si cambia varias veces antes de que el proceso corra, corre una sola vez y ve el último valor. |
| `each(Dato)` | una vez por cada valor publicado, en orden, aunque se repita. Al leer `Dato`, el proceso ve ese valor. |
| `when(condición)` | cuando la condición pasa de falsa a verdadera. Se revisa cuando cambia un dato que lee; sin datos (`when(true)`) nunca se activa, y el compilador lo avisa. |
| `tick(100ms)`, `tick(1s)` | periódicamente. |
| `after(500ms)`, `after(2s)` | una sola vez, ese tiempo después de arrancar el proceso (otro `start` después de un `stop` lo vuelve a armar). No se combina con `tick`. |
| `start` | una vez cada vez que el proceso arranca (`start p`), en la misma oleada. Para preparar algo al empezar, como el arranque de un paquete. |
| `next` | todo el tiempo: al arrancar y de nuevo apenas termina cada oleada suya, en una oleada propia, fuera de la grilla de los ticks. Para simulaciones a toda velocidad; se detiene con `stop`. |

`changed`, `tick` y `start` se pueden combinar separándolos con comas; `each`,
`when` y `next` van solos. Entre una oleada de `next` y la siguiente, el runtime
atiende lo que haya llegado (teclas, líneas, red, ticks vencidos), sin esperar: una
simulación con `next` no traba la entrada, pero usa un núcleo entero mientras corre. `each` admite cualquier tipo: los valores se copian a la cola como registros
autocontenidos (con sus strings y elementos). Ver `examples/eventos.duna`.

**Errores como valores** (el mensaje de `error` puede usar interpolación:
`error("faltan {n} unidades")`):

```
fn raiz(x: float) !float =                 // !T: un T o un error
    if x < 0.0 { error("raíz de un número negativo") } else { sqrt(x) }

fn hipotenusa(a: float, b: float) !float =
    try raiz(a * a + b * b)                // try: si falla, devuelve el error

raiz(x) else 0.0                           // else: valor alternativo si falla

fn describir(x: float) string = match raiz(x) {
    ok(v) => "raíz {v}"                    // ok(v): v es el valor
    error(e) => "falló: {e}"               // error(e): e es el mensaje (string)
}
```

`match` sobre un `!T` separa el éxito del error: sus casos son `ok(v)` y
`error(e)` (o `else`), los dos obligatorios; `_` o no poner paréntesis ignora el
valor. Una rama puede propagar el error con otro mensaje:
`error(e) => error("leyendo {ruta}: {e}")`.

Un `!T` puede ser parámetro de una `fn`: quien lo recibe decide qué hacer con el
error, y quien llama le pasa el resultado tal cual (o un valor común, que cuenta
como éxito):

```
fn mostrar(r: !float) string = match r { ok(v) => "{v}", error(e) => "falló: {e}" }
mostrar(raiz(x))
fn o_valor[T](r: !T, otro: T) T = r else otro
```

`else` ata más fuerte que la tubería que le sigue: `leer() else [] |> map(f)` es
`(leer() else []) |> map(f)`, así que `f` se aplica al resultado, falle o no. Para
que la tubería sea solo del valor alternativo, va entre paréntesis:
`leer() else ([0] |> map(f))`.

El compilador obliga a manejar todo `!T` con `try`, `else` o `match`: un `!T` no se puede
guardar en un dato ni en una variable. En un proceso, `try` y `error("...")` hacen
fallar la activación. Ver `examples/errores.duna`.

**Tuberías:** `x |> f(a)` equivale a `f(x, a)`. La biblioteca incluye:

| Fuentes        | Transformaciones | Terminales                              |
|----------------|------------------|-----------------------------------------|
| un slice       | `map(f)`         | `sum`, `count`, `min`, `max`            |
| `range(n)`, `range(a, b)` | `filter(f)` | `fold(inicial, (acc, x) => ...)` |
| `zip(xs, ys)` (pares) |           | (o guardarlo: se recolecta en un slice) |

Las funciones se pasan por nombre (`map(doble)`) o como funciones anónimas
(`x => x * 2`, `(p, v) => p + v`). **Cada tubería se fusiona en un solo bucle**
sin slices intermedios; LLVM además suele vectorizarla. Puedes verlo con
`dunac ir --opt`.

**Ordenar y agrupar:** devuelven un slice nuevo (o un diccionario); todos son
estables (los iguales quedan en su orden original).

| Función | Resultado |
|---|---|
| `sort(xs)`, `sort_desc(xs)` | los elementos en orden creciente o decreciente |
| `sort(xs, f)`, `sort_by(xs, f)`, `sort_desc(xs, f)` | ordenados por la clave `f(x)`: `sort_by(gente, p => p.edad)` |
| `unique(xs)` | sin repetidos: el primero de cada valor, en el orden original |
| `group_by(xs, f)` | `[K: []T]`: los elementos agrupados por `f(x)`, cada grupo en su orden original |
| `min_by(xs, f)`, `max_by(xs, f)` | el elemento de clave menor o mayor (el primero si empatan); con un slice vacío es un error, como `min` |
| `sum_by(xs, f)` | `xs \|> map(f) \|> sum` |
| `chunks(xs, n)` | `[][]T`: trozos de `n` elementos, el último más corto: `chunks([1, 2, 3], 2)` da `[[1, 2], [3]]`. Son trozos de `xs`, sin copiar; con `n` menor que 1 es un error en ejecución |

Se ordenan números, `bool`, `string` (por bytes, como `<`), y tuplas y slices de
ellos (por el primer elemento, luego el segundo...; un slice que es el comienzo de
otro va antes: `[1] < [1, 0]`). Los structs se ordenan por una clave
(`sort_by(ps, p => p.nombre)`, o una tupla para varias: `p => (p.edad, p.nombre)`).
Las claves de `group_by` son las de un diccionario: `int`, `string`, enums o tuplas de ellos.
En `float`, `-0.0` y `0.0` son iguales y los `nan` van al final; `sort_desc` da
exactamente el orden contrario (los `nan` primero), conservando el orden original de
los iguales. Los números se ordenan por radix (sin comparar) y los strings por un
prefijo de 8 bytes y `memcmp`; con más de 50 000 elementos, repartido entre hilos.
Ordenar 10 millones de `int` toma 0,1 s con 8 hilos (0,24 s con uno; el `sort` de
Rust, 0,27 s) y un millón de strings, 0,05 s (0,16 s; Rust, 0,24 s). Ver
[bench/lenguajes/ordenar](bench/lenguajes/ordenar/).

**Datos del sistema:** los escribe el runtime y los procesos solo los leen
(declarándolos con `read`, como cualquier dato).

| Dato | Contenido | Uso típico |
|---|---|---|
| `Time: float` | segundos desde el inicio | `read Time` |
| `Now: float` | la hora del reloj: segundos desde 1970-01-01 UTC, con fracción (como `Time`, solo en procesos y en `init`) | `read Now` |
| `Env: [string: string]` | las variables de entorno, leídas al arrancar | `read Env`, `Env["HOME"] else ""` |
| `Args: []string` | argumentos del programa (`dunac run x.duna -- a b`) | `read Args` |
| `Line: string` | cada línea de la entrada estándar | `on each(Line)` |
| `InputEnd: bool` | se vuelve `true` al terminar la entrada | `on when(InputEnd)` |
| `Key: string` | cada tecla, sin esperar Enter: `"a"`, `"ñ"`, `"enter"`, `"space"`, `"tab"`, `"backspace"`, `"esc"`, `"up"`, `"down"`, `"left"`, `"right"`... | `on each(Key)` |
| `Message: NetMessage` | cada línea recibida por red: `{ client: int, text: string }` | `on each(Message)` |
| `Connections: int` | clientes conectados | `on changed(Connections)` |
| `Packet: NetPacket` | cada mensaje de una conexión binaria: `{ client: int, bytes: []u8 }` | `on each(Packet)` |
| `Request: HttpRequest` | cada petición a un puerto de `http_listen` (ver [HTTP](#http)) | `on each(Request)` |

`listen(puerto)` abre un puerto TCP (solo en esta máquina, 127.0.0.1), y
`listen_public(puerto)` uno abierto a la red (todas las interfaces: otros equipos
pueden conectarse, así que conviene revisar lo que llega). `connect(host, puerto)`
abre una conexión saliente y devuelve su número (`!int`: falla si no encuentra el
host o nadie escucha); espera a que se establezca, así que el proceso corre solo.
Las conexiones salientes son como los clientes: sus líneas llegan por `Message`
con ese número, `send` les escribe y `Connections` las cuenta; la última línea
llega aunque no termine en salto de línea. `send(client, text)` le escribe una
línea a una conexión, `broadcast(text)` a todos los clientes aceptados (no a las
salientes) y `disconnect(client)` cierra una (entre oleadas).

`connect_tls(host, puerto)` es igual que `connect`, pero la conexión va cifrada
con TLS (para `https`, el puerto 443): sus líneas llegan por `Message` y se usa
con `send` y `disconnect`, como las demás. Verifica el certificado del servidor
con los certificados del sistema y su nombre contra `host`; si no es válido,
falla como un `connect` que no encuentra el host (`!int`), con el motivo. Las
variables `SSL_CERT_FILE` y `SSL_CERT_DIR` permiten confiar en otros certificados
(por ejemplo, uno propio para pruebas). Usa OpenSSL 3, que se carga la primera vez
que se llama: el programa no depende de él, y donde no está instalado,
`connect_tls` falla con un mensaje que lo dice. Los servidores TLS (`listen` con
certificado) todavía no existen. Un programa no puede leer
`Line` y `Key` a la vez. Mientras haya entrada por leer, un puerto o una conexión
abierta, ticks activos, procesos con `next`, trabajos de fondo sin publicar o un
sonido sonando, el programa sigue corriendo.

```
process pedir
    on start
= {
    let c = try connect("example.com", 80)
    send(c, "GET / HTTP/1.0\nHost: example.com\n")   // send agrega el último salto
}
process respuesta
    on each(Message)
    read Message
= print(Message.text)
```
**Red binaria** (para juegos en red y protocolos propios): `listen_binary(puerto)`,
`listen_binary_public(puerto)` y `connect_binary(host, puerto)` abren conexiones
cuyos mensajes son bytes, cada uno con su largo delante (4 bytes big-endian y los
datos, así que un mensaje llega siempre entero, aunque la red lo parta o junte
varios). Van en la misma lista que las de líneas: tienen número, cuentan en
`Connections` y se cierran con `disconnect`. Cada mensaje llega por `Packet`
(`on each(Packet)`, con `Packet.client` y `Packet.bytes`); `send_bytes(id, datos)`
manda uno y `broadcast_bytes(datos)` se lo manda a todos los clientes binarios
aceptados. Un mensaje puede tener hasta 16 MB: mandar uno más grande es un fallo,
y si llega el anuncio de uno más grande, la conexión se corta. Usar `send` en una
conexión binaria, o `send_bytes` en una de líneas, es un fallo que lo dice. Sin
TLS. Para armar los bytes: `bytes(texto)`, `from_bytes`, `xs + ys` y `u8(n)`. Ver
`tests/programas/binario_propio.duna`.

**Red de flujo** (para protocolos que ya tienen su formato, como RESP de Redis o
WebSocket): `listen_stream(puerto)`, `listen_stream_public(puerto)` y
`connect_stream(host, puerto)` abren conexiones binarias **sin** el largo delante.
Lo que llega se publica en `Packet` tal cual, en los trozos en que lo entrega la
red (un trozo puede traer media respuesta o varias: juntarlos es cosa del
programa), y `send_bytes` escribe los bytes sin agregar nada; `broadcast_bytes`
también les llega a los clientes de flujo aceptados. Cuando la otra punta cierra,
llega un `Packet` con `bytes` vacío: el fin del flujo. Por lo demás son como las
binarias (número, `Connections`, `disconnect`, sin TLS). Ver
[redis](#redis-y-resp), que las usa.

Con `Key`, la terminal pasa a modo raw y se restaura al terminar. Ver
`examples/chat.duna` y `examples/pong.duna` (un pong en la terminal: teclado,
física por ticks y dibujo con códigos ANSI, cada uno en su proceso).

Otras funciones: `print(...)`, `exit(código?)`, `error("...")`, `len`, `abs`, `sqrt`,
`sin`, `cos`, `tan`, `atan2(y, x)`, `floor`, `ceil`, `round` (al más cercano; los medios, lejos del cero: `round(-2.5)` es `-3.0`), `exp`, `log`, `log10`, `pow(x, y)` (con `y` `int` o `float`), `hypot(x, y)`, las constantes `PI` y `E` (una variable o constante propia con ese nombre las tapa), `min(a, b)`, `max(a, b)`, `int`, `float`,
`i32`, `u8`, `f32`, `listen`, `listen_public`, `connect`, `connect_tls`, `send`, `broadcast`,
`listen_binary`, `listen_binary_public`, `connect_binary`, `send_bytes`, `broadcast_bytes`,
`listen_stream`, `listen_stream_public`, `connect_stream`, `disconnect`, `window`, `capture_mouse`, `fullscreen`, `frame_size`, `exec`, las de [HTTP](#http), las de [archivos](#archivos) y las de
[sonido](#sonido).

**Bits:** en enteros (`int`, `i32` y `u8`) hay funciones en lugar de operadores
(`&`, `|` y `^` no existen). Cada una es una sola instrucción de la máquina.

| Función | Resultado |
|---|---|
| `band(a, b)`, `bor(a, b)`, `bxor(a, b)` | y, o, o exclusivo, bit a bit (los dos del mismo tipo) |
| `bnot(a)` | invierte todos los bits: `bnot(0)` es `-1` |
| `shl(a, n)` | desplaza a la izquierda: `shl(1, 10)` es `1024` |
| `shr(a, n)` | a la derecha, aritmético (conserva el signo): `shr(-16, 2)` es `-4` |
| `ushr(a, n)` | a la derecha, lógico (entra con ceros): `ushr(-1, 60)` es `15` |

El desplazamiento se toma módulo el ancho del tipo: `n & 63` en `int`, `n & 31` en
`i32` y `n & 7` en `u8` (así `shl(1, 64)` es `1`, como en x86 y en Java). Con `u8`,
que no tiene signo, `shr` y `ushr` son iguales. Un hash FNV-1a de 32 bits:
`fold(bytes(s), 0x811C9DC5, (h, b) => band(bxor(h, int(b)) * 0x01000193, 0xFFFF_FFFF))`.

## Biblioteca estándar

Módulos escritos en Duna (en `lib/`), puros y portables. Se usan con `use nombre`;
las funciones que pueden fallar devuelven `!T`, con un mensaje que dice qué falló.

### base64 y hex

```
use base64
use hex
base64.encode_str("hola")                  // "aG9sYQ=="
let b = try base64.decode("aG9sYQ==")      // []u8
hex.encode(b)                              // "686f6c61"
hex.format_fixed(255, 4)                   // "00ff"
```

| Función | Resultado |
|---|---|
| `base64.encode(b)`, `base64.encode_str(s)` | `[]u8` o texto (sus bytes UTF-8) a base64, con relleno `=` |
| `base64.decode(s)`, `base64.decode_str(s)` | `![]u8` o `!string`; acepta texto con o sin relleno y con saltos de línea o espacios en el medio. El error dice qué carácter y en qué byte, o que el largo no sirve |
| `base64.encode_url`, `decode_url` (y `_str`) | el alfabeto para URLs y nombres de archivo (`-` y `_` en lugar de `+` y `/`), sin relleno |
| `hex.encode(b)`, `hex.encode_upper(b)`, `hex.encode_str(s)` | dos dígitos por byte |
| `hex.decode(s)`, `hex.decode_str(s)` | `![]u8` o `!string`; minúsculas o mayúsculas |
| `hex.format_int(n)`, `hex.format_fixed(n, dígitos)` | un `int` en hexadecimal (sin signo: `-1` es `ffffffffffffffff`), o sus últimos dígitos con ceros a la izquierda |
| `hex.parse_int(s)` | `!int`, con o sin `0x`, hasta 16 dígitos |

Todo es lineal: cada carácter de salida se calcula por su posición con `map`, y el
texto se arma de una vez desde sus bytes (10 MB ida y vuelta en base64 y hex, en
unos 0,3 s).

### csv

CSV según el RFC 4180: campos entre comillas (con `""` para una comilla y saltos de
línea adentro), filas separadas por `\n` o `\r\n`, y comillas al escribir solo donde
hacen falta. Una fila es `csv.Row { fields: []string }`, y una tabla con
encabezado, `csv.Table { header: []string, rows: []Row }`.

```
use csv
let t = try csv.parse_table(read_file("notas.csv") else "")
let nombres = try csv.column(t, "nombre")
let nota = try csv.field(t, t.rows[0], "nota")
write_file("salida.csv", csv.format(filas))
```

| Función | Resultado |
|---|---|
| `parse(texto)`, `parse_sep(texto, ";")` | `![]Row`; falla si una comilla no se cierra (con la línea) o si el separador no sirve. Un salto de línea al final no agrega una fila |
| `parse_table(texto)`, `parse_table_sep(texto, sep)` | `!Table`: la primera fila es el encabezado |
| `index(t, columna)` | la posición de la columna, o -1 |
| `column(t, columna)` | `![]string`: toda la columna (en las filas cortas, `""`) |
| `field(t, fila, columna)` | `!string`: un campo por el nombre de su columna |
| `to_map(t, fila)` | la fila como `[string: string]` |
| `format(filas)`, `format_sep(filas, sep)`, `format_table(t)` | el texto CSV, cada fila terminada en `\n` |
| `quote(campo)`, `quote_sep(campo, sep)` | el campo entre comillas si tiene el separador, comillas o saltos de línea |

Lee sin recorrer el texto carácter por carácter: lo parte por las comillas (los
trozos impares quedan dentro de comillas), marca separadores y saltos de línea en
los trozos de afuera y parte por las marcas, todo con `split`, `replace` y `join`,
que son lineales: 15 MB leídos y vueltos a escribir en ~0,6 s. Da las mismas filas que
el módulo `csv` de Python.

### hash

| Función | Resultado |
|---|---|
| `crc32(b)`, `crc32_str(s)` | el CRC-32 de zip, gzip y PNG, como `int` de 0 a 4294967295 |
| `crc32_update(c, b)` | por partes: empieza con `4294967295` y al final `bxor(c, 4294967295)` |
| `fnv1a32(b)`, `fnv1a64(b)` (y `_str`) | FNV-1a de 32 y 64 bits (el de 64 puede ser negativo: son sus 64 bits) |
| `sha256(b)`, `sha256_str(s)` | los 32 bytes del SHA-256 |
| `sha256_hex(b)`, `sha256_hex_str(s)` | en hexadecimal, como `sha256sum` |
| `sha1(b)`, `sha1_str(s)`, `sha1_hex(b)`, `sha1_hex_str(s)` | lo mismo con SHA-1 (20 bytes). Ya no sirve para seguridad (se fabrican colisiones): está porque lo piden protocolos como WebSocket |

Dan lo mismo que `zlib.crc32`, `hashlib.sha1` y `hashlib.sha256` de Python. SHA-256 lleva el estado
y la ventana de 16 palabras en structs, sin slices: 10 MB en unos 0,1 s (con crc32
y FNV-1a). `crc32` y FNV-1a no sirven para seguridad.

### json

JSON según el RFC 8259. Un valor es un `json.Json`, un enum recursivo:

```
type Json {
    Null
    Bool(b: bool)
    Int(n: int)                    // un número sin decimales ni exponente que cabe en 64 bits
    Num(v: float)                  // los demás números
    Str(s: string)
    Arr(items: []Json)
    Obj(fields: [string: Json])
}
```

```
use json
let cfg = try json.parse(read_file("config.json") else "")
let nombre = try json.get_str(cfg, "nombre")
let puerto = json.get_int(cfg, "puerto") else 8080
let total = json.items(try json.get(cfg, "notas")) |> map(n => json.as_num(n) else 0.0) |> sum
let calle = try json.as_str(try json.find(cfg, ["dir", "calle"]))
let n = match cfg {
    Obj(campos) => len(campos)         // en un match, las variantes van sin prefijo
    else => 0
}

let v = json.Obj(["nombre": json.Str("Ana"), "notas": json.numbers([7.5, 6.0])])
write_file("salida.json", json.format(v))     // {"nombre":"Ana","notas":[7.5,6.0]}
print(json.pretty(cfg))                        // con sangría de 2 espacios
```

| Función | Resultado |
|---|---|
| `parse(texto)` | `!Json`. Los errores dicen qué se esperaba y dónde: «json: se esperaba , o ], pero hay '2' en la línea 1, columna 4» |
| `format(j)`, `pretty(j)` | el texto compacto; con saltos de línea y sangría de 2 espacios, como `json.dumps(x, indent=2)` de Python |
| `kind_name(j)`, `is_null(j)` | `"null"`, `"bool"`, `"int"`, `"number"`, `"string"`, `"array"` u `"object"`; si es `Null` |
| `length(j)`, `items(j)`, `keys(j)` | elementos de un arreglo o claves de un objeto (0 en los demás); los elementos (o los valores de un objeto, en el orden de sus claves); las claves |
| `at(j, i)`, `get(j, clave)`, `has(j, clave)` | `!Json`: el elemento `i` de un arreglo; el valor de una clave; si está |
| `find(j, camino)` | `!Json`: sigue claves y posiciones, `find(j, ["items", "0", "id"])` |
| `as_str`, `as_num`, `as_int`, `as_bool` | `!T`; fallan si es de otra clase. `as_num` acepta `Int` y `Num`; `as_int`, un `Int` o un `Num` sin parte decimal |
| `get_str`, `get_num`, `get_int`, `get_bool` | `(j, clave)`: `get` y `as_` juntos |
| `texts(xs)`, `numbers(xs)`, `integers(xs)` | un `Arr` de una vez |
| `quote(s)` | un texto entre comillas con lo que haga falta escapado |

Los objetos son diccionarios: se escriben con las claves en orden alfabético, y si
una clave se repite al leer, vale la última. Un `Int` no pierde precisión
(`9007199254740993` queda igual); un `Num` se escribe como cualquier float de Duna
(`1E5` vuelve como `100000.0`), y NaN e infinito, como `null`. Los textos se
decodifican al leer (`\n`, `\u00f1`, pares sustitutos). `parse` es estricto: rechaza
comas de más, `NaN`, `01`, `.5` y caracteres de control sin escapar; un número fuera
de rango (`1e400`) y más de `json.max_depth` (1000) niveles de anidamiento son errores.

Lee sin recursión y en tiempo lineal: parte el texto por las comillas y separa los
tokens con `split`, `replace` y `join` (como `csv`); la gramática y la pila de
contenedores las lleva un `fold` que agrega un registro por token (un slice que crece
en su lugar), y cada registro recuerda el contenedor abierto, al que se vuelve al
cerrar. Con esa lista plana se arma el `Json` al final; armarlo y escribirlo sí usan
recursión, de ahí el límite de niveles. 11 MB (715 000 valores, la mitad floats al
azar) se leen y se vuelven a escribir en ~2,5 s; el `json` de Python, en C, tarda
~0,4 s. Leer y escribir directo a structs necesita al compilador y vendrá después.

### random

Números al azar con semilla: PCG32 (XSH-RR, de M. O'Neill), con 64 bits de estado.
Es puro: cada función recibe el generador (`random.Rng`) y devuelve el valor y el
generador siguiente, así que la misma semilla da siempre la misma secuencia (sirve
para repeticiones, pruebas y mundos generados). No sirve para criptografía.

```
use random
let r = random.seed(42)
let (dado, r2) = random.int(r, 1, 6)
let (x, r3) = random.float(r2)                     // en [0, 1)
let (carta, r4) = random.pick(r3, ["oro", "copa", "espada", "basto"])
let (mazo, r5) = random.shuffle(r4, cartas)
let (tiradas, r6) = random.ints(r5, 1000, 1, 6)    // 1000 dados, en paralelo
```

| Función | Resultado |
|---|---|
| `seed(n)`, `seed_stream(n, secuencia)` | un generador; dos secuencias con la misma semilla son independientes |
| `next(r)` | `(int, Rng)`: 32 bits sin signo, de 0 a 4294967295 (los de la implementación de referencia) |
| `next64(r)` | 64 bits: cualquier `int` |
| `int(r, a, b)` | de `a` a `b`, los dos incluidos, sin sesgo (también rangos de más de 32 bits) |
| `float(r)`, `float_in(r, a, b)` | real en `[0, 1)` con 53 bits de azar, o en `[a, b)` |
| `bool(r)`, `chance(r, p)` | `true` con probabilidad 1/2, o `p` |
| `pick(r, xs)` | un elemento (genérica; `xs` no puede estar vacío) |
| `shuffle(r, xs)` | los elementos en un orden al azar, todos con la misma probabilidad, en O(n log n) (genérica) |
| `ints(r, n, a, b)`, `floats(r, n)` | n valores; cada posición usa su propio generador, así que se arman con `map` y en paralelo |
| `split(r, i)` | un generador independiente para la posición `i`, sin avanzar `r`: para llenar slices con `map` |
| `advance(r, k)` | salta `k` pasos en O(log k) |

La semilla del sistema (distinta en cada corrida) será un dato del sistema, `Random`.

### regex

Expresiones regulares escritas en Duna, con la sintaxis de Python y Go (sin
retroceso, así que en tiempo lineal). Los patrones van mejor en **textos crudos**
`` `...` ``: en un texto normal, `{4}` se interpolaría (el número 4) y `\\d`
necesitaría dos barras.

```
use regex
let re = try regex.compile(`(?<año>\d{4})-(\d\d)`)
regex.matches(re, "2026-12")                     // true: el texto entero coincide
let m = try regex.find(re, "hoy es 2026-12-12")   // la primera: m.begin 7, m.end 14
m.text, m.groups, m.spans                         // "2026-12", ["2026", "12"], [(7, 11), (12, 14)]
regex.named(re, m, "año")                         // !string: "2026"
regex.find_all(re, texto) |> map(m => m.groups[1])
regex.replace(re, "2026-12", `$2/${año}`)         // "12/2026"
regex.split(try regex.compile(` *, *`), "a , b,c")  // ["a", "b", "c"]
```

| Función | Resultado |
|---|---|
| `compile(patrón)` | `!Regex`; el error dice qué falta y dónde: «regex: falta ')' para el '(' de la posición 0» |
| `matches(re, s)` | si el texto **entero** coincide (`match` es palabra clave) |
| `contains(re, s)` | si aparece en alguna parte |
| `find(re, s)` | `!Match`: la primera coincidencia; si no hay, un error (como `m[k]` en un diccionario) |
| `find_prefix(re, s)` | `!Match`: una que empiece al principio del texto |
| `find_all(re, s)` | `[]Match`, sin solaparse; después de una vacía se sigue un carácter más allá (como Python: `x*` en `"abxd"` da 5) |
| `replace(re, s, repl)` | cambia cada una: `$0` toda, `$1`...`$9` o `${12}` los grupos, `${nombre}`, `$$` un `$` |
| `replace_fn(re, s, f)` | cambia cada una por `f(m)` |
| `split(re, s)` | los trozos entre coincidencias |
| `named(re, m, nombre)` | `!string`: un grupo con nombre |
| `escape(s)` | `s` con los signos especiales escapados, para buscarlo tal cual |

`Match { begin, end, text, groups: []string, spans: [](int, int) }`: posiciones en
caracteres, como `s[a:b]` (`end` sin incluir); el grupo 1 es `groups[0]`, y un grupo
que no participó tiene `""` y `(-1, -1)`.

**Sintaxis:** literales; `.` (todo menos `\n`); clases `[abc]`, `[a-z]`, `[^0-9]` (con
`\d \w \s` y escapes adentro; un `]` al principio o un `-` al final son literales);
`\d \D \w \W \s \S`; anclas `^` y `$` (principio y final del texto, como en Go:
`$` no acepta un `\n` final), `\A`, `\z`, `\b`, `\B`; `*`, `+`, `?`, `{n}`, `{n,}`,
`{n,m}` (hasta 1000), perezosos con `?` detrás; `a|b`; grupos `(...)`, `(?:...)`,
`(?<nombre>...)` o `(?P<nombre>...)`; escapes `\n \t \r \f \v \0 \xHH \u{HHHH}` y
cualquier signo con `\` delante. `\w` son `[A-Za-z0-9_]` y las letras fuera de ASCII
que tienen mayúscula y minúscula (`ñ`, `é`, `ж`); `\d` y `\s`, solo ASCII.

**Sin distinguir mayúsculas:** `(?i)` al principio del patrón vale para todo
(`(?i)hola` encuentra `Hola` y `HOLA`), y `(?i:...)` para una parte (`a(?i:b)c`
encuentra `aBc` pero no `ABC`). Un `(?i)` en otro lugar es un error (como en Python
desde la 3.11). Cada carácter coincide con sus formas de `lower` y `upper` de un solo
carácter: `(?i)ñandú` encuentra `ÑANDÚ`, y una clase también (`(?i)[^a]` no acepta
`A`); `ß` no coincide con `SS` ni `k` con el signo Kelvin `K`, que Python sí
acepta. Las otras banderas (`m`, `s`, `x`) no están.

No hay retroreferencias (`\1`) ni miradas adelante o atrás (`(?=...)`): no se
pueden hacer en tiempo lineal.

Por dentro es una máquina de Pike, como RE2: el patrón se compila a instrucciones
(un carácter, una clase, `Split`, `Jmp`, `Save`, una ancla, `Match`), el cierre de
cada una (adónde se llega sin consumir, en orden de preferencia) se calcula al
compilar, y el texto se recorre una sola vez con todos los caminos vivos a la vez, a
lo sumo uno por instrucción. Gana el camino preferido (el resultado es el de Python
y Perl), pero `(x+x+)+y` o `(a?){30}a{30}`, que con retroceso tardan una eternidad,
aquí son lineales. Si el patrón empieza con un carácter fijo, se salta hasta él. En
800 KB de texto, `id-\d+` tarda ~0,01 s y `(\w+)@(\w+)\.com` ~1,3 s (ahí cada letra
empieza un camino). `tests/lib/regex.duna` compara 49 casos con el `re` de Python, y
`examples/registros.duna` lee un registro de un servidor web.

### time

Fechas y calendario en UTC a partir de segundos desde la época Unix
(1970-01-01T00:00:00Z), con el calendario gregoriano proléptico y sin segundos
intercalares. Una fecha es `time.Date { year, month, day, hour, minute, second }`.

```
use time
let d = time.from_unix(1796638530)        // 2026-12-07T10:15:30Z
time.format_iso(d)                         // "2026-12-07T10:15:30Z"
time.weekday_name(d)                       // "Monday"
time.add_months(time.date(2024, 1, 31), 1) // 2024-02-29: el día se ajusta al mes
let f = try time.parse_iso("2026-12-07T10:05:30+02:00")   // queda en UTC: 08:05:30
```

| Función | Resultado |
|---|---|
| `from_unix(segundos)`, `from_seconds(x: float)` | la `Date`; la segunda descarta la fracción |
| `to_unix(d)` | segundos desde la época; acepta campos fuera de rango y los normaliza |
| `date(a, m, d)`, `normalize(d)`, `is_valid(d)` | fecha a medianoche; `date(2026, 1, 32)` normalizada es el 1 de febrero |
| `add_seconds`, `add_minutes`, `add_hours`, `add_days` | `(d, n)`, con `n` negativo para restar |
| `add_months(d, n)`, `add_years(d, n)` | si el día no existe en el mes de llegada, queda el último |
| `diff_seconds(a, b)`, `diff_days(a, b)` | `a - b`; los días, completos (hacia abajo) |
| `before(a, b)`, `after(a, b)` | comparación |
| `weekday(d)`, `weekday_name(d)` | 1 es lunes y 7 domingo (ISO 8601); `"Monday"`... |
| `month_name(m)`, `day_of_year(d)`, `start_of_day(d)` | `"January"`...; 1 el 1 de enero; medianoche |
| `is_leap(año)`, `days_in_month(año, mes)` | |
| `days_from_civil(a, m, d)`, `civil_from_days(n)` | días desde 1970-01-01, y al revés |
| `format_iso(d)`, `format_date(d)`, `format_time(d)` | `"2026-12-07T10:15:30Z"`, `"2026-12-07"`, `"10:15:30"` |
| `format_iso_offset(d, minutos)` | la hora local con un desfase fijo: `-180` da `"...T07:15:30-03:00"` |
| `parse_iso(s)` | `!Date` en UTC. Acepta `2026-12-07`, `2026-12-07T10:05`, segundos con fracción (se descarta), `T` o espacio, y `Z`, `+02:00`, `+0200` o `-03` al final (sin zona, UTC) |

Las zonas horarias con nombre (`America/Santiago`) y la hora del reloj (`Now`)
no son parte del módulo.

### zlib

`use zlib` descomprime DEFLATE en Duna puro: `zlib.inflate(b)` (DEFLATE crudo),
`zlib.decompress(b)` (el formato zlib, con su Adler-32) y `zlib.gunzip(b)` (un
`.gz`, con su CRC-32 y su largo). Devuelven `![]u8`; los errores dicen qué falló
(`zlib: ...`). También están `zlib.adler32(b)` y `zlib.crc32(b)`. Lee en dos pasadas:
la primera revisa todo y arma las tablas de Huffman de cada bloque, la segunda
escribe la salida con `out + [x]` en una recursión de cola, que crece en su lugar.
16 MB comprimidos se leen en ~0,3 s. Las pruebas (`tests/lib/zlib/`) comprimen con
el zlib de Python: bloques guardados, fijos, dinámicos, gzip y datos dañados.

### png

Lee imágenes PNG a una `graphics.Image` (`{ width, height, px: []i32 }`), la que
usan `graphics` (`sample`, `texel`), `three` (en un sombreador) y `sandstorm`
(`sandstorm.texture_of(img, true)`). Todo es Duna, también
descomprimir (con `zlib`).

```
use png

let img = try png.decode(try read_bytes("pasto.png"))
let tex = sandstorm.texture_of(img, true)
let i = try png.info(try read_bytes("pasto.png"))    // solo la cabecera: png.Info
```

| Función | Resultado |
|---|---|
| `decode(bytes)` | `!graphics.Image` |
| `info(bytes)` | `!Info { width, height, depth, color, interlaced }`: la cabecera, sin leer la imagen |
| `alpha(c)` | la opacidad de un píxel, de 0 (invisible) a 255 (opaco) |
| `color_name(color)` | `"gray"`, `"rgb"`, `"palette"`, `"gray+alpha"` o `"rgba"` |

Lee todo el estándar: gris, RGB, paleta, gris con alfa y RGBA, de 1, 2, 4, 8 y 16
bits, con o sin entrelazado (Adam7), y la transparencia de `tRNS` (por entrada de la
paleta, o el color transparente en gris y RGB). Los píxeles son `0xRRGGBB` con la
transparencia en el byte alto, como los colores de `sandstorm` (0 opaco, 255
invisible): un píxel opaco es el mismo número que `graphics.rgb(r, g, b)`. Con 16
bits por canal se toma el byte alto. Los chunks auxiliares que no conoce (`tEXt`,
`gAMA`...) se saltan; la corrección de gama y los perfiles de color no se aplican.

Errores (`png: ...`): no es un PNG, archivo cortado, CRC que no coincide, chunk
obligatorio desconocido, profundidad que no vale con el tipo de color, paleta que
falta o índice fuera de ella, filtro desconocido, datos comprimidos dañados,
datos de más o de menos, y más de `png.max_pixels` (100 millones) píxeles, que se
rechaza antes de reservar memoria.

Deshacer los filtros es un `fold` que agrega un byte a la vez y lee los que ya armó
(el de la izquierda, el de arriba): el acumulador crece en su lugar, así que es
lineal. Una imagen RGBA de 2048 × 2048 con el filtro más caro (Paeth) en todas las
filas se lee en ~0,6 s con `png_c`. `tests/png/generar.py` arma las imágenes de prueba (todos
los tipos, filtros y archivos dañados) y calcula los píxeles esperados sin pasar
por este módulo. El paquete [png_c](#png_c) hace lo mismo con la zlib de C.

## Paquetes del repositorio

Lo que no es de uso general no está en la biblioteca estándar: son paquetes normales,
que se agregan con `dunac pkg add github.com/xace-subnormal/duna-http` (o el que sea).
Se desarrollan en este repositorio, en `packages/`.

| Paquete | Qué trae |
|---|---|
| `duna-http` | lo puro de HTTP y `escape` para HTML: ver [http y html](#http-y-html) |
| `duna-engine` | un motor 3D para juegos: [geom](#geom), [gltf](#gltf), [collide](#collide), [physics](#physics) y [wav, qoa y audio](#wav-qoa-y-audio). Cada uno se usa por separado: `use "github.com/xace-subnormal/duna-engine/gltf"` |
| `duna-redis` | un cliente de Redis: ver [redis y resp](#redis-y-resp) |
| `duna-websocket` | cliente y servidor: ver [websocket](#websocket) |
| `duna-sqlite` | bases de datos, con la biblioteca de C: ver [sqlite](#sqlite) |
| `duna-png-c` | un ejemplo de paquete con C: PNG con la zlib de C. Ver [png_c](#png_c) |

Los dos últimos usan una biblioteca de C con `extern fn`, y su `duna.toml` la declara
con `libs`, así que quien los usa no pasa `-l`; los demás son Duna puro. Para usar
la copia de este repositorio en vez de la publicada, como hacen los ejemplos, está
`[replace]`:

```toml
[deps]
"github.com/xace-subnormal/duna-sqlite" = "v0.1.0"

[replace]
"github.com/xace-subnormal/duna-sqlite" = "../duna/packages/sqlite"
```

Un proceso que usa un paquete con C corre solo, en su oleada, y no puede ser de fondo
(ver [unsafe](#unsafe)).

### http y html

`use "github.com/xace-subnormal/duna-http"` trae lo puro de HTTP: `url_encode`, `url_decode`, `form_decode` (con `+` como espacio), `query` (`"a=1&b=2"` a `["a": "1", "b": "2"]`), `status_text(404)`, `route("/usuarios/:id", ruta)` (`!["id": "7"]`, o un error si no coincide; `*resto` al final toma el resto) y `router(rutas, método, ruta)` (qué ruta de una lista coincidió, con sus parámetros, o 404/405). Los efectos (`http_listen`,
`respond`, `http_get`...) son funciones incluidas: ver [HTTP](#http).

`use "github.com/xace-subnormal/duna-http/html"` trae `escape(s)`, que cambia `& < > " '` por `&amp; &lt; &gt;
&quot; &#x27;`, para poner un texto dentro de HTML (como contenido o en un atributo
entre comillas). Da lo mismo que `html.escape` de Python.

### geom

Matemática 3D para juegos, sobre los `V3` de `three` (que se suman, restan y
multiplican por un número con `+`, `-` y `*`). Las coordenadas son las de `three` y
`sandstorm`: x a la derecha, y arriba, z adelante (mano izquierda). Un ángulo
positivo gira como el `yaw` de una `Camera`: alrededor de y, de +z hacia +x.

| Qué | Funciones |
|---|---|
| vectores | `zero`, `one`, `up`, `right`, `forward`; `len2`, `dist`, `dist2`, `scale3` (componente a componente), `min3`, `max3`, `abs3`, `clamp3`, `normalize_or_zero`, `project`, `reject`, `reflect`, `perpendicular`, `largest` |
| giros: `Quat { x, y, z, w }` | `no_rotation`, `axis_angle(eje, ángulo)`, `euler(yaw, pitch, roll)`, `quat_mul`, `inverse_rotation`, `rotate(q, v)`, `quat_right/up/forward`, `slerp`, `rotation_between(a, b)`, `look_rotation(adelante, arriba)`, `rotation_angle`, `yaw_of`, `pitch_of` |
| bases (3 × 3): `Basis { x, y, z }` | `quat_basis`, `mat3_quat`, `basis_apply`, `basis_mul`, `basis_transpose` |
| matrices 4 × 4: `Mat4` (por columnas) | `identity`, `mat_mul`, `transform_point`, `transform_dir`, `translation`, `scaling`, `rotation`, `transpose`, `inverse`, `perspective(fov_y, aspecto, cerca, lejos)`, `orthographic`, `view(pos, giro)`, `look_at`, `camera_matrix(Camera, aspecto, cerca, lejos)`, `values(m)` (los 16 `f32` para un sombreador) |
| `Transform { pos, rot, scale }` | `no_transform`, `at(pos)`, `matrix(t)`, `apply`, `apply_dir`, `unapply`, `combine(padre, hijo)`, `lerp_transform`, `decompose(m)` |
| cajas: `Aabb { lo, hi }` | `empty_box`, `box_around(centro, medio)`, `box_center`, `box_half`, `box_size`, `box_union`, `box_add`, `box_grow`, `box_of_points`, `box_overlaps`, `box_contains`, `box_transform(b, m)` |

`camera_matrix` da lo mismo que `sandstorm.camera_matrix`, así que se pueden mezclar.

### gltf

Modelos 3D en glTF 2.0, el formato que exporta Blender: `.glb` (un solo archivo
binario) o `.gltf` (JSON, con archivos al lado). Leer archivos es un efecto, así que
el proceso lee y `gltf` hace el resto:

```
use "github.com/xace-subnormal/duna-engine/gltf"
use path

let src = try read_bytes("modelos/pato.glb")
let otros = gltf.files(src) |> map(f => (f, read_bytes(path.join("modelos", f)) else []))
let modelo = try gltf.decode(src, otros)
```

Un `gltf.Model` tiene `meshes` (un `Mesh` de sandstorm por primitiva, con 12 valores
por vértice: posición, normal, `u v` y color RGBA), `parts` (qué malla con qué
material), `materials` (color, textura, emisión, metálico y rugosidad, transparencia
`alpha` 0 opaco / 1 recorte / 2 mezcla, `double_sided`, `unlit`), `images` (los bytes
PNG o JPEG, sin decodificar: `gltf.images_of` o `png` leen los PNG; JPEG no se lee: `gltf.open` lo dice), `nodes` (la jerarquía, cada uno con su
`geom.Transform`) y `animations` (de los nodos: posición, giro y escala, con
interpolación lineal, escalonada o cúbica). Lee accesores con `byteStride`,
normalizados y `sparse`, triángulos, tiras y abanicos, datos en `data:` (base64) y
archivos con espacios en el nombre. Si falta la normal, calcula la de cada cara.
Los morph targets todavía no se leen.

**Esqueletos (skinning).** `Model.skins` tiene cada esqueleto (`Skin { name,
joints, inverse_binds, skeleton }`: los nodos que son sus articulaciones y la
inversa de la matriz de cada una en la pose de bind), y `Node.skin` dice cuál usa un
nodo con malla. Una malla con esqueleto (`Part.skinned`) tiene 20 valores por vértice
(`gltf.skinned_vertex_size`): los 12 de siempre, las 4 articulaciones y sus 4 pesos
(que se normalizan para que sumen 1), con atributos `[3, 3, 2, 4, 4, 4]`. Las
animaciones mueven las articulaciones como a cualquier nodo; `gltf.joint_matrices(m,
nodo, mundos)` da las matrices de la pose, y `draws` las manda a
`gltf.skinned_shader()`, que deforma la malla en la GPU. Las matrices van en un
bloque de uniformes (`uniform Joints { mat4 joints[256]; }`): hasta
`gltf.max_joints` = 256 articulaciones, lo que OpenGL 3.3 y OpenGL ES 3.0 aceptan
siempre; un esqueleto con más es un error de `gltf.decode`.
`gltf.skinned_points(m, nodo, parte, mundos)` hace lo mismo en la CPU, para
colisiones o para elegir con el ratón. Como pide glTF, la transformación del nodo
de la malla no cuenta: la ubican sus articulaciones. Probado con Fox y CesiumMan de
glTF-Sample-Assets contra una implementación aparte en Python (los vértices
coinciden hasta la precisión de `f32`).

glTF es de mano derecha: al leerlo se refleja el eje x (como hace Unity), y un
modelo que mira hacia +z en Blender mira hacia +z en Duna.

Para animar y dibujar: `gltf.pose(m, animación, t)` da las transformaciones locales
en el instante `t` (`rest_pose(m)` sin animar, `blend_poses(a, b, k)` mezcla dos);
`gltf.world(m, locales, lugar)` las lleva al mundo (`[]geom.Mat4`, una por nodo).
`gltf.shader()` es un sombreador para sandstorm, `gltf.gpu_textures(m, imágenes)`
las texturas (las imágenes decodificadas con `png`) y `gltf.draws(m, mundos, slots,
cámara, luz)` los trazos, donde `gltf.Slots { first_mesh, first_texture, shader,
skinned_shader }` dice en qué posición de `Gpu` quedaron. `node_named`, `animation_named`,
`material_of` y `bounds` ayudan a buscar. 100 000 vértices se leen en ~12 ms.

**Modelos de otros (Blender, Kenney...).** Para cargar varios modelos con sus
archivos y que los errores digan qué pasó:

```
let ms = ["recursos/arbol.glb", "recursos/heroe.glb"] |> map(n => {
    let src = try read_bytes(program_path(n))
    let otros = gltf.needs(n, src) |> map(f => (f, try read_bytes(program_path(f))))
    try gltf.open(n, src, otros)
})
let r = try gltf.resources(ms)
Gpu = r.gpu      // r.slots[i]: dónde quedó el modelo i, para draws
```

- `gltf.needs(nombre, src)`: los archivos que pide el modelo (un `.bin`, texturas en
  `Textures/`), con su ruta junto a él.
- `gltf.open(nombre, src, otros)`: `decode`, más las texturas revisadas, con errores
  que dicen el archivo, qué pasó y qué hacer: «recursos/heroe.glb: the texture
  'Textures/colormap.png' is missing: it must be next to the model, with that path»,
  o, para una textura JPEG o WebP, que la convierta a PNG en Blender. Un archivo vacío
  también lo dice.
- `gltf.images_of(m)`: las imágenes decodificadas (PNG), en el orden de
  `Model.images`.
- `gltf.resources(modelos)`: un `gltf.Resources { gpu, slots, models }` con las mallas
  y las texturas de todos, uno detrás de otro, y los sombreadores `shader()` (0) y
  `skinned_shader()` (1). Al final de `gpu` se pueden agregar más mallas, texturas o
  sombreadores sin mover los modelos. `gltf.no_resources` es el valor de una arena
  antes de cargar.

**Para un juego**, sin matrices a mano (el capítulo 16 del tutorial arma uno así):

| Función | Da |
|---|---|
| `place(pos, giro, tamaño)` | el lugar de un modelo: en `pos`, girado `giro` radianes alrededor de la vertical (0 mira hacia +z) y `tamaño` veces más grande (`geom.Mat4`) |
| `lean(pos, giro, inclinación, tamaño)` | lo mismo, inclinado hacia adelante (`PI / 2`: acostado, con la punta hacia `giro`): un árbol que cae |
| `camera(c, ancho / alto)` | la matriz de una `three.Camera` (ve de 0,1 a 500 m) |
| `animate(m, "walk", t)` | la pose en el segundo `t` de esa animación, repitiéndola; sin esa animación, la de reposo |
| `animate_once(m, nombre, t)` | lo mismo, una vez: después del final queda en la última pose |
| `duration_of(m, nombre)` | cuánto dura (0 si no está) |
| `draw(m, slots, lugar, cám)`, `draw_posed(m, slots, pose, lugar, cám)` | los trazos, con la luz `gltf.sun` |
| `draw_model(r, k, lugar, cám)`, `draw_model_posed(r, k, pose, lugar, cám)` | lo mismo para `r.models[k]`; nada si todavía no se cargó |
| `model_of(r, k)` | `r.models[k]`, o `gltf.no_model` (vacío) si no se cargó |
| `on_node(m, pose, lugar, "arm-right", ajuste)` | dónde está ese nodo (un hueso, la cabeza), movido por `ajuste`: para dibujar algo ahí, como un hacha en la mano |
| `collision_mesh(m, lugar)` | los triángulos del modelo en reposo, para `collide` y `physics.with_level` (un piso o un nivel hecho en Blender) |

`dunac gltf modelo.glb ...` revisa modelos sin escribir código: dice su tamaño en
metros, si están parados en y = 0, sus texturas, los huesos de su esqueleto y los
nombres y la duración de sus animaciones, o el error (y sale con 1). Cómo exportar desde Blender:
[docs/blender.md](docs/blender.md). Se probaron 474 modelos CC0 de Kenney y KayKit
(personajes con esqueleto, árboles, rocas, herramientas): todos se leen, y todas sus
texturas son PNG.

### collide

Colisiones puras. Un `collide.Solid` es una forma (`Sphere(r)`, `Cube(medio)`,
`Capsule(r, medio)`) en un lugar y con un giro: `collide.sphere(r, pos)`,
`collide.cube(medio, pos, giro)`, `collide.capsule(r, alto, pos)` (vertical).

| Función | Resultado |
|---|---|
| `contacts(a, b)` | `[]Contact { point, normal, depth }`: la normal va de `a` hacia `b`; mover `b` `depth` metros por ella los separa. Cajas contra cajas con el teorema de los ejes separadores (15 ejes) y recorte de caras |
| `overlaps(a, b)` | si se tocan |
| `raycast(rayo, s)` | `Hit { hit, t, point, normal }`; `collide.ray(desde, hasta)` arma el rayo |
| `mesh_of(puntos, índices)`, `mesh_of_gpu(Mesh, Mat4)` | una malla de triángulos para un nivel (`TriMesh`, con un BVH) |
| `raycast_mesh(rayo, m)`, `mesh_contacts(m, s)`, `triangles_near(m, caja)` | rayos y contactos contra la malla |
| `pairs(cajas)` | los pares de cajas que se tocan entre muchas (barrido y poda) |
| `closest_on_segment`, `closest_segments`, `closest_on_triangle` | puntos más cercanos |

### physics

Cuerpos rígidos. Un `physics.World` tiene cuerpos (sólidos de `collide`) y un nivel
(una `TriMesh` que no se mueve); `physics.step(mundo, dt)` da el mundo `dt` segundos
después, con gravedad, choques, fricción y rebotes.

```
use three
use "github.com/xace-subnormal/duna-engine/collide"
use "github.com/xace-subnormal/duna-engine/physics"

arena Juego {
    data Mundo: physics.World = physics.world(three.V3(0.0, -9.8, 0.0))
}

process simular
    on changed(Frame)
    read Frame
    update Mundo
= { Mundo = physics.step(Mundo, Frame.dt) }
```

Los cuerpos se agregan con `add_body` y quedan en `World.bodies` por posición:
`physics.dynamic(sólido, masa)` (`bounce` 0,1 y `friction` 0,5 por omisión),
`static_body` (una pared), `kinematic` (se mueve con la `vel` que le da el juego y
empuja sin ser empujado: un ascensor) y `sensor` (no empuja: solo avisa qué lo
toca). Los de un mismo `group` (distinto de 0) se atraviesan. Un cuerpo quieto por
medio segundo se duerme (`asleep`) hasta que algo lo toca. `push(mundo, i,
impulso, punto)` lo empuja; `World.touches` y `touches_of(mundo, i)` dicen qué se
tocó en el último paso (`b = -1` es el nivel); `raycast(mundo, rayo)` da el primer
cuerpo o el nivel que toca un rayo (`WorldHit`, sin los sensores).

Cada paso se parte en subpasos de 1/120 s, y los contactos se resuelven con impulsos
secuenciales (como Box2D): `World.iterations` pasadas (10). Una pila de 5 cajas queda
quieta; 200 cuerpos sobre un piso toman ~3 ms por paso.

Para el jugador está `physics.move_character(mundo, c, radio, alto, dt,
pendiente_máxima)`: una cápsula que camina con la `vel` que pide el juego (le suma la
gravedad), sube rampas hasta esa pendiente y escalones bajos, se desliza por las
paredes y no gira ni rebota (`Character { pos, vel, on_ground, ground }`).

### wav, qoa y audio

Sonido para juegos, en Duna puro. Los tres dan o usan un `AudioClip { samples:
[]f32, channels: int, rate: int }` (muestras de -1 a 1, intercaladas), el tipo de
[El mezclador](#el-mezclador).

- **`wav`**: `wav.decode(b)` lee PCM de 8, 16, 24 y 32 bits y reales de 32 bits
  (también `WAVE_FORMAT_EXTENSIBLE`; con más de 2 canales se queda con los dos
  primeros); `wav.encode(clip)` escribe PCM de 16 bits.
- **`qoa`**: [QOA](https://qoaformat.org), audio comprimido a 3,2 bits por
  muestra con una calidad cercana al original, para música. `qoa.decode(b)` lee el
  archivo entero (~36 millones de muestras por segundo), `qoa.info(b)` la cabecera
  y dónde empieza cada frame, `qoa.decode_frames(b, info, primero, cuántos)` un
  pedazo, y `qoa.encode(clip)` comprime (da los mismos bytes que el `qoaconv` de
  referencia; ~0,3 s para un minuto en mono). `dunac qoa música.wav [-o
  música.qoa] [--mono]` convierte un WAV sin escribir código (`--mono` junta los dos
  canales: la mitad de tamaño). Para música que se decodifica
  mientras suena: `qoa.music(id, bytes)` y `qoa.feed(m, Playing)`, que decodifica
  la parte siguiente cuando quedan menos de `m.ahead` segundos en la cola (ver el
  ejemplo de abajo). `qoa.no_music` es una música que no suena, para el valor
  inicial de una arena.
- **`audio`**: `audio.voice(id, sonido)` arma una `Voice` (y `looping`,
  `volume`, `panned`, `pitched`), `audio.ended(Playing, id)`, `audio.time_of`,
  `audio.mono(clip)` y `audio.tone(hz, segundos, volumen)`. Para **efectos** que
  suenan una vez sin llevar los ids a mano: `audio.effects()` da un `audio.Effects
  { voices, next }`, `audio.play(fx, sonido, volumen)` agrega una voz con un id nuevo
  (desde 1 000 000, para no chocar con los del programa) y `audio.tidy(fx, Playing)`
  quita las que terminaron; `Mixer = Mix(fx.voices, ...)`. Sonido 3D: un
  `audio.Listener` (`listener_of(cámara, velocidad)`) oye una `audio.Source` (id,
  sonido, lugar, velocidad, volumen, `near`, `far`), y `audio.hear(oyente, fuente)`
  da la `Voice`: el volumen baja con la distancia (entero hasta `near`, `near / d`
  después y nada desde `far`), el balance dice cuánto está a la derecha y el tono
  cambia si se acercan o se alejan (Doppler). También ayuda con los mandos:
  `audio.pressed(pad, "a")` y `audio.stick(x, y, zona_muerta)`.

### El juego de ejemplo: examples/forest

`dunac run examples/forest/forest.duna` (desde cualquier carpeta: busca sus archivos
con `program_path`) junta las
bibliotecas del motor en un juego chico: un leñador camina por un bosque de lomas y
tala árboles. El leñador es `personaje.glb` (lo arma `personaje.py`: cajas atadas a
un esqueleto de 11 huesos, con las animaciones `quieto`, `caminar` y `hachazo`), que
se mezclan con `gltf.blend_poses` según la velocidad y se dibujan deformados en la
GPU. Camina con `physics.move_character` sobre el terreno (una malla de `collide`
hecha con una fórmula) y choca con los troncos; un árbol talado pasa de cápsula fija
a cuerpo rígido, cae, y cuando se queda quieto vuelve a ser fijo, como obstáculo. Los
hachazos, el crujido y la caída suenan en 3D con `audio.hear`; el viento y los pasos
se sintetizan al empezar, y la música (`musica.qoa`, compuesta por `componer.duna` y
guardada con `qoa.encode`) se decodifica por partes con `qoa.feed`.

Con `-- demo N` juega solo (camina hasta el árbol más cercano, salta si algo lo
traba, lo tala) y sale a los N cuadros diciendo cuántos taló; `tests/run.sh` lo corre
así si hay pantalla, también desde otra carpeta y sin dispositivo de sonido. Corre a
60 cuadros por segundo con unos 4 ms de CPU por cuadro. Su `duna.toml` declara
`personaje.glb` y `musica.qoa` en `[dist]`: `dunac dist examples/forest/forest.duna`
arma `forest-linux/`, que se juega con `forest-linux/forest` en cualquier carpeta.

### redis y resp

El paquete `duna-redis` es un cliente de Redis, sobre una conexión de flujo
(`connect_stream`). Los comandos se mandan con `send_bytes(redis.Conn,
redis.command([...]))` y las respuestas llegan como **eventos**: cada una se publica
en el dato `redis.Reply` (un `redis.Response { n, value }`), una por oleada y en
orden, así que se leen con `on each(redis.Reply)`. Redis contesta en el orden de los
comandos: la respuesta `n` es la del comando `n` (la primera es la 1). Como con
todo dato, al cargar la arena `each` ve una vez el valor inicial, `n = 0`: sáltalo.

```
use "github.com/xace-subnormal/duna-redis"

process conectar
    on    start
    write redis.Conn
= {
    let c = try connect_stream("127.0.0.1", 6379)
    send_bytes(c, redis.command(["SET", "visitas", "0"]))
    send_bytes(c, redis.command(["INCR", "visitas"]))
    c
}

process respuesta
    on   each(redis.Reply)
    read redis.Reply
= if redis.Reply.n > 0 { print(redis.Reply.n, redis.Reply.value) }   // 1 resp.Str(s: "OK"), 2 resp.Int(n: 1)

init {
    load redis.Client         // la arena con Conn, Reply y Closed
    start redis.receive       // junta los trozos y publica las respuestas
    start conectar
    start respuesta
}
```

| Nombre | Qué es |
|---|---|
| `redis.Client` | la arena: `Conn` (la conexión, la escribe el programa), `Reply` (cada respuesta), `Closed` (`true` cuando la conexión terminó **y** ya se publicaron todas las respuestas que llegaron antes: `on when(redis.Closed)`) |
| `redis.receive` | el proceso que lee `Packet`; hay que iniciarlo |
| `command(args)`, `command_bytes(args)` | los bytes de un comando (arreglo de textos, o de bytes para valores binarios) |
| `as_text(v)`, `as_int(v)` | `!string` y `!int` de un valor; `Err` y `Nil` dan un error de Duna con el mensaje de Redis |
| `items(v)`, `is_error(v)` | los elementos de un arreglo (o `[]`), si es un `Err` |

Un comando que falla en Redis (`WRONGTYPE`, un comando que no existe) **no** es un
error de Duna: llega como un valor `resp.Err(msg)` en su turno, así el número de
respuesta sigue coincidiendo con el del comando. Si los bytes que llegan no son RESP,
se publica un `Err` que empieza con `"redis: protocol:"` y se cierra la conexión.

Lo que no necesita red está en `use "github.com/xace-subnormal/duna-redis/resp"` (puro, se prueba sin servidor):
`resp.command`, `resp.parse(bytes)` (un `resp.Batch { values, used, error }`: las
respuestas completas, cuántos bytes usaron y, si el protocolo está roto, el motivo;
lo que sobra es una respuesta a medias) y el tipo `resp.Value`: `Str`, `Err`, `Int`,
`Bulk` (texto), `Bytes` (un `$` que no es UTF-8), `Nil`, `Arr`, y los de RESP3
`Bool`, `Double`, `Map` (claves y valores alternados), `Push`. Los conjuntos (`~`)
llegan como `Arr`, los números grandes (`(`) como `Str` y los textos verbatim
(`=`) como `Bulk`. Para nombrar `resp.Value` en un programa hay que escribir también
ese segundo `use`. Ver `tests/redis/cliente.duna` (contra un Redis falso en Python que
parte las respuestas al azar), `tests/redis/resp.duna` y `examples/redis/contador.duna`.

### websocket

El paquete `duna-websocket` es WebSocket (RFC 6455), cliente y servidor, sobre las
conexiones de flujo (`listen_stream`, `connect_stream`). El módulo arma y lee el
saludo HTTP (el `GET` con `Upgrade: websocket` y la respuesta `101`) y los frames;
los mensajes llegan como **eventos** en el dato `websocket.Incoming`, uno por
oleada, y se mandan escribiendo un slice de mensajes en `websocket.Send`.

```
use "github.com/xace-subnormal/duna-websocket"

process abrir
    on    start
    write websocket.Serve
= {
    listen_stream(8001)
    true                      // Serve: atender a quien pida WebSocket
}

process eco
    on    each(websocket.Incoming)
    read  websocket.Incoming
    write websocket.Send
= match websocket.Incoming {
    Text(c, s) => [websocket.text(c, "eco: {s}")]
    else => []
}

init {
    load websocket.Sockets
    start websocket.receive    // lee lo que llega (y los saludos)
    start websocket.dial       // manda el saludo de los clientes
    start websocket.transmit   // manda lo que se escribe en Send
    start abrir
    start eco
}
```

Un cliente se conecta con `connect_stream` y escribe `websocket.Connect` con un
`websocket.Dial(conexión, host, ruta)`; cuando el servidor acepta, llega
`Open(c, ruta)`:

```
process conectar
    on    start
    write websocket.Connect
= websocket.Dial(try connect_stream("127.0.0.1", 8001), "127.0.0.1:8001", "/chat")
```

| Nombre | Qué es |
|---|---|
| `websocket.Sockets` | la arena: `Serve` (`bool`: si atiende conexiones entrantes), `Connect` (cada cliente nuevo), `Send` (cada tanda para mandar, `[]Out`) e `Incoming` (cada evento) |
| `Event` | lo que llega: `Open(conn, path)`, `Text(conn, text)`, `Binary(conn, bytes)`, `Closed(conn, code, reason)` |
| `text(c, s)`, `binary(c, b)`, `ping(c, b)` | un `Out` para `Send` |
| `close(c, code, reason)` | pide cerrar; llega `Closed` cuando la otra punta contesta |
| `conn_of(e)` | la conexión de un evento |
| `accept_key(k)`, `encode(op, payload, mask)`, `parse(b, masked)` | lo puro, para probar o para armar frames a mano: el `Sec-WebSocket-Accept` de una clave, los bytes de un frame y los frames completos de un trozo (`Frames { frames, used, code, reason }`) |

Lo que hace solo: contesta los `ping`, junta los mensajes partidos (fragmentados),
enmascara lo que manda un cliente (con una máscara nueva por frame), contesta el
`close` de la otra punta con el mismo código y corta. Si la otra punta no respeta el
protocolo, le manda `close` con el código que corresponde (1002 protocolo, 1007 texto
que no es UTF-8, 1009 más de 16 MB) y llega `Closed` con ese código y el motivo. Si
la conexión se corta sin `close`, llega `Closed(c, 1006, ...)`. Un servidor contesta
un saludo malo con un error HTTP (400, 426 si la versión no es 13, 431 si la
cabecera pasa de 16 KB) y corta; un cliente cuyo servidor no acepta (un `404`, un
`Sec-WebSocket-Accept` equivocado) recibe `Closed(c, 1002, motivo)`.

Detalles: `Serve` atiende solo las conexiones de flujo entrantes que empiezan con
`GET `, así que puede convivir con otras (como `redis`). Los mensajes a una
conexión que no está abierta se descartan. Al cargar la arena, `each` ve una vez el
valor inicial de `Incoming`, `Closed(0, 0, "")`: la conexión 0 no existe. La página
y el WebSocket van en puertos distintos: `http_listen` no le pasa una conexión a
otro protocolo. Sin TLS (`wss://`) ni extensiones (`permessage-deflate`), y las
máscaras salen de un generador sembrado con la hora (no hay una fuente de azar del
sistema; ver docs/friccion.md). Ver `examples/websocket/chat.duna` (un chat para el
navegador), `tests/websocket/servidor.duna` y `tests/websocket/cliente.duna`
(contra un cliente y un servidor escritos a mano en Python) y
`tests/websocket/frames.duna`.

### sqlite

SQLite 3 (`libsqlite3`; en Linux basta la biblioteca sin el paquete de desarrollo).
Las sentencias llevan `?` donde van los datos, y los datos van aparte, en una lista
de `sqlite.Value`: el texto del SQL nunca se arma con ellos, así que un nombre
como `x'); drop table gente; --` se guarda tal cual.

```
type Value { Null, Int(n: int), Real(x: float), Text(s: string), Blob(b: []u8) }
type Rows { columns: []string, rows: [][]Value }
```

```
use "github.com/xace-subnormal/duna-sqlite"

let db = try sqlite.open("agenda.db")                 // o ":memory:"
let _ = try sqlite.script(db, "create table if not exists gente(nombre text primary key, nota real)")
let n = try sqlite.exec(db, "insert into gente values (?, ?)", [sqlite.Text("Ana"), sqlite.Real(7.5)])
let rs = try sqlite.query(db, "select nombre, nota from gente where nota > ?", [sqlite.Real(5.0)])
let nombres = rs.rows |> map(f => sqlite.as_text(f[0]) else "")
let nota = try sqlite.as_float(try sqlite.get(rs, rs.rows[0], "nota"))
let cerrada = sqlite.close(db)
```

| Función | Resultado |
|---|---|
| `open(ruta)` | `!Db`: abre o crea la base (`":memory:"`, una en memoria). El error trae el motivo de SQLite |
| `close(db)` | la base cerrada (`handle` nulo), para guardarla en lugar de la abierta: `Base = sqlite.close(Base)`. Una copia de la abierta usada después es memoria liberada, como en C |
| `is_open(db)`, `version()` | si está abierta; la versión de la biblioteca (`"3.45.1"`) |
| `exec(db, sql, params)` | `!int`: una sentencia sin filas (`insert`, `update`, `create`...), y cuántas filas cambió |
| `query(db, sql, params)` | `!Rows`: todas las filas, con los nombres de las columnas |
| `query_row(db, sql, params)` | `![]Value`: la primera fila, o un error si no hay |
| `script(db, sql)` | `!int`: varias sentencias separadas por `;`, sin parámetros (un esquema); se detiene en la primera que falla |
| `last_insert_id(db)` | el `rowid` de la última fila insertada |
| `as_int`, `as_float`, `as_text`, `as_blob`, `is_null` | leen un `Value`; `as_int` acepta un `Real` sin decimales, `as_float` un `Int`, `as_blob` un `Text` (sus bytes) |
| `kind_name(v)` | `"null"`, `"integer"`, `"real"`, `"text"` o `"blob"`, como `typeof()` |
| `get(rs, fila, columna)`, `column(rs, columna)`, `column_index(rs, columna)` | un valor por el nombre de su columna, una columna entera, su posición (o -1) |

Errores: los de SQLite llevan su mensaje (`sqlite: no such table: nada`,
`sqlite: UNIQUE constraint failed: gente.nombre`); también es un error pasar otra
cantidad de parámetros que los `?` de la sentencia, darle a `exec` o `query` un
texto con más de una sentencia (para eso está `script`; la segunda no se ejecuta)
y usar una base cerrada. Un texto de la base que no es UTF-8 llega como `Blob`.
Las transacciones son sentencias: `exec(db, "begin", [])` ... `"commit"`.

Crear y leer un millón de filas con un número y un texto toma menos de un segundo. La
base lleva adentro el objeto de C (`Db { handle, path }`, con un `extern type`), así que
puede ir en un dato; una cerrada se escribe `sqlite.Db(path: "")`. Ver
`examples/agenda/` y `tests/sqlite/`.

### png_c

Un ejemplo de paquete con una biblioteca de C: hace lo mismo que el módulo
[png](#png) de la biblioteca estándar, con la misma interfaz (`png_c.decode`,
`png_c.info`...), pero descomprime con la zlib de C (`libs = "z"`, y `extern fn` para
`uncompress` y `crc32`). Para leer imágenes en un programa usa `use png`, que no
necesita nada instalado; este sirve para ver cómo se envuelve una biblioteca de C
(memoria reservada y liberada en la misma `fn`, errores de C pasados a `error(...)`).
Ejemplo: `examples/png_cube/` (un cubo que gira con la imagen en sus caras, con
transparencia).

## Gráficos

Una ventana es otra fuente de datos del sistema, como `Key`: el programa no
llama a ninguna biblioteca de C ni usa `unsafe`.

| Dato | Contenido | Uso típico |
|---|---|---|
| `Frame: FrameInfo` | `{ number: int, dt: float }`, una vez por cuadro del monitor | `on changed(Frame)` |
| `Screen: []i32` | la escribe el programa: ancho × alto colores `0xRRGGBB` | `write Screen` |
| `Keys: []string` | las teclas apretadas ahora, por posición física (`"w"`, `"space"`, `"shift"`, `"ctrl"`...) | `read Keys` |
| `KeyNames: [string: string]` | cómo se llama cada tecla de `Keys` en el teclado de quien usa el programa | `on changed(KeyNames)` |
| `Window: WindowState` | cómo está la ventana: su tamaño real, `fullscreen`, `focused`, el monitor, la zona del dibujo... (ver abajo) | `on changed(Window)` |
| `Mouse: MouseState` | `{ x, y, dx, dy: float, left, right, middle: bool, wheel: int }`, en píxeles de `Screen` | `read Mouse` |
| `Touches: []Touch` | los dedos sobre una pantalla táctil: `{ id: int, x, y: float }`, en píxeles de `Screen`; `id` no cambia mientras el dedo sigue apoyado | `read Touches` |
| `Pads: []Pad` | los mandos conectados: `{ id: int, name: string, left_x, left_y, right_x, right_y, left_trigger, right_trigger: float, buttons: []string }` | `read Pads` |

`window(titulo, ancho, alto)` (en `init` o en un proceso) abre la ventana con ese
tamaño lógico, escalada al mayor múltiplo entero que entre en el monitor. Con la
ventana abierta, `Key` trae las teclas de la ventana (con la distribución del
teclado: `"ñ"`, `"?"`). `capture_mouse(true)` esconde el cursor y lo deja fijo,
para mirar con el ratón (entonces solo valen `dx` y `dy`). Cerrar la ventana
termina el programa. En una pantalla táctil, el primer dedo también mueve `Mouse`
(tocar es hacer clic); para varios dedos a la vez, como una palanca y un botón,
está `Touches` (ver `examples/bastion_gpu`).

`fullscreen(true)` pone la ventana en pantalla completa y `fullscreen(false)` la
devuelve a su tamaño. Antes de `window(...)`, la ventana ya se abre así. Es un pedido:
el sistema puede tardar unos cuadros, no hacerlo, o cambiarlo por su cuenta. Cómo quedó
llega como dato en `Window`, que vale desde que se abre la ventana y se publica en el
primer cuadro y cada vez que cambia:

| Campos | Qué son |
|---|---|
| `width`, `height` | el tamaño real de la ventana, en píxeles |
| `fullscreen`, `focused`, `minimized` | si está en pantalla completa, si recibe el teclado y si está minimizada |
| `scale` | la escala que eligió la persona en su sistema (`1.5` es 150 %): para el tamaño de los textos |
| `screen_width`, `screen_height`, `refresh` | el monitor donde está: tamaño en píxeles y Hz |
| `frame_width`, `frame_height` | el cuadro que dibuja el programa: el de `window(...)` o el último `frame_size(...)` |
| `view_x`, `view_y`, `view_width`, `view_height` | dónde se ve ese cuadro dentro de la ventana, en píxeles reales |

El cuadro se escala sin deformarse, con franjas negras si su forma no es la de la
ventana. `frame_size(ancho, alto)` le cambia el tamaño con la ventana abierta (la
ventana no cambia). Para llenar cualquier monitor sin franjas, el cuadro sigue a la
ventana y el dibujo usa `Window.frame_width` y `Window.frame_height`:

```
process ajustar
    on   changed(Window)
    read Window
= {
    frame_size(320 * Window.width / Window.height, 320)   // siempre 320 de alto
}

process dibujar
    on    changed(Frame)
    read  Window
    write Screen
= {
    let w = Window.frame_width
    Screen = range(0, w * Window.frame_height) |> map(i => i32((i % w) * 255 / w))
}
```

El tamaño nuevo rige después de la oleada en que se pidió, y llega en `Window` con el
cuadro siguiente. Lo que se escribió en `Screen` con el tamaño anterior no se vuelve a
mostrar: hay que escribirla de nuevo. En modo GPU, `Drawing` sigue valiendo; si la
cámara usa la proporción del cuadro, sale de los mismos campos.

```
process avisar
    on   changed(Window)
    read Window
= {
    print("{Window.width} × {Window.height}, completa: {Window.fullscreen}")
}
```

`Keys` nombra las teclas por su lugar en el teclado inglés, así `"w"`, `"a"`, `"s"` y
`"d"` están juntas en cualquiera. Además de las que escriben algo están `"enter"`,
`"esc"`, `"backspace"`, `"tab"`, `"space"`, `"capslock"`, `"insert"`, `"delete"`,
`"home"`, `"end"`, `"pageup"`, `"pagedown"`, las flechas (`"up"`...), `"f1"` a
`"f12"`, `"<"` (la que los teclados ISO, como el español, tienen junto al shift
izquierdo) y el teclado numérico: `"numlock"`, `"kp_0"` a `"kp_9"`, `"kp_plus"`,
`"kp_minus"`, `"kp_times"`, `"kp_divide"`, `"kp_period"` y `"kp_enter"`. Un shift, ctrl
o alt da dos nombres, primero el general y después el de su lado: `"shift"` y
`"left_shift"`, o `"shift"` y `"right_shift"`. A `Key` llega lo que se escribe:
`"shift"`, sin el lado, y del teclado numérico, `"1"` o, sin Bloq Num, `"end"`.

`KeyNames` sirve para mostrar una tecla, por ejemplo en un menú para elegirlas:
`KeyNames[k] else k` da `"ñ"` para `";"` en un teclado español. Las que no escriben nada
quedan con el mismo nombre (`"space"`), para que el programa las traduzca. Cambia si
quien juega cambia la distribución. SDL no sabe qué escriben las teclas muertas (la del
acento): esas quedan con el nombre inglés.

Los mandos (de Xbox, PlayStation, Switch y los que SDL conoce) llegan en `Pads`, en
el orden en que se conectaron. Las palancas van de -1 a 1, con `y` positiva hacia
arriba, y los gatillos de 0 a 1 (sin zona muerta: `audio.stick(x, y, 0.15)` la
aplica). `buttons` tiene los nombres de los botones apretados, por posición: `"a"` el
de abajo, `"b"` el de la derecha, `"x"` el de la izquierda, `"y"` el de arriba, y
`"back"`, `"guide"`, `"start"`, `"left_stick"`, `"right_stick"`, `"left_shoulder"`,
`"right_shoulder"`, `"up"`, `"down"`, `"left"` y `"right"` (la cruz).
`rumble(id, grave, agudo, segundos)` hace vibrar el mando `id` (motores de 0 a 1). Para probar sin
un mando, `DUNA_VIRTUAL_PAD="0.5 1 0 0 0 1;a start"` conecta uno virtual de SDL con
esas palancas (izquierda x y, derecha x y), gatillos y botones
(`tests/ventana/mandos.duna`). Con rangos de cuadros, como en `DUNA_KEYS`, hace una cosa
después de otra: `DUNA_VIRTUAL_PAD="20-22:down;40-42:a;60-120:0 1 b"` baja en un menú,
elige, y luego empuja la palanca con `b` apretado. Cada parte tiene hasta seis números y
los botones; las que coinciden en un cuadro se suman, y la que no tiene rango vale
siempre (`tests/ventana/mando_rangos.duna`).

Un proceso que escribe `Screen` en cada `Frame` es todo el bucle de dibujo; el
runtime muestra `Screen` cuando cambia y espera el próximo cuadro del monitor
(sincronización vertical). Como `Screen` se calcula con un `map`, cada cuadro se
reparte entre todos los núcleos. El tamaño de `Screen` tiene que ser ancho × alto:
si no, es un fallo que lo dice.

Dos bibliotecas, escritas en Duna:

- **`use graphics`**: colores (`graphics.rgb`, `rgbf`, `red`, `mix_color`,
  `scale_color`...), imágenes y texturas (`Image`, `sample`) y texto con una
  fuente propia de 5 × 7 con ñ, ¿ y ¡ (`text`, `over_text`).
- **`use three`**: 3D por software (para 3D en la tarjeta gráfica, ver
  [GPU: sandstorm](#gpu-sandstorm)). `three.draw3d(triangulos, camara, ancho, alto,
  sombrear)` recorta contra el plano cercano, descarta las caras de espaldas, parte
  la pantalla en bloques de 32 × 32 y, en cada píxel, se queda con el triángulo más
  cercano y llama a `sombrear(Fragment)`: el sombreador es una función tuya que
  recibe el punto, la normal, la textura (`u`, `v`) y una segunda coordenada (`s`,
  `t`) para mapas de luz, con corrección de perspectiva. `box_triangles`
  arma mundos con cajas.

Ejemplos: `examples/ventana.duna` (fondo animado, el ratón y las teclas, en unas 80
líneas) y **`examples/bastion/`**, un juego de disparos en primera persona al
estilo de Quake: nivel de cajas con mapas de luz horneados con sombras al cargar,
luces dinámicas, centinelas que te persiguen y disparan, botiquines, lava, HUD,
pausa y reinicio (`load Partida`). La simulación son funciones puras
(`simulacion.duna`) y el dibujo también (`dibujo.duna`); `bastion.duna` solo
tiene los procesos. A 480 × 300 un cuadro tarda unos 6 ms con 8 hilos.
`dunac run examples/bastion/bastion.duna` (o `-- bench` sin ventana).

La ventana la abre el runtime con **SDL3**, que se carga al abrirla
(`libSDL3.so.0`, `SDL3.dll` o `libSDL3.0.dylib`): compilar no la necesita, y un
programa sin ventana tampoco. Si no está, `window` falla con un mensaje claro. En
Void: `xbps-install SDL3`; en Debian y Ubuntu: `libsdl3-0`; en MSYS2:
`mingw-w64-ucrt-x86_64-sdl3`. Las pruebas usan `SDL_VIDEODRIVER=dummy`, que no
necesita pantalla.

## Sonido

`play_sound(muestras)` reproduce un `[]f32` de muestras mono a 44 100 Hz (de -1 a
1), mezclado con lo que ya suena (hasta 16 sonidos a la vez; si suenan todos, el
nuevo reemplaza al que menos le falta). `stop_sounds()` corta todo, y
`load_sound(ruta)` lee un `.wav` y lo convierte a ese formato (`![]f32`). No hace
falta una ventana: el sonido usa SDL3, como la ventana, y se carga al primer uso.
Son efectos, así que van en procesos o en `init`, y el proceso corre solo (en el
hilo principal). Mientras algo suena, el programa no termina.

```
const hz = 44100
fn tono(f: float, segundos: float) []f32 =
    range(int(segundos * float(hz))) |> map(i => f32(0.3 * sin(6.2831853 * f * float(i) / float(hz))))

process pitar
    on each(Key)
    read Key
= if Key == "space" { play_sound(tono(440.0, 0.2)) }
```

### El mezclador

Para un juego hay un mezclador que se maneja con datos, como la GPU: el programa
escribe qué suena y el runtime lo mezcla en estéreo.

| Dato | Contenido | Se escribe |
|---|---|---|
| `Sounds: []AudioClip` | `{ samples: []f32, channels: int, rate: int }`: los sonidos cargados (1 o 2 canales, cualquier frecuencia) | pocas veces |
| `Mixer: Mix` | `{ voices: []Voice, streams: []AudioStream }`: lo que suena ahora | cuando cambia algo |
| `Playing: []Playback` | `{ id: int, time, remaining: float, ended: bool }`: cómo va cada voz y cada flujo | lo publica el runtime |

```
Voice       { id: int, sound: int, volume: float, pan: float, pitch: float, loop: bool }
AudioStream { id: int, part: int, volume: float, pan: float, samples: []f32, channels: int, rate: int }
```

Cada voz suena el sonido `sound` (su posición en `Sounds`) y se reconoce por su
`id`: una voz con un id nuevo empieza desde el principio; mientras sigue en `Mixer`
se le pueden cambiar `volume` (1 normal), `pan` (de -1 izquierda a 1 derecha) y
`pitch` (1 normal, 2 una octava arriba y más rápido; 0 la detiene); y si sale de
`Mixer`, se calla. Una voz sin `loop` que terminó queda terminada (`ended` en
`Playing`) aunque siga en `Mixer`: para volver a sonarla, otro id. Los cambios de
volumen y balance se reparten en unos milisegundos, para que no hagan clic.

Un flujo (`AudioStream`) es para música larga que se decodifica mientras suena: cada
vez que el programa le da una `part` mayor que la anterior, esas muestras se ponen
en la cola; `Playing` dice cuántos segundos quedan (`remaining`) para pedir la
siguiente a tiempo. Si una oleada tarda más que lo que queda en la cola, se oye un
hueco y la música sigue cuando llega la parte siguiente: con `ahead` de 1 s aguanta
una oleada de casi un segundo (`tests/audio/` lo revisa con el driver `disk` de
SDL, que escribe el sonido a un archivo). `qoa.music` y `qoa.feed` lo hacen:

```
use "github.com/xace-subnormal/duna-engine/audio"
use "github.com/xace-subnormal/duna-engine/qoa"

arena Juego {
    data Musica: qoa.Music = ...    // qoa.music(2, bytes) al empezar
}

process sonar
    on changed(Frame)
    read Frame, Playing
    update Musica
    write Mixer
= {
    Musica = qoa.feed(Musica, Playing)
    // el viento (Sounds[0]) suena siempre, despacio; la música, por partes
    Mixer = Mix([audio.looping(audio.volume(audio.voice(1, 0), 0.3))], [Musica.stream])
}
```

El runtime copia los sonidos al escribir `Sounds` (los que no cambiaron se
conservan) y Mixer se aplica después de cada oleada. Un sonido o un flujo con
`channels` distinto de 1 o 2, o un `rate` fuera de 1000 a 384 000, es un error que
lo dice. Mientras una voz o un flujo suena, el programa no termina (una voz con
`loop`, nunca: hay que sacarla de `Mixer`). `play_sound` sigue funcionando al
lado del mezclador. Sin ventana, `Playing` se publica cada 50 ms mientras algo suena;
con ventana, en cada cuadro.

Si no hay dispositivo de sonido (una computadora sin tarjeta de sonido, un servidor,
o SDL sin un driver que sirva), el programa no falla: avisa una vez por la salida de
errores y sigue sin sonido. El mezclador avanza igual con el reloj, así que las voces
terminan y los flujos piden sus partes como si sonaran (`tests/ventana/sin_sonido`).

## GPU: sandstorm

`use sandstorm` dibuja con la tarjeta gráfica (OpenGL 3.3), a la resolución real de
la ventana. Se usa junto con `three` (cámara, cajas) y `graphics` (colores,
imágenes), cada uno con su `use` y su prefijo. Igual que con `Screen`, el programa no llama a funciones de dibujo:
escribe datos del sistema: `Gpu` y `Drawing`, y si dibuja en texturas, `Passes`.

| Dato | Contenido | Se escribe |
|---|---|---|
| `Gpu: GpuResources` | `{ meshes: []Mesh, textures: []Texture, shaders: []Shader }` | pocas veces (al empezar, al cambiar de nivel) |
| `Drawing: Canvas` | `{ background: i32, draws: []Draw }`: lo que se dibuja en este cuadro | en cada cuadro |
| `Passes: []Pass` | `{ target: int, background: i32, draws: []Draw }`: lo que se dibuja antes, en texturas | en cada cuadro (opcional) |

```
Mesh     { vertices: []f32, attributes: []int, indices: []i32 }   // attributes: f32 por vértice de cada uno
Texture  { width: int, height: int, px: []i32, smooth: bool }     // smooth: filtrado lineal y mipmaps
Shader   { vertex: string, fragment: string, uniforms: []string } // GLSL 3.30
Draw     { shader: int, mesh: int, textures: []int, values: []f32,
           blend: int, instances: []f32, per_instance: []int, one_sided: bool }
```

Un `Draw` se refiere a los recursos de `Gpu` por su posición. Cada atributo de la
malla llega al sombreador en `layout(location = 0)`, `1`...; las texturas, en
`sampler2D texture0`, `texture1`...; y `values`, en los uniformes que nombra
`Shader.uniforms`, en ese orden (un `mat4` consume 16, un `vec3` 3). El tipo de
cada uniforme lo dice el sombreador. Si el texto GLSL no empieza con `#version`, se
agrega `#version 330 core`. Los sombreadores se escriben cómodos con texto crudo
(`` `...` ``).

Un nombre de `uniforms` también puede ser un **bloque de uniformes**
(`layout(std140) uniform Huesos { mat4 huesos[256]; };`), para datos grandes como
las matrices de un esqueleto: OpenGL 3.3 y ES 3.0 garantizan bloques de 16 KB (256
`mat4`), mucho más que los uniformes sueltos. sandstorm le da un buffer propio y le
copia los valores del trazo, en el orden de std140 (un `mat4` son 16 valores; un
`vec3` ocupa 4). Si el bloque es el último uniforme puede recibir menos valores que
su tamaño (el resto queda sin definir), así un esqueleto chico no manda 4096.

Lo que vale cero en un `Draw` es lo más simple (opaco, una sola copia, las dos caras),
así que se puede escribir solo lo que hace falta: `Draw(shader: 1, mesh: 0,
values: cam)`.

- **`blend`**: `0` opaco, `1` transparencia (vidrio, agua: según la opacidad que
  da el sombreador) y `2` suma (fuego, chispas). Se dibuja primero todo lo opaco y
  después lo demás, en el orden de la lista y sin escribir la profundidad: si dos
  transparentes se tapan, conviene ponerlos del más lejano al más cercano.
- **`instances`** y **`per_instance`**: la misma malla muchas veces en un solo trazo.
  `instances` tiene los valores de todas las copias, una tras otra, y `per_instance` cuántos tiene
  cada atributo; llegan al sombreador desde `layout(location = 8)`, distintos en
  cada copia. Con `per_instance` vacío hay una sola copia.
- **`one_sided`**: no dibuja las caras de espaldas (las que en pantalla giran al
  revés que el reloj). Las mallas de `three` ya vienen orientadas.

El runtime sube a la GPU solo lo que cambió de `Gpu` (compara el contenido de cada
recurso) y borra lo que ya no está. Un sombreador que no compila se informa con el
mensaje de OpenGL y no dibuja; un trazo que se refiere a un recurso que no existe, o
que da otra cantidad de valores, es un fallo que lo dice. Si el programa también
escribe `Screen`, se dibuja encima, como una capa: el byte alto del color es la
transparencia, y `sandstorm.transparent` deja ver el 3D (para el HUD). La ventana se abre
en modo GPU si el programa escribe `Gpu`, `Drawing` o `Passes`.

**Dibujar en texturas** (render a textura): una `Texture` sin píxeles (`px` vacío,
con `width` y `height`) es un **destino**: la GPU puede dibujar en ella.
`sandstorm.target_texture(ancho, alto, suave)` la arma. Cada `Pass` de `Passes`
limpia su destino con `background` (que puede ser transparente) y dibuja sus
`draws` igual que `Drawing`, a la resolución del destino; las pasadas van en orden
y antes de `Drawing`, así que una pasada puede usar lo que dibujó otra anterior. Después,
cualquier trazo usa el destino como otra textura: un destino se ve igual que una
textura normal (la primera fila arriba), y sus bordes no se repiten. Un trazo no
puede usar la textura en la que está dibujando. Sirve para posprocesado (desenfoque,
colores, un televisor viejo), espejos y cámaras de seguridad, dibujar a baja
resolución y agrandar, y sombras. Para el posprocesado, la biblioteca trae
`screen_mesh()` (dos triángulos que cubren todo, con u, v de 0 a 1 desde arriba a
la izquierda), `screen_shader(fragment, uniforms)` (el sombreador de píxeles recibe
`in vec2 coord`), `copy_fragment` y `screen_draw(shader, malla, texturas, valores)`:

```
Passes = [Pass(1, graphics.black, [escena])]      // la escena, en la textura 1
Drawing = Canvas(graphics.black, [sandstorm.screen_draw(1, 2, [1], [f32(t)])])
```

Para que un destino no quede dado vuelta, sandstorm envuelve el `main` del
sombreador de vértices (lo renombra y agrega un uniforme `duna_flip_y`), así que
esos dos nombres no se pueden usar en un sombreador. Ejemplo:
`examples/sandstorm/retro.duna` (una vista desde arriba en un monitor, y la escena a
160 × 100 con efecto de televisor).

La biblioteca trae matrices (`camera_matrix` con la `Camera` de `three`,
`translation_matrix`, `rotation_y`, `matrix_mul`...), mallas desde los triángulos
y las cajas de `three` (`mesh_of_boxes`, `cube_mesh`), `texture_of(Image, smooth)`,
y un sombreador listo con textura, una luz, transparencia y copias:
`basic_shader()`, `basic_draw` y `instanced_draw` (con un `[]Instance`: posición,
giro, escala y color de cada una). Los colores llevan la transparencia en el byte
alto: `with_transparency(c, 0.5)`, y un tinte transparente hace transparente el
trazo. Ejemplo: `examples/sandstorm/cubos.duna` (400 cubos en un solo trazo, dentro
de un agua transparente, a 960 × 600 y al ritmo del monitor en una Intel Iris Xe).

`DUNA_CAPTURE=cuadro.ppm` guarda el último cuadro al terminar; `tests/gpu/` lo usa
para revisar colores en una ventana de verdad (se omite si no hay pantalla).

Para probar un juego sin tocarlo, sin cambiar su código: `DUNA_FRAMES=N` lo termina
después del cuadro `N` (como `exit()`: con `DUNA_CAPTURE`, ese es el cuadro que se
guarda), y `DUNA_KEYS` aprieta teclas inventadas en rangos de cuadros, que llegan a
`Keys` y, en el primer cuadro de cada rango, a `Key`:

```
DUNA_FRAMES=300 DUNA_KEYS="20-140:w;150-152:e" DUNA_CAPTURE=final.ppm dunac run juego.duna
```

camina con `w` del cuadro 20 al 140, aprieta `e` en el 150 y guarda el cuadro 300
(`tests/ventana/teclas_inventadas`). Varias teclas a la vez van con `+` (`10-60:w+d`).

## Recarga en caliente (experimental)

`dunac run --live programa.duna` ejecuta el programa y vigila sus archivos (el
programa y los módulos que usa). Al guardar uno, recompila y el programa sigue con
el código nuevo **sin perder su estado**: en Bastión, cambias la gravedad y sigues
en el mismo lugar, con la misma salud y los mismos centinelas.

Funciona porque en Duna el estado está separado del código: todo lo que sobrevive
de una onda a la siguiente está en las arenas, y entre ondas no hay ningún proceso
a medias. Al recompilar, el programa termina la onda en curso, guarda sus arenas
(con el formato de `unload ... to`) y sale; la versión nueva las retoma al
cargarlas. Lo que conviene saber:

- **Se conservan las arenas que escriben los procesos.** Las demás (texturas, un
  nivel calculado, constantes) se recalculan, así que un cambio en sus valores
  iniciales se ve enseguida. En una arena que se conserva, cambiar el valor inicial
  de un dato no tiene efecto: el dato ya existe. Para volver a empezar, `load` de
  nuevo (Bastión lo hace con R) o reinicia `dunac`.
- **Los structs se emparejan por nombre de campo.** Un campo nuevo empieza en
  cero (`0`, `0.0`, `false`, `""`, `[]`), uno quitado se descarta y uno que
  cambió de tipo y no se puede leer vuelve a cero. Renombrar un campo es quitarlo
  y agregar otro: pierde su valor.
- **`init` se vuelve a ejecutar** (las arenas se cargan con lo guardado). Por eso
  una ventana se cierra y se vuelve a abrir, y `Time` empieza de nuevo.
- **Si el código nuevo tiene errores**, se muestran y sigue corriendo la versión
  anterior.
- Si el programa no termina su onda en 5 segundos (un bucle infinito), se
  reinicia sin su estado.

Es experimental: no forma parte de lo que el lenguaje garantiza y puede cambiar.
Usa solo POSIX, así que debería andar en macOS y los BSD, pero solo se probó en
Linux; en Windows todavía no funciona. `tests/vivo.sh` lo prueba.

## Paralelismo

El compilador ordena los procesos por **niveles**: si `a` escribe un dato que `b`
lee, `b` va en un nivel posterior. Los procesos del mismo nivel no comparten datos
que se escriban, así que el runtime los ejecuta a la vez en un pool de hilos
(`dunac plan` muestra los niveles). Para que el programa siga siendo determinista:

- la salida de los procesos que corren en paralelo se guarda en un buffer por
  proceso y se imprime en el orden del plan;
- cada hilo tiene su propia arena temporal, y las arenas de datos se protegen con
  un mutex al crecer;
- los procesos con efectos globales (`load`, `unload`, `start`, `stop`, `exit`,
  `unsafe`) corren solos, después de los paralelos de su nivel;
- un dato puede tener varios escritores: corren en orden fijo (el de declaración)
  y nunca en paralelo entre sí. Si uno de ellos se activa con ese dato, corre
  después de los demás, para ver lo que escribieron.

### Oleadas

El runtime corre los procesos en **oleadas**. Cada una la empieza un solo evento
de afuera (el fin de `init`, una línea, el fin de la entrada, una tecla, un
mensaje, una conexión, un cuadro, un instante de los ticks o el fin de una oleada
de procesos con `next`) y recorre el plan
nivel por nivel, corriendo los procesos activados. El evento siguiente espera a
que termine. Los ticks van en una grilla de milisegundos exactos, contada desde la
oleada en que arrancó cada proceso: los que arrancan juntos vencen en los mismos
instantes, y los ticks del mismo instante comparten oleada (un `tick(10ms)` y un
`tick(20ms)` coinciden cada 20 ms). Así el agrupamiento no depende de cuándo
despierta el programa. Un intervalo es siempre un entero de `ms` o `s`.

La grilla empieza en el instante de la oleada donde corrió el `start`: el comienzo
de `init`, la llegada del evento, o el instante **programado** del tick (aunque
esa oleada corra tarde), así que lo que arranca un proceso con tick queda alineado
con él. Lo que arranca con una línea o una tecla tiene su propia grilla.

Si el programa se atrasa (un cálculo largo, una llamada a C que espera), al
liberarse corren las oleadas atrasadas de la más vieja a la más nueva, pero
**cada proceso corre una sola vez** y salta al siguiente punto de su grilla que
no pasó, sin salirse de ella. Un proceso que arranca en un tick atrasado puede
tener su primer vencimiento ya pasado, y corre enseguida. La ventana tampoco
recupera cuadros atrasados. Por eso no hay **espiral de la muerte**: un proceso
con `tick(10ms)` que tarda 30 ms corre una vez tras otra, sin acumular
vencimientos, y entre vuelta y vuelta se atienden la entrada, las teclas y la
red. Lo que cambia con el atraso es cuántos ticks se pierden: para medir tiempo
conviene leer `Time` (o `Frame.dt`) en vez de contar ticks.

Un proceso corre a lo sumo una vez por pasada. La única forma de despertar a uno que va antes en el plan es `load` (o
`unsafe`), y entonces la oleada da otra pasada; `dunac plan` lo avisa
(`↳ load Juego despierta a mostrar...`).

`DUNA_TRACE=1` muestra en stderr cada oleada con su causa, los procesos que
corrieron con su nivel y los datos que cambió cada uno, los `when` que no
corrieron (y si fue por ser falsos o por ya ser verdaderos), los fallos y las
segundas pasadas, intercalados con lo que imprime el programa:

```
── oleada 8: InputEnd
   nivel 1  preparar  cambia: Celdas, Ancho, Alto
── oleada 9: tick avanzar
   nivel 2  avanzar  cambia: Celdas, Generacion
   nivel 3  dibujar
```

### Publicación atómica

Un proceso trabaja sobre copias locales de los datos que escribe (y al leerlos ve
sus propias escrituras). Al terminar, publica todos sus cambios juntos. Nadie ve un
estado a medias, y si el proceso falla no publica nada.

### Procesos de fondo

Una oleada lenta frena todo: mientras corre, no se atienden teclas, líneas, red ni
cuadros. Un proceso con `background` en la cabecera calcula **en su propio hilo**,
y el resto del programa sigue con sus oleadas:

```
process generar_nivel
    on     changed(PedidoNivel)
    read   PedidoNivel
    write  Nivel
    background
= generar(PedidoNivel)
```

- **Lee una copia.** Al activarse, en su oleada, copia lo que lee (y lo que
  escribe, para `update`). Lo que publiquen los demás mientras calcula no lo ve.
  Copiar es barato (unos 0,8 ms por cada 8 MB contiguos), pero no gratis.
- **Publica en su propia oleada.** El resultado es un evento externo más
  (`DUNA_TRACE` la muestra como `background generar_nivel`): se publica entero, de
  una vez, como cualquier proceso, y despierta a los que dependen de él.
- **Un trabajo a la vez por proceso.** Lo que llega mientras calcula lo decide
  su trigger: con `changed`, `when` y `start`, al terminar se lanza otro con los
  valores nuevos (los pedidos intermedios se juntan); con `each`, los eventos
  esperan en la cola y se procesan en orden; los `tick` se saltan, como los
  atrasados. `next` vuelve a lanzarse apenas publica.
- **Fallos:** se informan en la oleada del resultado, con la política de `on error`.
- **Se descarta sin error** si el proceso se detuvo o si una de sus arenas se cargó
  o se descargó mientras calculaba.

El compilador exige que un proceso de fondo sea **el único que escribe sus datos**
(si otro los cambiara mientras calcula, esa escritura se perdería), que no escriba
datos del sistema ni datos `soa`, y que no use `start`, `stop`, `load`, `unload`,
`exit`, la red, el sonido, la ventana ni `unsafe`. Puede usar `print` (se muestra
al publicar), `exec` y archivos: leerlos para cargar recursos, o escribirlos para guardar
sin congelar el programa. Una escritura de archivo ocurre al calcular, no al
publicar: si el proceso falla después, el archivo ya quedó escrito.

**Determinismo:** qué calcula un trabajo no depende de los hilos, pero en qué
oleada llega sí. Con `DUNA_BACKGROUND=wait` (o `DUNA_THREADS=1`), cada trabajo corre
enseguida al lanzarse, en el mismo hilo, y se publica en la oleada siguiente,
antes que cualquier otro evento: la salida es la misma en cualquier máquina. Las
pruebas lo usan (`tests/programas/fondo_determinista.duna`).

En la recarga en caliente, los trabajos en curso se descartan; al cargar las arenas,
`changed` y `when` vuelven a lanzarlos.

### Fallos y supervisor

Un proceso falla con `error("...")`, con `try` sobre un error o con un pánico
(índice fuera de rango, división entre cero, `min` de un flujo vacío). Sus
escrituras se descartan; los `print` y los `start`/`stop` que ya hizo no. El
bloque `init` actúa como supervisor e indica qué hacer con cada proceso:

```
start despachar                       // stop (por defecto): el proceso se detiene
start despachar on error continue     // sigue activo: la próxima activación corre normal
start despachar on error exit         // el programa termina
```

El error se informa con el proceso y la línea. Si algún proceso se detuvo por un
fallo, el programa termina con código 101. Fuera de los procesos (en `init`), un
fallo termina el programa.

`examples/paralelo.duna`: unos 130 ms con `DUNA_THREADS=1` y 45 ms con 4 hilos.

`tests/hilos/fallos.duna` hace fallar procesos en hilos trabajadores mientras
reciben eventos con `each`, y debe dar la misma salida con 1 y con 4 hilos.

### Verificación de hilos

`make threads` busca carreras de datos con **ThreadSanitizer** y **Helgrind** dentro
de un entorno glibc. En musl, TSan no arranca y Helgrind no reconoce los mutex.
El entorno se prepara una vez, sin root, con `tests/glibc/preparar.sh`: descarga
el rootfs oficial de Void (glibc), verifica su SHA-256 e instala gcc y valgrind
en `~/.cache/duna-glibc`. Después se usa con bwrap mediante `tests/glibc/en-glibc.sh`.

- `dunac build --tsan` instrumenta también el **código generado**, no solo el
  runtime. Así TSan comprueba en ejecución la garantía del compilador de que los
  procesos de un mismo nivel no comparten datos escritos.
- Cada herramienta tiene un control que debe fallar: un runtime sin el mutex de
  las arenas, y un programa cuyo IR se edita para forzar al mismo nivel dos
  procesos que comparten un dato. Si algún control no se detecta, el script falla.

### Verificación de memoria

`make sanitize` corre los programas de `make test` que tienen salida esperada con
**AddressSanitizer** y **UndefinedBehaviorSanitizer**, en el mismo entorno glibc.
`dunac build --asan` instrumenta el código generado y el runtime se compila con los
dos sanitizadores. Las arenas reparten bloques grandes de `malloc`, así que el
runtime envenena la parte libre de cada bloque: leer después del final de un slice
se detecta aunque la memoria sea del mismo bloque. Un programa falla si su salida
cambia o si un sanitizador avisa, y hay dos controles que deben detectarse (un
runtime que escribe fuera de un bloque y un `unsafe` que lee fuera de un slice).

`make fuzz` cambia al azar los programas `.duna` del repositorio durante 5 minutos
(`FUZZ_SEGUNDOS`) y busca que `dunac` se cuelgue, muera por una señal o dé un error
interno, y que un programa que pasa la revisión no compile o muera por una señal.
Cada hallazgo queda en `build/fuzz/`.

**Dentro de un proceso:** una tubería de `map` sobre un slice, un `range` o un dato
`soa` (por ejemplo `range(n) |> map(i => pesado(i))`) se compila en una función que
calcula un tramo, y el runtime reparte los tramos entre hilos auxiliares cuando hay
al menos 10 000 elementos (`DUNA_PAR_MIN` cambia el umbral). Cada elemento va a su
posición, así que el resultado es el mismo con cualquier cantidad de hilos. Se
reparte solo si las funciones no tienen efectos (`print`, `error`...) ni llaman a
C (una `fn` `extern`, un bloque `unsafe`, o una `fn` que llega a alguna de ellas,
también pasada por nombre como en `map(f)`: C puede tener estado y no ser seguro
entre hilos); si un tramo falla (un índice fuera de
rango), el fallo se lanza en el proceso cuando terminan todos. Si otro proceso ya
está usando los hilos auxiliares, la tubería corre en el hilo propio.

**Elementos caros.** Si calcular cada elemento lleva un bucle (una tubería, un
`fold`, una función incluida que recorre un slice, o una `fn` que tiene alguno o
que se llama a sí misma), el `map` se reparte aunque tenga pocos elementos, desde
tantos como hilos, y en tramos de hasta un elemento: `range(48) |> map(h =>
cabeza(h))`, con una secuencia entera por cabeza, usa los 8 hilos. Con menos
elementos que hilos va en orden, para que se repartan los `map` de adentro.

**Resultados con slices o textos** (`[]float`, `string`, un struct con un slice)
también se reparten: cada hilo auxiliar arma sus elementos en su memoria temporal
y, al terminar el reparto, se la entrega al proceso, que la libera con la suya al
terminar. No se copia nada. Esto vale para los resultados temporales: un `map`
que se asigna directo a un dato (`Xs = ... |> map(...)`) con elementos así, o uno
que da enums, todavía corre en el hilo propio.

Las **reducciones de enteros** (`int`, `i32`, `u8`) también se reparten: `sum`,
`count`, `min` y `max` de una tubería de `map` y `filter`, y los `fold` de la forma
`(acc, x) => acc ⊕ g(x)` (o `g(x) ⊕ acc`), con `⊕` en `+`, `*`, `min` o `max` y `g`
sin `acc`, por ejemplo `range(n) |> fold(0, (a, i) => a + costo(i))`. Cada tramo
reduce lo suyo y lo combina con los demás con una operación atómica; como en enteros
`⊕` es asociativo y conmutativo (también al desbordar), el resultado es el mismo que
en orden. Las reducciones de `float` y los demás `fold` van siempre en orden, porque
ahí el orden cambia el resultado. Con menos de 10 000 elementos, con un solo hilo o
dentro de un tramo que ya corre en paralelo, la reducción va en orden en el mismo
hilo, sin armar el tramo. En una máquina de 8 hilos, una suma o un `count` grande va
de 3 a 4 veces más rápido.

## unsafe

`unsafe` habilita, de forma explícita y localizada, lo que el compilador prohíbe:

```
unsafe process mejorar           // puede formar parte de un ciclo de procesos
    on changed(Error) ...

extern fn exp(x: float) float    // función de C (libc, libm o -lmibiblioteca)

fn exponencial(x: float) float = unsafe { exp(x) }  // llamar extern requiere unsafe
fn rapido(xs: []float, i: int) float = unsafe { xs[i] }  // sin comprobar rangos
```

- **Ciclos:** un ciclo entre procesos es un error, salvo que alguno de ellos sea
  `unsafe process`. El ciclo se corta en ese proceso: corre primero, con el valor
  anterior de lo que recibe, y se reactiva cuando cambia. El runtime itera hasta
  que los datos dejan de cambiar. Si nunca se estabilizan, el programa termina
  con un error. Ver `examples/unsafe.duna` (método de Newton).
- **extern fn:** declara una función de C. Los parámetros y el retorno son
  números (`int` es `int64_t`, `i32` es `int32_t`, `u8` es `uint8_t`, `f32` es
  `float`...), `bool`, punteros o un `extern type`; sin tipo de retorno, devuelve nada.
  Un `extern fn` puede llevar el nombre de un builtin (`extern fn exp`, de antes
  de que `exp` viniera incluida): en ese programa, la llamada va a la de C.
- **Bibliotecas de C:** `examples/cripta/` es un juego en 3D estilo raycaster
  (texturas, piso y techo, orbes con halo, minimapa) que abre su ventana con SDL2
  sin una línea de C. El motor (`motor.duna`) es Duna puro y calcula cada cuadro
  en todos los núcleos (640×400: unos 600 cuadros por segundo con 8 hilos, 150
  con uno); los procesos que llaman a SDL son `unsafe` y corren solos, en el hilo
  principal. `dunac run examples/cripta/cripta.duna -lSDL2` (o `-- bench` para
  medir sin ventana). Para gráficos ya no hace falta: ver [Gráficos](#gráficos).
- **`unsafe { ... }`:** dentro no se comprueban índices ni divisiones entre cero,
  y se pueden llamar funciones extern. Un proceso que usa `unsafe` corre solo, y
  también uno que llama (directa o indirectamente) a una `fn` con `unsafe` o a un
  `extern fn`: así el código de C nunca se llama desde dos hilos a la vez (`dunac
  plan` muestra el motivo). Por lo mismo, un proceso de fondo no puede llamarlas, y
  una tubería grande que las llama no se reparte entre hilos.
- **Punteros crudos** (`*T`), solo dentro de `unsafe`:

  ```
  extern fn malloc(n: int) *u8
  extern fn free(p: *u8)

  unsafe {
      let p = ptr(xs)               // dirección del primer elemento de un slice
      let x = p[2]                  // leer (sin comprobar nada)
      let q = p + 3                 // aritmética en elementos; q - p es 3
      let buf: *int = malloc(32)    // *u8 se convierte a cualquier *T (como void*)
      buf[0] = 42                   // escribir a través del puntero
      print(as_slice(buf, 4), is_null(buf))
      free(buf)
  }
  ```

  Los punteros pueden estar en variables, parámetros y funciones `extern`, pero no
  en datos, campos ni slices (para eso, `extern type`). Escribir con un puntero en la memoria de un dato
  saltea la publicación atómica: es responsabilidad de quien lo hace.
- **extern type:** un objeto de una biblioteca de C (`sqlite3*`, `FILE*`...), del
  que Duna no sabe nada:

  ```
  extern type Sqlite
  extern fn sqlite3_open(ruta: *u8, db: *Sqlite) i32     // sqlite3**: *Sqlite
  extern fn sqlite3_close(db: Sqlite) i32

  arena Base { data Db: Sqlite = Sqlite() }              // Sqlite() es el nulo
  ```

  Ocupa lo mismo que un puntero y puede ir en variables, datos, campos y slices.
  Solo se guarda, se compara con `==` y se pasa a funciones `extern`: no se hacen
  cuentas con él ni se mezcla con un número ni con otro `extern type`. Guardar la
  arena en un archivo guarda la dirección, que no sirve en otra corrida.

## Archivos

`unload Partida to "partida.txt"` guarda los datos de la arena antes de
descargarla, uno por línea, con la misma sintaxis de Duna:

```
Nivel = 3
Titulo = "partida \"3\"\ncon ñ"
Jugadores = [Jugador(nombre: "ana", pos: 1.25)]
Stock = ["leche": 2, "pan": 3]
```

`load Partida from "partida.txt"` carga la arena y toma de ahí los datos que
encuentre; los que falten (o todos, si el archivo no existe) toman su valor
inicial. Se ignoran las líneas vacías, los comentarios `//` y los nombres
desconocidos. Un archivo mal formado es un fallo que indica el archivo y la línea.

**El formato es estable**, para que un archivo siga sirviendo cuando el programa
cambia:

- La primera línea es `// duna: guardado 1`, la versión del formato. Un
  programa no carga un archivo de una versión más nueva que la suya (falla con un
  mensaje que lo dice); uno sin esa línea se lee como de la versión 1.
- Los datos se escriben sin el prefijo de su módulo (`Puntos`, no `geo.Puntos`),
  y al leer se acepta con o sin prefijo, igual que en los structs y las variantes
  (`geo.Punto(...)`): el nombre del tipo dentro de un valor es informativo.
- Un struct con `campo:` se lee por nombre: los campos que faltan quedan en cero
  (`0`, `""`, `false`, `[]`, la primera variante), los que sobran se ignoran y el
  orden no importa. Sin `campo:`, los valores van en el orden de la declaración.
- Cambiar el tipo de un dato o de un campo, o quitar una variante que el archivo
  usa, no se adivina: la carga falla con la línea del archivo.
- Un diccionario se puede escribir con las claves en cualquier orden: al leerlo
  se ordena, y si una clave se repite, gana la última.
El archivo se escribe en uno temporal que luego se renombra, así que nunca queda a
medias. Dentro de un proceso, para guardar una arena hay que leer todos sus
datos. `from` y `to` no son palabras clave.

### Archivos propios

Para cualquier otro archivo (imágenes, informes, niveles hechos en otro programa):

| Función | Resultado |
|---|---|
| `read_file(ruta)` | `!string`: todo el archivo como texto |
| `read_bytes(ruta)` | `![]u8`: todo el archivo, byte por byte (para PNG, WAV o formatos propios) |
| `write_file(ruta, texto)`, `write_bytes(ruta, bytes)` | reemplaza el archivo (con un temporal que se renombra: nunca queda a medias) |
| `append_file(ruta, texto)` | agrega al final (lo crea si no existe) |
| `file_exists(ruta)` | `bool` |
| `list_dir(ruta)` | `![]string`: los nombres de una carpeta, ordenados (`""` es la carpeta actual) |
| `make_dir(ruta)` | crea la carpeta y las que falten en el camino (como `mkdir -p`); si ya existe, no hace nada |
| `remove_file(ruta)` | borra un archivo (o una carpeta vacía) |
| `rename(de, a)` | mueve o renombra; si `a` existe, lo reemplaza |
| `file_info(ruta)` | `!FileInfo`: `{ size: int, modified: float, is_dir: bool }`; `modified` en segundos Unix (desde 1970) |

Las rutas son relativas a la carpeta donde corre el programa (la carpeta actual).
Para los archivos que vienen con el programa (modelos, música, niveles) está
`program_path(nombre)`, que da la ruta del archivo junto al programa: con `dunac run`
o `dunac jit`, en la carpeta del `.duna` principal; en un ejecutable armado con
`dunac build`, en la carpeta del ejecutable. Así el juego los encuentra aunque se
abra desde otra carpeta. Una ruta absoluta queda igual, y `program_path("")` es la
carpeta. Es una función pura: va en cualquier lado.

```
let modelo = read_bytes(program_path("modelos/arbol.glb")) else []
```

Leer puede fallar
como valor (`read_file("x") else ""`, `try read_bytes(r)`); si escribir o crear
una carpeta falla (también si la carpeta del archivo no existe: créala antes con
`make_dir`), el proceso falla, como `unload`. Son efectos: van en procesos o en `init`, no en `fn`,
y el proceso que los usa corre solo.

```
let ppm = "P3\n{ancho} {alto}\n255\n" + join(Pixeles |> map(p => "{p.0} {p.1} {p.2}"), "\n")
write_file("arena.ppm", ppm)
let nivel = split(read_file("nivel1.txt") else "", "\n")
```

### Ejecutar programas

`exec(programa, args)` corre otro programa, espera a que termine y devuelve
`!ExecOutput`: `{ code: int, stdout: string, stderr: string }`.

```
let r = try exec("git", ["log", "--oneline", "-3"])
if r.code != 0 { error("git falló: {r.stderr}") }
print(r.stdout)
```

- **Sin shell:** el programa se busca en `PATH` y cada argumento llega tal cual
  (espacios, `$`, comillas). Para tuberías o redirecciones, pide la shell:
  `exec("sh", ["-c", "ls | wc -l"])`.
- **El error** es no poder lanzarlo (no existe, no se puede ejecutar). Un código
  distinto de 0 no es un error: queda en `code`. Si lo mata una señal, `code` es
  128 más la señal, como en la shell.
- La entrada del programa está vacía; su salida y sus errores se leen a la vez,
  así que no se traba aunque escriba mucho en los dos.
- Es un efecto, como los archivos: va en procesos o en `init`, y el proceso que lo
  usa corre solo. Mientras el programa corre, la oleada espera; para no frenar
  nada, úsalo en un [proceso de fondo](#procesos-de-fondo), que publica el
  resultado cuando termina (`tests/programas/exec_fondo.duna`).
- En Windows, por ahora, `exec` siempre falla con el error «exec todavía no está
  en Windows».

## HTTP

HTTP/1.1 sobre el TCP del runtime, sin TLS en el servidor; el cliente también habla
`https://`. Lo puro (URLs, consultas, rutas con parámetros) está en el
paquete `duna-http` (ver [http y html](#http-y-html)).

**Servidor.** `http_listen(puerto)` abre un puerto en esta máquina y
`http_listen_public(puerto)` en todas las interfaces (hasta 8 puertos, y conviven con
`listen`). Cada petición completa llega por el dato del sistema `Request`, un
`HttpRequest { id: int, method: string, path: string, query: string, headers: [string: string], body: string }`:

- `path` viene decodificado (`/hola%20mundo` es `/hola mundo`) y `query` crudo, lo
  que va después de `?` (léelo con `http.query`).
- Los nombres de las cabeceras van en minúsculas; una cabecera repetida se une con
  `", "`. El cuerpo puede venir con `content-length` o `chunked`; a `Expect:
  100-continue` se le contesta solo.

`respond(id, estado, cabeceras, cuerpo)` contesta. Puede ir en la misma oleada o
después, desde otro proceso (el `id` dice a qué petición): por ejemplo, después de
un trabajo de fondo. El runtime agrega `content-length` y `date`, y
`content-type: text/plain; charset=utf-8` si no pones otro; a una petición `HEAD`
le manda solo la cabecera. Responder dos veces, o a un cliente que ya se fue, no
hace nada. Las conexiones siguen abiertas para la próxima petición (keep-alive),
salvo que el cliente pida cerrar, y las peticiones seguidas se atienden en orden.
Son aparte de las de `listen`: no llegan por `Message` ni cuentan en `Connections`.
Límites: 64 KB de cabecera (si no, 431), 16 MB de cuerpo (413) y 64 conexiones a la
vez (503).

```
use "github.com/xace-subnormal/duna-http"

process api
    on each(Request)
    read Request
= {
    let r = Request
    let u = http.route("/usuarios/:id", r.path) else [:]
    if contains(u, "id") {
        respond(r.id, 200, ["content-type": "application/json"], "{{\"id\": {u["id"] else "0"}}}")
    } else {
        respond(r.id, 404, [:], http.status_text(404))
    }
}

init {
    http_listen(8080)
    start api
}
```

**Enrutador.** Con varias rutas, `http.router(rutas, método, ruta)` dice cuál
coincidió y con qué parámetros. Cada ruta es `"MÉTODO patrón"` (o solo el patrón,
para cualquier método); gana la primera de la lista que calza con el camino (como
`route`: `:id` toma un segmento, `*resto` al final toma lo que queda, con sus `/`)
y acepta el método (`HEAD` usa las rutas `GET`). Devuelve un
`http.Routed { status: int, route: string, params: [string: string], allow: string }`:

- `status` 200: `route` es la ruta que coincidió, tal como está en la lista (sirve
  para un `match`), y `params` sus parámetros.
- `status` 404: ninguna ruta tiene ese camino.
- `status` 405: alguna lo tiene, pero con otro método; `allow` dice cuáles sirven
  (`"GET, DELETE"`), para la cabecera `Allow`.

```
use "github.com/xace-subnormal/duna-http"

fn rutas() []string = ["GET /usuarios", "GET /usuarios/:id", "DELETE /usuarios/:id", "GET /archivos/*resto"]

process api
    on each(Request)
    read Request
= {
    let r = Request
    let e = http.router(rutas(), r.method, r.path)
    let cuerpo = match e.route {
        "GET /usuarios" => "todos"
        "GET /usuarios/:id" => "usuario {e.params["id"] else ""}"
        "DELETE /usuarios/:id" => "borrado {e.params["id"] else ""}"
        "GET /archivos/*resto" => "archivo {e.params["resto"] else ""}"
        else => http.status_text(e.status)
    }
    let cabeceras: [string: string] = if e.status == 405 { ["allow": e.allow] } else { [:] }
    respond(r.id, e.status, cabeceras, cuerpo)
}

init {
    http_listen(8080)
    start api
}
```

`examples/web_service/notas.duna` atiende así todas sus rutas.

**Cliente.** `http_get(url)`, `http_post(url, tipo, cuerpo)` y
`http_request(método, url, cabeceras, cuerpo)` devuelven `!HttpResponse { status: int,
headers: [string: string], body: string }`:

- El error es de red, de URL o de protocolo; un 404 no es un error: queda en
  `status`.
- Entiende `content-length`, `chunked` y el fin por cierre. Sigue hasta 5
  redirecciones en `GET` y `HEAD` (y la 303, que pasa a `GET`).
- Con `https://`, usa la TLS de `connect_tls`: verifica el
  certificado y el nombre (con `SSL_CERT_FILE` se usa otro certificado, como en las
  pruebas).
- Espera la respuesta hasta 30 segundos; `DUNA_HTTP_TIMEOUT` (en segundos) cambia
  el plazo.
- Es bloqueante, como `connect` y `exec`: el proceso corre solo y la oleada espera.
  Va mejor en un [proceso de fondo](#procesos-de-fondo), donde se permite y no frena
  nada (`tests/http_cliente.duna`).

```
process consultar
    on changed(Pedido)
    read Pedido
    write Respuesta
    background
= {
    let r = try http_get("https://example.com/api?q={http.url_encode(Pedido)}")
    if r.status != 200 { error("la API respondió {r.status}") }
    r.body
}
```

**Un servicio completo:** `examples/web_service/` es un servicio de notas con rutas
que responde JSON (`use json`) y guarda en una arena. Las rutas son una `fn` pura
(`notas.atender`: de las notas y la petición, a la respuesta y las notas nuevas),
probada con `dunac test` sin abrir puertos. El servidor solo la conecta a `Request`
y a la arena, y al apagarse la guarda con `unload ... to`. Trae un cliente que lo
consulta desde un proceso de fondo.

## Memoria

Cada arena reserva memoria avanzando un puntero y la libera completa al
descargarse (`unload`) o recargarse (`load`). Los valores intermedios (tuberías,
`let`, resultados de `fn`) van a la arena temporal de cada hilo, que se vacía
después de cada proceso. Los resultados que se guardan en un dato van a la arena
de ese dato.

Cada dato de tipo slice tiene dos buffers en su arena: el **publicado** y uno **de
trabajo**. Si un proceso asigna el dato una sola vez desde una tubería
(`Xs = Ys |> map(...)`), la tubería escribe directamente en el buffer de trabajo, y
publicar es intercambiar los dos buffers, sin copiar. En los demás casos, el valor
se copia al buffer de trabajo al publicar. El buffer publicado nunca se modifica en
su lugar, así que si el proceso falla queda intacto. Cuando un buffer necesita más
espacio:

- su capacidad se **duplica**, así que lo que queda abandonado en la arena suma
  menos que el bloque actual;
- si el bloque es lo último que se reservó en la arena, **crece en su lugar**,
  sin copiar ni abandonar nada;
- si el slice se achica, conserva su capacidad y la reutiliza.

Así, la memoria de una arena queda acotada a un múltiplo pequeño del tamaño máximo
de sus datos, aunque un proceso con `tick` corra durante horas. Con
`DUNA_MEMORY=1`, el programa informa al terminar cuánta memoria usó y reservó
cada arena. `make test` incluye pruebas con límites (`tests/memoria/`).

| `tests/memoria/`   | sin duplicar | un buffer | dos buffers (actual) |
|--------------------|-------------:|----------:|---------------------:|
| `crece.duna`       | 512 MiB      | 8 MiB     | 32 MiB               |
| `intercalados.duna`| 1022 MiB     | 30 MiB    | 30 MiB               |

Los datos que contienen strings (un `string`, un struct con strings o un
`[]string`) tienen además un buffer de texto doble: al publicar, los bytes de sus
strings se copian al de trabajo y se intercambian. Así la memoria queda acotada
aunque el texto cambie en cada tick (`tests/memoria/textos.duna`: 64 KiB después
de 2000 vueltas).

Con dos buffers que se alternan, solo uno puede crecer en su lugar, por eso
`crece.duna` reserva más que con un solo buffer. A cambio, publicar no copia y un
fallo nunca deja un dato a medias.

**Agregar al final** (`Filas = Filas + [Line]`, o un proceso `update Filas` cuyo
cuerpo es `Filas + [...]`) no copia el slice: si el buffer publicado tiene lugar,
los elementos nuevos se escriben después de su final, donde nadie los ve, y
publicar solo cambia el largo (y, con strings, copia solo los bytes de los textos
nuevos). Si el proceso falla, el largo publicado no cambió y el dato queda igual.
Cuando no hay lugar, se copia una vez a un buffer del doble de capacidad, así que
cada elemento cuesta lo mismo en promedio. Juntar 80 000 líneas de la entrada pasó
de 67 s a 0,05 s; un millón tarda 0,6 s.

## Lo que revisa el compilador

- Un proceso solo lee lo que declara en `read`/`update` (o en su trigger), y
  solo escribe lo que declara en `write`/`update`. `write` es solo escritura.
- Las `fn` son puras: no leen ni escriben datos, ni usan `print`, `exit`, `load`...
- **Recursión de cola garantizada:** si una `fn` se llama a sí misma como último
  paso (el valor de la función, o de una rama de un `if` que es ese valor), la
  llamada se convierte en un salto: no usa pila, aun con `-O0`. Así se escriben
  los bucles: `fn suma(n: int, acc: int) int = if n == 0 { acc } else { suma(n - 1, acc + n) }`.
  Un bucle así tampoco acumula memoria: si sus parámetros son números, textos,
  structs de números o slices de eso, cada vuelta libera la memoria temporal que
  reservó y conserva solo los argumentos de la siguiente (una simulación de
  500 000 pasos usa lo mismo que con uno).
- **Valores iniciales y arranque:** todo dato lleva valor inicial. `init` no puede
  usar un dato antes del `load` de su arena (una carga dentro de un `if` solo
  cuenta dentro de ese `if`), y es un error que un proceso use una arena que
  nunca se carga.
- **Errores:** todo `!T` se maneja con `try`, `else` o `match` (`ok(v)` / `error(e)`); `try` solo en funciones que
  devuelven `!T` (o en procesos); `!T` puede ser parámetro de una `fn`, pero no se guarda en datos ni variables.
- `var` solo dentro de procesos; `let` no se reasigna.
- **Ciclos:** si los procesos forman un ciclo de dependencias, es un error (salvo
  con `unsafe process`), y el mensaje indica qué dato causa cada paso del ciclo.
- Structs: campos inexistentes (con sugerencia), cantidad de campos al construir,
  operadores con tipos incompatibles, structs que se contienen a sí mismos.
- Orden de ejecución: si `a` escribe un dato que `b` lee, `a` corre antes.
- Avisos: datos declarados y no usados, procesos que nunca se inician, valores
  descartados, `update` que podría ser `write`.
- Sugerencias para nombres mal escritos (`¿quisiste decir 'Contador'?`).
- En ejecución: índice fuera de rango, división entre cero y `min`/`max` de un
  flujo vacío hacen fallar el proceso, con un mensaje que indica la línea y el
  proceso (ver "Fallos y supervisor").

## Respuestas a las preguntas abiertas

| Pregunta | Decisión |
|---|---|
| Escritores múltiples | Permitidos, en orden fijo (el de declaración); nunca en paralelo entre sí. Con `changed` se ve el último valor; con `each`, todos. |
| Activaciones solapadas | Se fusionan por defecto (`changed`); `each` encola los valores. |
| Lectura durante escritura | Publicación atómica al terminar cada proceso. |
| Fallos | Errores como valores (`!T`, `try`, `else`, `match`) e `init` como supervisor (`stop` por defecto). |
| Memoria en fn | Arena implícita: los resultados van a la arena del dato que los guarda; los intermedios, a la arena temporal. |
| Mutabilidad | Inmutable por defecto (`let`); `var` solo dentro de procesos. |
| Orden de arranque | Valores iniciales obligatorios. Al cargar una arena, sus datos cuentan como publicados (despiertan a `changed` y a `each`). El compilador verifica el orden de `load` en `init`. |
| Determinismo | Orden topológico fijo por niveles (el orden de declaración desempata). Los procesos paralelos de un nivel no comparten datos escritos y su salida se imprime en orden: el resultado es el mismo con 1 o con N hilos. |
| Auto-activación | Un proceso no se reactiva por sus propias escrituras (`update X` con `on changed(X)` no hace un bucle infinito). |
| Fin del programa | Cuando no queda nada pendiente ni ticks activos, o con `exit()`. |

## Benchmark: 3 millones de cubos

`bench/cubos.duna` simula la caída de cubos que entran de a 10 000 por cuadro
hasta llegar a 3 millones: gravedad, choque con el plano `y = 0`, restitución 0.5,
rozamiento al tocar el suelo y reposo cuando el rebote es pequeño (sin rotación
ni choques entre cubos). Paso fijo de 1/60 s; los cuadros corren sin esperar y los
FPS son cuadros simulados por segundo de reloj, sin dibujar.

```sh
dunac run bench/cubos.duna             # DUNA_THREADS=1 para un solo hilo
```

En un i7-1165G7 (4 núcleos, 8 hilos), con 3 millones de cubos:

| | 1 hilo | 2 hilos | 8 hilos |
|---|---|---|---|
| `float` (48 bytes por cubo) | 88 FPS | 133 FPS | 123 FPS |
| `f32` (24 bytes por cubo)   | 119 FPS | 216 FPS | 243 FPS |

Desde 2 hilos el límite es la memoria: cada cuadro lee y escribe todos los cubos
(288 MB con `float`, unos 38 GB/s a 133 FPS), por eso `f32` casi duplica. Con
`-march=native` da lo mismo (±5 %): ya con un hilo se mueven unos 27 GB/s.

## Pruebas: dunac test

```
fn doble(x: int) int = x * 2

test "doble" {
    assert(doble(21) == 42)
    assert(doble(-1) < 0, "negativos")       // con un mensaje
}
```

- **`test "nombre" { ... }`** es una declaración, en cualquier archivo, también en
  un módulo. El cuerpo es como el de `init` (`let`, llamadas a `fn`, `print`,
  archivos, `Now`, `Env`), pero sin `load` ni `start`: un test prueba las `fn` y los
  valores; los procesos se prueban con un programa y su salida esperada.
- **`assert(cond)`** y **`assert(cond, "mensaje")`** solo existen dentro de un test.
  Si falla, el test termina y el informe muestra la línea, la condición como está
  escrita, el mensaje y, si es una comparación (`==`, `!=`, `<`, `<=`, `>`, `>=`),
  los dos valores: `assert(1 + 1 == 3): esperaba 3, fue 2`. Para mostrarlos se
  vuelven a calcular los dos lados (solo cuando falla).
- **`dunac test archivo.duna`** compila los tests una vez y corre cada uno en su
  propio proceso, varios a la vez: un fallo en ejecución (un índice fuera de rango)
  hace fallar solo ese test. El informe dice `ok` o `FALLA` con el tiempo y, de los
  que fallan, lo que escribieron. El código de salida es 1 si alguno falló o un
  archivo no compiló.
- **`dunac test carpeta`** (por omisión, la actual) busca en ella y en sus
  subcarpetas los `*_test.duna` y los `.duna` con bloques `test` (sin entrar en
  `vendor/`, `build/` ni carpetas ocultas). Un `*_test.duna` no necesita `init`.
- Opciones: `--filter texto` (o `--filtro`) corre solo los tests cuyo nombre lo
  contiene; `-j N` limita los procesos a la vez (por omisión, los núcleos);
  `--json` da una lista de `{file, name, ok, ms, output}` para un editor.
- `dunac run`, `build` y `jit` no generan los tests (sí los revisa `check`), y los
  tests de un módulo que se usa con `use` no se compilan en el programa.

## Herramientas

- `dunac build -g` agrega información de depuración DWARF: cada `fn`, proceso e
  `init` es un subprograma, y cada instrucción lleva su línea y columna en el
  archivo `.duna`, así que un depurador o `llvm-symbolizer` muestran las líneas
  del programa.
- `dunac fmt programa.duna` muestra el código formateado; con `-w` reescribe el
  archivo. Ajusta la sangría (4 espacios por bloque, corchete abierto o línea que
  continúa la anterior; si una línea deja abiertos varios, como `map(x => {`, su
  contenido va un solo nivel adentro y el `})` cierra en la columna de esa línea), quita los espacios del final y deja como mucho una línea
  en blanco seguida. No cambia nada dentro de las líneas.
- El parser se recupera de los errores de sintaxis: descarta la instrucción o la
  declaración con el error y sigue, así se ven varios errores de una vez.
- `dunac lsp` es un servidor LSP por stdin/stdout: al abrir o cambiar un archivo
  publica sus errores y avisos (con el mismo análisis que `dunac check`, módulos
  incluidos), y formatea el documento como `dunac fmt`. En Neovim, por ejemplo:
  `vim.lsp.start({ name = "dunac", cmd = { "dunac", "lsp" } })` en un autocmd de
  `FileType duna`.
- Resaltado de sintaxis: `editors/vim` (copiarlo a `~/.vim/`), `editors/vscode`
  (una gramática TextMate, que también sirve para otros editores) y `editors/kate`.
- **Kate** (y KWrite, KDevelop): `editors/kate/duna.xml` es el resaltado; se copia a
  `~/.local/share/org.kde.syntax-highlighting/syntax/`. El LSP se agrega con
  `editors/kate/lspclient.json`: su contenido va en Configuración › Complementos ›
  Cliente LSP › Configuración del servidor de usuario (o en
  `~/.config/kate/lspclient/settings.json`, si ese archivo no existe). Al abrir el
  primer `.duna`, Kate pregunta si deja correr `dunac lsp`.

## Dialecto MLIR

`mlir/` define el dialecto `duna` (con ODS, `mlir/DunaOps.td`): el tipo
`!duna.stream<T>` y las operaciones `duna.range`, `duna.map`, `duna.filter`,
`duna.sum`, `duna.count`, `duna.fold` y `duna.yield`. `make mlir` compila `mlir/duna-opt`
(todo MLIR más dos pases propios) y prueba el camino completo:

- `--duna-fuse` funde `map` consecutivos en uno (una sola pasada por elemento).
- `--duna-lower` baja `sum`/`count` de una tubería a `scf.parallel` con reducción;
  los `filter` quedan como `scf.if` dentro del cuerpo, así que cada elemento se
  calcula solo y el bucle se puede repartir entre hilos (`--convert-scf-to-openmp`)
  o volver secuencial (`--convert-scf-to-cf`). `fold` baja a `scf.for` con el
  acumulador como `iter_args`: su función no tiene por qué ser asociativa, así que
  va en orden (dentro de un `map` paralelo, cada elemento hace su propio `fold`).

`dunac mlir programa.duna` emite en el dialecto las `fn` numéricas (tuberías sobre
`range` con `sum`, `count` y `fold`, aritmética, `if`, `let`, `min`/`max` con la
misma semántica que `dunac run` y llamadas); las demás quedan como un comentario
que dice por qué, en el idioma de los mensajes. `tests/mlir.sh` compila `tests/mlir/*.duna` por este camino, en
secuencial y con OpenMP, y compara con `dunac run`. El compilador principal sigue
generando LLVM IR directamente; el dialecto cubre por ahora las tuberías puras.

### Seguro y experimental

Lo de arriba es el camino **seguro**: da siempre lo mismo que `dunac run` y es lo
único que `dunac mlir` emite por omisión. Lo **experimental** solo sale con
`dunac mlir --experimental`; esas `fn` llevan el atributo `duna.experimental`, y sin
la flag quedan como un comentario que dice que son experimentales y cómo activarlas.
Sus pruebas están en `tests/mlir/experimental/` (`make mlir` corre las dos partes).

| Experimental | Qué hace | Por qué es experimental |
|---|---|---|
| `min`/`max` de una tubería (`duna.min`, `duna.max`) | En enteros, `scf.parallel` con dos reducciones: el extremo (con `cmpi` + `select`, que OpenMP reconoce) y una cuenta. En float, `scf.for` en orden con `minnumf`/`maxnumf` y NaN como neutro. Un flujo vacío llama a `duna_panic_empty(línea, "min")`. | El código generado depende de `duna_panic_empty` del runtime (las pruebas la imitan en `panico.h`), y en float no se reparte entre hilos: la reducción de OpenMP no salta los NaN como `minnum`. Con `-0.0` y `0.0`, el signo del cero que gana puede depender del orden. |
| Tuberías sobre slices de números (`duna.from`) y `len(xs)` | El slice llega como `!llvm.struct<(ptr, i64)>`, la misma firma `{ ptr, i64 }` que usa codegen; `duna.from` baja a `getelementptr` + `load` dentro del bucle (también el paralelo). Sirve para `[]int`, `[]float`, `[]i32`, `[]f32` y `[]u8`, con `map`, `filter`, `sum`, `count`, `fold`, `min` y `max`. | Lee memoria que llega de afuera: depende de que quien llama pase un puntero y un largo correctos (las pruebas lo hacen desde C con un struct por valor, que en x86-64 y aarch64 coincide con `{ ptr, i64 }`). Una `fn` que devuelve un slice queda fuera. |
| Structs y tuplas de números | `Vec2 { x: float, y: float }` o `(int, int)` van por valor como `!llvm.struct<(f64, f64)>`, el mismo agregado que en codegen: como parámetro, resultado, campo (`llvm.extractvalue`), construcción (`llvm.insertvalue`, con nombres; los campos que faltan quedan en cero) y acumulador de `fold`. | Fuera de Duna, pasar un agregado de LLVM por valor no siempre coincide con el ABI de C: `{ double, double }` y `{ double, int64_t }` sí (las pruebas los usan), pero `{ i32, i32 }`, por ejemplo, C lo junta en un registro. Sin enums, diccionarios, structs anidados ni campos que no sean números. |
| `fold` en paralelo | Sin sintaxis nueva: un `fold` de enteros con la forma `(acc, x) => acc ⊕ g(x)` (o `g(x) ⊕ acc`), con `⊕` en `+`, `*`, `min` o `max` y `g` sin `acc`, se marca `{parallel}`. `--duna-lower` lo vuelve a comprobar en el MLIR (`acc` usado una sola vez, como operando de la última operación) y lo baja a `scf.parallel`: cada elemento da `g(x)`, se reducen con `⊕` desde su neutro y al final se combina con el valor inicial. Si no se cumple, va en orden. | Que el resultado no cambie depende de que `⊕` sea asociativo y conmutativo: en enteros lo es, también al desbordar (Duna no controla el desborde), pero en float no, así que esos `fold` siguen en orden. Que un `fold` vaya en paralelo lo decide un reconocimiento de la forma, no algo que el programador declara. |

Lo que todavía no existe, ni siquiera como experimental: devolver slices, structs
anidados o con texto, y `fold` en paralelo con otras formas (por ejemplo, en float).

## Cómo está hecho

```
src/lexer.cpp     tokens; saltos de línea significativos, como en Go
src/parser.cpp    descenso recursivo → AST (src/ast.h)
src/sema*.cpp     nombres, tipos, structs, errores (!T), permisos read/write, arranque, niveles y
                  ciclos: sema.cpp (tipos, genéricos, diccionarios), sema_expr.cpp,
                  sema_builtin.cpp y sema_decl.cpp (instrucciones y declaraciones), con la
                  clase en sema_interno.h
src/codegen*.cpp  AST → LLVM IR (texto): codegen.cpp (datos, instrucciones, declaraciones),
                  codegen_expr.cpp, codegen_tuberias.cpp (fusión de tuberías y paralelismo)
                  y codegen_builtin.cpp, con la clase en codegen_interno.h
src/frontend.cpp  de un archivo a un programa revisado: módulos, paquetes y biblioteca
src/main.cpp      LLVM como biblioteca: verifica, optimiza (-O2), emite .o y enlaza
src/mlir.cpp      dunac mlir: fn numéricas → dialecto duna (mlir/: ODS, pases, duna-opt)
src/fmt.cpp       dunac fmt: sangría y espacios
src/lsp.cpp       dunac lsp: diagnósticos y formato por JSON-RPC
src/jit.cpp       dunac jit: compila en memoria con ORC (el JIT de LLVM) y corre el
                  programa con el runtime que va dentro de dunac
src/vivo.cpp      dunac run --live: vigila los archivos, recompila y relanza
src/sistema.cpp   lo que cambia entre sistemas: procesos, rutas y argumentos
src/idioma.cpp    el idioma de los mensajes: M("texto en español") da su traducción de
                  src/mensajes_en.inc si el idioma es inglés (el runtime, igual, con
                  runtime/mensajes_en.inc)
runtime/duna_rt.c arenas, planificador por niveles con pool de hilos, ticks, colas de each,
                  fallos (setjmp/longjmp) y supervisor, print y recarga en caliente. Es una
                  sola unidad de compilación que incluye sus partes: entrada.inc, red.inc
                  (con http.inc y binario.inc), sonido.inc, archivos.inc, guardado.inc,
                  textos.inc y colecciones.inc (diccionarios y ordenar)
runtime/ventana.c la ventana: carga SDL3 al abrirla y publica Frame, Keys y Mouse
runtime/sandstorm.c la GPU con OpenGL 3.3: sube Gpu y dibuja Passes, Drawing (y Screen encima)
web/              la página de Duna, con el playground
```

**La página.** <https://xace-subnormal.github.io/duna-lang/> corre Duna en el navegador,
sin servidor: `web/compilar.sh` compila a WebAssembly el frontend (`dunac.wasm`, sin
LLVM) y el runtime de siempre (`duna_rt.wasm`), y `web/sitio/ir2wasm.js` traduce el LLVM
IR que da el frontend a un módulo de WebAssembly. `web/wasm/sdl_web.c` hace de SDL3, y
`web/sitio/gl.js` lleva OpenGL a WebGL 2, así que `ventana.c` y `sandstorm.c` son los
mismos. El programa corre en un solo hilo y en vez de dormir en `poll` le devuelve el
control a la página. Con «En vivo», editar un programa en marcha lo recarga como
`dunac run --live`: guarda sus arenas y las toma el código nuevo. No andan `extern fn`, `exec`, `--` con argumentos ni la red. Si el
codegen empieza a usar una instrucción nueva de LLVM, hay que enseñársela a `ir2wasm.js`.

```sh
WASI_SDK=~/wasi-sdk web/compilar.sh            # arma build/web/sitio (con el wasi-sdk 34)
node web/probar.mjs                            # programas de la suite, sin navegador
CHROMIUM=chromium node web/navegador.mjs       # la página, en un Chromium sin ventana
```

`.github/workflows/pagina.yml` hace lo mismo en cada cambio y publica la de `main`.

**`dunac jit`.** `dunac run` escribe un ejecutable y lo lanza; `dunac jit` compila
el programa en memoria y lo corre dentro del mismo `dunac`, que lleva el runtime
compilado adentro. Es el primer paso para un Duna en Android como app propia
(Android no deja ejecutar archivos que la app crea, pero sí código compilado en
memoria). Cómo encaja: el runtime se compila otra vez con `-DDUNA_JIT`, y en vez de
enlazarse con las tablas del programa las busca en el JIT a través de punteros
(`runtime/programa_jit.h`); el Makefile genera una tabla con la dirección de cada
función `duna_*` del runtime, que el JIT ofrece al código del programa. Al salir no
corren los destructores de las bibliotecas (`runtime/salida_jit.h`): un driver de
OpenGL puede cargar otro LLVM, y con musl los dos se pisan. `make test` corre los
ejemplos y los programas de prueba también por el JIT. Sin `--live`, `--tsan` ni
`--target`.

Cada dato es una variable global; cada proceso es una función
`void proc.X()`; cada struct es un tipo con nombre de LLVM. El compilador genera
tablas (procesos ordenados por nivel, qué procesos despierta cada dato, qué arenas
necesita cada proceso y cuáles deben correr solos) que el runtime recorre. Las arenas reservan memoria avanzando un puntero y se liberan de una vez.

## Distribuir un programa

`dunac dist juego.duna` arma una carpeta que se puede copiar a otra computadora (o
comprimir y publicar), y que anda sin instalar Duna:

```
forest-linux/
  forest            el ejecutable (forest.exe en Windows)
  libSDL3.so.0      SDL3, si el programa abre una ventana, suena o lee mandos (SDL3.dll en Windows)
  personaje.glb     los archivos del juego, de [dist] files
  musica.qoa
  LICENSES/         duna.txt (el runtime y la biblioteca estándar, Apache-2.0) y SDL3.txt (zlib)
```

Los archivos del juego se declaran en el `duna.toml` que está junto al programa,
separados por espacios; una carpeta va entera. Se copian con la misma ruta que
tienen respecto del `.duna`, así que el programa los encuentra con
[`program_path`](#archivos-propios) tanto con `dunac run` como ya distribuido:

```toml
[package]
name = "forest"            # el nombre del ejecutable y de la carpeta (si no, el del .duna)

[dist]
files = "personaje.glb musica.qoa modelos"
exclude = ".gitkeep *_test.duna modelos/bocetos"   # lo que no va
```

- `exclude` (opcional) saca archivos y carpetas de lo que nombra `files`. Son patrones
  separados por espacios: `*` es cualquier texto y `?`, un carácter (ninguno pasa de una
  `/`). Sin `/` se comparan con el nombre, en cualquier carpeta; con `/`, con la ruta
  entera desde la carpeta del programa. Si uno no coincide con nada, `dunac dist` avisa.

- La carpeta es `<nombre>-linux` (o `-windows`), o la de `-o`. Si ya existe, se
  rehace solo si la armó `dunac dist`; si no, falla, para no borrar nada ajeno.
- Con `--target=x86_64-w64-windows-gnu` (y `DUNA_CC`, `DUNA_RT`, como en `make
  windows`) arma la de Windows desde Linux.
- SDL3 se copia de la del sistema (en Linux, la que carga `libSDL3.so.0`; en Windows,
  la `SDL3.dll` junto a `dunac.exe` o en el `PATH`), o de `DUNA_SDL3=ruta`. El
  ejecutable la busca primero en su carpeta. OpenGL es el del sistema de quien juega.
  La SDL3 de algunas distribuciones (Void, por ejemplo) necesita a su vez X11, Wayland,
  PulseAudio y otras (`ldd libSDL3.so.0` las muestra): si a quien juega le falta alguna,
  el programa dice cuál. La que se compila de su código fuente carga solo las que haya.
- Las bibliotecas de C de los paquetes (`libs`) no se copian: avisa que quien juegue
  debe tenerlas instaladas.
- Igual que `dunac build`, necesita el compilador de C para enlazar (`cc`; en Windows,
  el `gcc` de MSYS2).
- En Linux, el ejecutable usa la biblioteca de C del sistema donde se armó: uno
  armado con musl (Alpine, Void musl) no anda en una distribución con glibc, y uno
  armado con un glibc nuevo puede no andar con uno viejo. Para que ande en la mayoría:
  `dunac dist --glibc juego.duna`.

**`--glibc`** arma, desde cualquier Linux x86-64 (también con musl), un ejecutable para
las distribuciones con glibc 2.31 o más nueva: Debian 11, Ubuntu 20.04, Fedora, Arch,
SteamOS... Se prepara una sola vez, en la carpeta de Duna, con `make glibc`, que baja a
`build/glibc` (unos 30 MB; no instala nada en el sistema) la glibc de Debian 11 para
enlazar, compila el runtime con ella y toma la SDL3 que publica LWJGL. Esa SDL3 no
necesita X11, Wayland ni PulseAudio instalados: usa los que haya. Un `make install`
posterior lo instala también. No sirve para programas que usan bibliotecas de C (`-l`, o
paquetes con `libs`).

`tests/run.sh` arma `tests/dist/leer.duna`, mueve la carpeta y lo corre desde otra
(con `--glibc`, en el entorno de `tests/glibc`, si está preparado);
con pantalla, hace lo mismo con `examples/forest` y su demo. `tests/windows.sh` lo
prueba con wine, y el CI, en Windows de verdad.

## Plataformas

En Linux, macOS y los BSD, Duna usa solo POSIX (hilos, `poll`, `termios`, sockets)
y LLVM, que genera código para el sistema donde corre `dunac`. La ventana usa
SDL3, que el runtime carga recién al abrirla, y en modo GPU, OpenGL 3.3 a través de
SDL3. Lo que cambia según el sistema está resuelto
en el código:

- La carpeta de `dunac` (para encontrar `duna_rt.o` y `lib/`): `/proc/self/exe` en
  Linux, `_NSGetExecutablePath` en macOS, `sysctl` en FreeBSD, `/proc/curproc` en
  NetBSD y, si nada de eso existe, la ruta con que se lo llamó.
- Escribir a un cliente que se desconectó no debe matar el programa: `MSG_NOSIGNAL`
  en Linux y los BSD, `SO_NOSIGPIPE` en macOS y, si no hay ninguno, `SIGPIPE`
  ignorada.

Probado en Linux x86-64 con musl y con glibc, más la variante del runtime sin
`MSG_NOSIGNAL` (la de macOS). En macOS y FreeBSD no está probado de verdad: el
código está, pero falta correr ahí `make test` (que necesita `timeout`, de
coreutils).

**Android**, con dos apps: un **ejecutor**, que corre archivos `.duna` (`dunac jit`)
con ventanas, gráficos con OpenGL ES y pantalla táctil, y un **IDE**, para editar
proyectos y correr sus programas. Probadas en un teléfono: ver
[android/README.md](android/README.md).

También con Termux (clang y LLVM de sus paquetes): ver [docs/termux.md](docs/termux.md).
Funciona lo de consola; las ventanas y la GPU no. El runtime evita `aligned_alloc`
(Termux compila para Android 7, y llegó en Android 9) y el Makefile usa la
biblioteca compartida de LLVM si no están las estáticas. Sin probar en un teléfono.

**Windows** (10 y 11, 64 bits) se compila con MSYS2 UCRT64: ver [docs/windows.md](docs/windows.md).
Lo propio de Windows está en `src/sistema.cpp` (procesos, rutas y argumentos en
UTF-8) y en bloques `#ifdef _WIN32` del runtime: winpthreads para los hilos,
Winsock y `WSAPoll` para la red, y la API de consola para la entrada, que lee un
hilo aparte y pasa por un par de sockets locales para que el bucle espere todo
junto. Un fallo vuelve con `__builtin_longjmp`, porque el `longjmp` de MinGW
desenrolla la pila con SEH. Los `.exe` se enlazan estáticos y con pila de 8 MiB.

`make windows` lo prueba desde Linux: `dunac --target=x86_64-w64-windows-gnu`
genera ejecutables de Windows, que se enlazan con MinGW-w64 y se corren con wine
(ejemplos, `tests/programas`, `tests/ejecucion` y el tutorial). Falta probar en un
Windows real la consola interactiva (`Key` y `Line` escritas a mano) y
`dunac.exe` mismo.
