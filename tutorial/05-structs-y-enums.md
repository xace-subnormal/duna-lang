# 5. Structs y enums

Con `type` defines tus propios tipos. Hay dos clases: los **structs** agrupan
varios valores con nombre, y los **enums** dicen que un valor es una de varias
formas posibles.

## Structs

```duna
type Punto { x: float, y: float }

type Persona {
    nombre: string
    edad:   int
}

init {
    let a = Punto(1.0, 2.0)          // por posición
    let b = Punto(y: 5.0)            // por nombre; lo que falta vale cero
    let ana = Persona("Ana", 30)
    print(a, b, a.x + b.y)
    print(ana.nombre, ana)
}
```

```salida
Punto(x: 1.0, y: 2.0) Punto(x: 0.0, y: 5.0) 6.0
Ana Persona(nombre: "Ana", edad: 30)
```

Los campos se separan con coma o con un salto de línea.

## Los structs no se modifican: se copian con cambios

Como todo valor en Duna, un struct no cambia. Para tener uno parecido con algún
campo distinto, se usa `with`:

```duna
type Persona { nombre: string, edad: int }

init {
    let ana = Persona("Ana", 30)
    let mayor = ana with { edad: ana.edad + 1 }
    print(ana, mayor)
}
```

```salida
Persona(nombre: "Ana", edad: 30) Persona(nombre: "Ana", edad: 31)
```

## Aritmética con structs

Si todos los campos son números del mismo tipo, el struct se puede sumar,
restar, comparar y multiplicar por un número, campo a campo. Es muy cómodo para
vectores:

```duna
type Vec2 { x: float, y: float }

fn largo(v: Vec2) float = sqrt(v.x * v.x + v.y * v.y)

init {
    let pos = Vec2(1.0, 1.0)
    let vel = Vec2(3.0, 4.0)
    print(pos + vel * 2.0, -vel, largo(vel), pos == Vec2(1.0, 1.0))
}
```

```salida
Vec2(x: 7.0, y: 9.0) Vec2(x: -3.0, y: -4.0) 5.0 true
```

## Slices de structs

Los structs pueden ir en slices, y las tuberías trabajan con ellos como con
cualquier valor:

```duna
type Producto { nombre: string, precio: float, stock: int }

init {
    let tienda = [
        Producto("café", 3.5, 10),
        Producto("té", 2.0, 0),
        Producto("azúcar", 1.25, 4),
    ]
    let disponibles = tienda |> filter(p => p.stock > 0) |> map(p => p.nombre)
    let valor = tienda |> map(p => p.precio * float(p.stock)) |> sum
    print(disponibles, valor)
}
```

```salida
["café", "azúcar"] 40.0
```

Un struct también puede tener campos que son otros structs o slices:
`type Equipo { nombre: string, jugadores: []Persona }`.

## Enums

Si las llaves de un `type` no empiezan con `campo:`, es un enum: una lista de
**variantes**, cada una con sus propios datos o sin ninguno.

```duna
type Forma {
    Circulo(r: float)
    Rect(ancho: float, alto: float)
    Punto
}

fn area(f: Forma) float = match f {
    Circulo(r) => 3.14159 * r * r
    Rect(a, b) => a * b
    Punto => 0.0
}

init {
    let formas = [Circulo(1.0), Rect(2.0, 3.0), Punto]
    print(formas)
    print(formas |> map(area))
}
```

```salida
[Circulo(r: 1.0), Rect(ancho: 2.0, alto: 3.0), Punto]
[3.14159, 6.0, 0.0]
```

En cada caso del `match`, los nombres entre paréntesis toman los campos de la
variante: en `Rect(a, b)`, `a` es el ancho y `b` el alto. Un `_` ignora un campo.

El compilador comprueba que el `match` cubra todas las variantes. Si agregas una
forma nueva y te olvidas de un `match`, te lo dice:

```duna-error
// espera: al match le faltan casos de Forma: Punto
type Forma {
    Circulo(r: float)
    Rect(ancho: float, alto: float)
    Punto
}

fn area(f: Forma) float = match f {
    Circulo(r) => 3.14159 * r * r
    Rect(a, b) => a * b
}

init {
    print(area(Punto))
}
```

Esa comprobación es la razón para preferir un enum antes que, por ejemplo, un
string con el nombre de la forma: el compilador encuentra los casos olvidados
por ti.

## Tipos genéricos

Como las funciones del capítulo 4, un struct o un enum puede tener **tipos
genéricos** entre corchetes. `Par[A, B]` es un par de dos cosas de cualquier tipo,
y `Quizas[T]` es «un valor de tipo `T`, o nada»:

```duna
type Par[A, B] { primero: A, segundo: B }
type Quizas[T] { Hay(valor: T), Nada }

fn buscar(nombres: []string, n: string) Quizas[int] = {
    let i = range(len(nombres)) |> filter(k => nombres[k] == n) |> count
    if i > 0 { Hay(i) } else { Nada }
}

fn o_si_no[T](q: Quizas[T], otro: T) T = match q {
    Hay(v) => v,
    Nada => otro
}

init {
    let p = Par("Ana", 30)
    let q: Par[float, bool] = Par(1.5, true)
    print(p, p.segundo + 1, q.primero)
    let nombres = ["Ana", "Luis", "Ana"]
    print(buscar(nombres, "Ana"), buscar(nombres, "Eva"))
    print(o_si_no(buscar(nombres, "Eva"), 0), o_si_no(Hay("sí"), "no"))
}
```

```salida
Par(primero: "Ana", segundo: 30) 31 1.5
Hay(valor: 2) Nada
0 sí
```

- Al crear un valor, los tipos se deducen de los argumentos: `Par("Ana", 30)` es
  un `Par[string, int]`. Si los argumentos no alcanzan, salen del tipo esperado:
  en `let q: Par[float, bool] = Par(1.5, true)`, o del resultado de `buscar`, que
  dice que `Nada` es un `Quizas[int]`.
- Al nombrar el tipo, se escriben sus tipos: `Quizas[int]`, `[]Par[string, int]`.
  Un `Par` a secas no es un tipo completo.
- Una función genérica puede recibirlos, como `o_si_no`, y deduce `T` del
  argumento: con un `Quizas[string]`, `T` es `string`.
- Como con las funciones, cada combinación de tipos es una versión aparte, sin
  costo extra. Un `Par[string, int]` y un `Par[int, string]` son tipos distintos.

## Tuplas

A veces un struct es demasiado: una función quiere devolver dos números y nada
más. Para eso están las **tuplas**: varios valores juntos, entre paréntesis, sin
declarar un tipo. Su tipo se escribe igual, `(int, int)`, y sus elementos se leen
por posición, desde 0:

```duna
fn divmod(a: int, b: int) (int, int) = (a / b, a % b)

fn extremos(xs: []int) (int, int) = fold(xs, (xs[0], xs[0]), (acc, x) => (min(acc.0, x), max(acc.1, x)))

init {
    let t = divmod(17, 5)
    print(t, t.0, t.1)
    let (cociente, resto) = divmod(20, 6)
    print("20 = 6 * {cociente} + {resto}")
    let (menor, _) = extremos([4, 9, 1, 7])
    print(menor, extremos([4, 9, 1, 7]))
    let notas: [](string, int) = [("Ana", 8), ("Luis", 6)]
    print(notas |> map(n => n.0) |> join(", "), (1, "a") == (1, "a"))
}
```

```salida
(3, 2) 3 2
20 = 6 * 3 + 2
1 (1, 9)
Ana, Luis true
```

- `let (a, b) = t` toma todos los elementos de una vez; `_` ignora uno.
- Llevan de 2 a 8 elementos, de cualquier tipo. `(1,)` no es una tupla.
- Son valores como los structs: se comparan con `==`, van en slices y datos, y
  sirven de clave de diccionario si sus elementos son `int` o `string`
  (`[(int, int): string]`, una grilla por coordenadas).
- Cuándo usar cada uno: si los valores tienen nombres que importan (`nombre`,
  `nota`), un struct se lee mejor. La tupla es para lo pasajero: el resultado de
  una función, el acumulador de un `fold`.

## Ejercicios

1. Define `type Alumno { nombre: string, nota: int }` y un slice con cinco
   alumnos. Muestra los nombres de los aprobados (nota 6 o más), el promedio de
   las notas y el alumno con la mejor nota (pista: `fold`).
   ([solución](soluciones/05-alumnos.duna))
2. Define un enum `Moneda` con las variantes `Peso`, `Dolar` y `Euro`, y una
   función que convierta un monto en esa moneda a pesos (inventa las tasas).
   Suma un slice de montos en distintas monedas.
   ([solución](soluciones/05-monedas.duna))

Siguiente: [Errores como valores](06-errores.md).
