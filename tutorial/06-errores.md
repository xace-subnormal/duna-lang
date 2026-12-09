# 6. Errores como valores

Algunas operaciones pueden fallar: convertir `"abc"` en número, sacar la raíz de
un negativo, leer un archivo mal escrito. En Duna, una función que puede fallar
lo dice en su tipo, y el compilador no te deja olvidar el caso de error.

## !T: un valor o un error

El tipo `!T` significa «un `T`, o un error». Una función que devuelve `!T` falla
con `error("mensaje")`:

```duna
fn raiz(x: float) !float =
    if x < 0.0 { error("no hay raíz de {x}") } else { sqrt(x) }

init {
    print(raiz(9.0) else 0.0, raiz(-4.0) else 0.0)
}
```

```salida
3.0 0.0
```

## else: un valor alternativo

`expresión else alternativa` usa la alternativa si la expresión falla. Las
funciones que leen números de un texto, `int(s)` y `float(s)`, devuelven `!int`
y `!float`, porque el texto puede no ser un número:

```duna
init {
    print(int("42") else -1, int("cuarenta") else -1, float("2.5") else 0.0)
}
```

```salida
42 -1 2.5
```

## No se puede ignorar un error

Un `!T` no se puede usar como si fuera un `T`: hay que decidir qué hacer si
falla.

```duna-error
// espera: 'int' puede devolver un error (!int) y hay que manejarlo
init {
    let n = int("42")
    print(n + 1)
}
```

Tampoco se puede guardar un `!T` en una variable o en un dato. Así, un error no
puede quedar escondido en el estado del programa, esperando a que alguien lo
encuentre.

## try: pasar el error hacia arriba

Dentro de una función que devuelve `!T`, `try` dice «si esto falla, falla yo
también con el mismo error». Sirve para encadenar pasos que pueden fallar:

```duna
type Producto { nombre: string, precio: float, stock: int }

// "café;3.5;10" → Producto. Falla si falta un campo o un número no es válido.
fn leer(linea: string) !Producto = {
    let campos = split(linea, ";")
    if len(campos) != 3 { error("se esperaban 3 campos en \"{linea}\"") }
    Producto(campos[0], try float(campos[1]), try int(campos[2]))
}

init {
    let lineas = ["café;3.5;10", "té;dos;5", "azúcar;1.25"]
    let vacio = Producto("?", 0.0, 0)
    print(lineas |> map(l => leer(l) else vacio))
}
```

```salida
[Producto(nombre: "café", precio: 3.5, stock: 10), Producto(nombre: "?", precio: 0.0, stock: 0), Producto(nombre: "?", precio: 0.0, stock: 0)]
```

`if ... { error(...) }` sin `else` termina la función con ese error si la
condición se cumple; si no, sigue con la línea siguiente.

## match: el valor o el error

A veces no basta con un valor alternativo: quieres hacer una cosa si salió bien
y otra si falló, y saber por qué falló. `match` sobre un `!T` tiene dos casos:
`ok(v)`, con el valor, y `error(e)`, con el mensaje del error (un `string`):

```duna
fn describir(texto: string) string = match int(texto) {
    ok(n) => "el doble es {n * 2}"
    error(e) => "no sirve: {e}"
}

init {
    print(describir("21"))
    print(describir("veinte"))
}
```

```salida
el doble es 42
no sirve: "veinte" no es un número entero
```

Hay que poner los dos casos (o `else`). Con `_`, o sin paréntesis, el valor se
ignora: `match int(s) { ok(_) => true, error => false }`.

## Cuando nadie maneja el error

Si usas `try` en `init` y la operación falla, el programa termina con el
mensaje del error y el código de salida 101:

```duna
fn raiz(x: float) !float =
    if x < 0.0 { error("no hay raíz de {x}") } else { sqrt(x) }

init {
    print(try raiz(-1.0))
}
```

```salida

error en tiempo de ejecución: línea 2: no hay raíz de -1.0
```

En un proceso, en cambio, un error hace fallar solo esa activación del proceso,
y el programa decide qué hacer: lo verás en el capítulo 10.

## Diccionarios: buscar algo que quizá no está

Un **diccionario** asocia claves con valores, como un inventario: a cada
producto, su cantidad. Su tipo se escribe `[string: int]` (claves `string`,
valores `int`), y un diccionario se escribe con pares `clave: valor` entre
corchetes:

```duna
init {
    let stock = ["pan": 3, "leche": 2, "arroz": 5]
    print(stock, len(stock))
    print(stock["pan"] else 0, stock["sal"] else 0)
    print(contains(stock, "leche"), contains(stock, "sal"))
}
```

```salida
["arroz": 5, "leche": 2, "pan": 3] 3
3 0
true false
```

Buscar una clave puede fallar: quizá no está. Por eso `stock["pan"]` no es un
`int` sino un `!int`, y se maneja como cualquier error de este capítulo, con
`else` o con `try`. Si solo quieres saber si está, usa `contains`.

Fíjate en que el diccionario se imprimió con las claves **ordenadas**, no en el
orden en que las escribiste. Siempre es así: los números van de menor a mayor y
los textos en orden alfabético. Gracias a eso, un programa que imprime o recorre
un diccionario hace lo mismo cada vez que corre.

Como los structs, un diccionario no se modifica: `with` arma una copia con
algunas claves cambiadas o agregadas, y `remove` una copia sin una clave.
`keys` y `values` dan sus claves y sus valores como slices. Y al recorrerlo con
una tubería, cada elemento es una **entrada** con dos campos, `key` y `value`:

```duna
init {
    let stock = ["pan": 3, "leche": 2]
    let nuevo = stock with ["pan": 4, "sal": 1]
    print(nuevo, remove(nuevo, "leche"))
    print(keys(nuevo), values(nuevo) |> sum)
    print(nuevo |> filter(e => e.value > 1) |> map(e => "{e.key}: {e.value}"))
}
```

```salida
["leche": 2, "pan": 4, "sal": 1] ["pan": 4, "sal": 1]
["leche", "pan", "sal"] 7
["leche: 2", "pan: 4"]
```

Un diccionario vacío se escribe `[:]`, y como `[]`, toma su tipo del contexto
(`fold([:], (m, p) => m with [p: 1])` arma un `[string: int]` si `p` es un
`string`); si nada lo dice, hay que anotarlo: `let m: [string: int] = [:]`. Las claves
pueden ser `int` o `string`; los valores, de cualquier tipo, incluso structs.

## Ejercicios

1. Escribe `fn dividir(a: int, b: int) !int` que falle con un mensaje claro si
   `b` es 0. Muestra `dividir(10, 2)` y `dividir(1, 0)`, usando `else` para el
   segundo.
   ([solución](soluciones/06-dividir.duna))
2. Dado el texto `"10, 20, x, 40, , 60"`, suma los números válidos e ignora los
   que no lo son (pista: `split`, `trim` e `int(...) else 0`). Muestra también
   cuántos no se pudieron leer.
   ([solución](soluciones/06-sumar-texto.duna))
3. Cuenta cuántas veces aparece cada palabra de un texto, en un
   `[string: int]`, y muestra la que más se repite (pista: `fold` acepta un
   diccionario como valor inicial, y `m[p] else 0` da 0 para una palabra nueva).
   ([solución](soluciones/06-palabras.duna))

Siguiente: [Arenas, datos y procesos](07-arenas-y-procesos.md).
