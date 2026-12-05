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

Un slice vacío necesita su tipo escrito, porque no hay elementos de donde
deducirlo: `let vacio: []int = []`.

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

## Ejercicios

1. Dadas las temperaturas de una semana `[18.5, 21.0, 19.5, 25.0, 23.5, 17.0, 20.0]`,
   muestra la máxima, la mínima, el promedio y cuántos días pasaron de 20 grados.
   ([solución](soluciones/04-temperaturas.duna))
2. Muestra los números primos menores que 50. Escribe `fn is_prime(n: int) bool`
   con recursión de cola o con una tubería (pista: `n` es primo si es mayor que 1 y
   ningún `d` de `range(2, n)` lo divide).
   ([solución](soluciones/04-primos.duna))

Siguiente: [Structs y enums](05-structs-y-enums.md).
