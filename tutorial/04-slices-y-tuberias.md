# 4. Slices y tuberías

Un **slice** es una lista de valores del mismo tipo: `[]int`, `[]string`,
`[]float`... Las **tuberías** (`|>`) los recorren y transforman. Juntos
reemplazan a los bucles de otros lenguajes.

## Slices

```duna
init {
    let notas = [7, 4, 9, 10, 6]
    print(notas, len(notas), notas[0], notas[len(notas) - 1])
    print(notas[1:3], notas[3:], notas[:2])
    print(notas + [8], [1, 2] == [1, 2])
}
```

```salida
[7, 4, 9, 10, 6] 5 7 6
[4, 9] [10, 6] [7, 4]
[7, 4, 9, 10, 6, 8] true
```

- `len(xs)` es la cantidad de elementos: aquí, 5.
- `xs[i]` toma un elemento; las posiciones empiezan en 0. Con 5 elementos, las
  posiciones van de 0 a 4, así que el último es `xs[len(xs) - 1]`, es decir
  `notas[4]`, que vale 6.
- `xs[a:b]` es un trozo, de `a` hasta antes de `b`. No copia nada: mira una
  parte del mismo slice.
- `xs + ys` une dos slices en uno nuevo.
- `xs with [i: v]` es una copia de `xs` con la posición `i` cambiada a `v`
  (`notas with [0: 10]` da `[10, 4, 9, 10, 6]`); se pueden cambiar varias a la
  vez: `xs with [0: 1, 2: 3]`. Como `xs` no cambia, la posición tiene que existir.

Leer fuera del slice no corrompe la memoria: el programa se detiene con un
mensaje que dice la línea, la posición y el tamaño.

```duna
init {
    let notas = [7, 4, 9]
    print(notas[5])
}
```

```salida

error en tiempo de ejecución: línea 3: índice 5 fuera de rango (el slice tiene 3 elementos)
```

Un slice vacío no tiene elementos de donde deducir su tipo, así que lo toma del
lugar donde está: el tipo que devuelve la función, el de un parámetro, el de la
otra rama de un `if`, el del otro lado de `==` o `+`, o lo que la función de
`fold` hace con el acumulador (`fold([], (acc, x) => acc + [x])`). Si nada lo
dice, hay que escribirlo: `let vacio: []int = []`.

Los slices se pueden anidar: `[][]int` es un slice de slices, como una tabla con
filas de distinto largo. `chunks(xs, n)` corta un slice en trozos de `n` (el último,
más corto) sin copiar nada:

```duna
init {
    let tabla = [[1, 2, 3], [], [4]]
    print(tabla[0][2], len(tabla), tabla |> map(fila => sum(fila)))
    print(chunks([1, 2, 3, 4, 5], 2), sort([[2], [1, 9], [1]]))
}
```

```salida
3 3 [6, 0, 4]
[[1, 2], [3, 4], [5]] [[1], [1, 9], [2]]
```


## Tuberías

`x |> f(a)` es otra forma de escribir `f(x, a)`. Leída de izquierda a derecha,
una tubería describe los pasos que sigue un valor:

```duna
init {
    let notas = [7, 4, 9, 10, 6]
    let aprobadas = notas |> filter(n => n >= 6)
    print(aprobadas)
    print(aprobadas |> count, aprobadas |> sum, notas |> max, notas |> min)
    print(notas |> map(n => n * 10))
}
```

```salida
[7, 9, 10, 6]
4 32 10 4
[70, 40, 90, 100, 60]
```

| Fuentes | Transformaciones | Terminales |
|---|---|---|
| un slice | `map(f)`: cambia cada elemento | `sum`, `count`, `min`, `max` |
| `range(n)`: 0, 1, ..., n-1 | `filter(f)`: deja los que cumplen | `fold(inicial, f)`: combina todos |
| `range(a, b)`: a, ..., b-1 | | o guardar el resultado: es un slice |
| `zip(xs, ys)`: pares | | |

`range` reemplaza al `for` de otros lenguajes:

```duna
init {
    print(range(5), range(1, 11) |> filter(n => n % 2 == 0) |> sum)
    let cuadrados = range(1, 6) |> map(i => i * i)
    print(cuadrados)
}
```

```salida
[0, 1, 2, 3, 4] 30
[1, 4, 9, 16, 25]
```

## fold

`fold` recorre los elementos llevando un valor que se va actualizando. Recibe el
valor inicial y una función `(acumulado, elemento) => nuevo acumulado`:

```duna
init {
    let xs = [3, 1, 4, 1, 5]
    print(xs |> fold(1, (acc, x) => acc * x))
    print(xs |> fold("", (texto, x) => texto + str(x)))
}
```

```salida
60
31415
```

`str(x)` convierte cualquier valor en texto, con el mismo formato que `print`.

## zip

`zip` recorre dos slices a la vez y da pares. La función de `map` recibe los dos
valores de cada par:

```duna
init {
    let precios = [2.5, 10.0, 4.0]
    let cantidades = [4, 1, 3]
    let total = zip(precios, cantidades) |> map((p, c) => p * float(c)) |> sum
    print(total)
}
```

```salida
32.0
```

Si los slices tienen distinto largo, `zip` se detiene en el más corto.

## Sin costo

Una tubería parece crear un slice nuevo en cada paso, pero no lo hace: el
compilador **fusiona** toda la tubería en un solo recorrido, sin listas
intermedias, y LLVM suele vectorizarla. `dunac ir --opt programa.duna` muestra el
código que genera, si tienes curiosidad.

## Funciones genéricas

Una función que da vuelta un `[]int` sirve igual para un `[]string`: solo cambia
el tipo. En vez de escribirla dos veces, se escribe una vez con un **tipo
genérico**, entre corchetes después del nombre:

```duna
fn al_reves[T](xs: []T) []T = range(len(xs)) |> map(i => xs[len(xs) - 1 - i])
fn ultimo[T](xs: []T) T = xs[len(xs) - 1]

init {
    print(al_reves([1, 2, 3]), al_reves(["a", "b"]))
    print(ultimo([2.5, 7.0]), ultimo(["sol", "luna"]))
}
```

```salida
[3, 2, 1] ["b", "a"]
7.0 luna
```

`T` es «algún tipo». No hace falta decir cuál: el compilador lo deduce de los
argumentos (con `[1, 2, 3]`, `T` es `int`) y arma una versión de la función para
cada tipo que se usa. Por eso no cuesta nada: es como si la hubieras escrito para
cada tipo.

Algunas reglas:

- Cada tipo genérico tiene que aparecer en un parámetro (que no sea una función),
  para poder deducirlo. Puede haber varios: `fn par[A, B](a: A, b: B) ...`.
- Todo lo que el cuerpo haga con `T` tiene que valer para el tipo que se use. Si
  una función compara con `>` y la usas con un tipo que no se puede comparar, el
  error lo dice, por ejemplo con un struct (capítulo 5): «'mayor' no funciona
  con T = Punto».
- Una función genérica no se puede pasar por nombre a `map`; usa una función
  anónima: `map(x => ultimo(x))`.

La biblioteca `lists` (capítulo 12) está hecha así: `lists.reverse`, `lists.take` o `lists.has`
sirven para slices de cualquier tipo.

## Ejercicios

1. Dadas las temperaturas de una semana `[18.5, 21.0, 19.5, 25.0, 23.5, 17.0, 20.0]`,
   muestra la máxima, la mínima, el promedio y cuántos días pasaron de 20 grados.
   ([solución](soluciones/04-temperaturas.duna))
2. Muestra los números primos menores que 50. Escribe `fn es_primo(n: int) bool`
   con recursión de cola o con una tubería (pista: `n` es primo si es mayor que 1 y
   ningún `d` de `range(2, n)` lo divide).
   ([solución](soluciones/04-primos.duna))

Siguiente: [Structs y enums](05-structs-y-enums.md).
