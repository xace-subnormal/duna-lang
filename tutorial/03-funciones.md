# 3. Funciones

Una función (`fn`) calcula un resultado a partir de sus parámetros. En Duna las
funciones son **puras**: no imprimen, no leen ni cambian datos del programa. Solo
calculan. Eso las hace fáciles de probar y de reutilizar, y permite que el
compilador las corra en paralelo sin peligro.

## Declarar funciones

```duna
fn doble(x: int) int = x * 2
fn area(ancho: float, alto: float) float = ancho * alto
fn saludo(nombre: string) = "hola, {nombre}"

init {
    print(doble(21), area(2.0, 3.5), saludo("Ana"))
}
```

```salida
42 7.0 hola, Ana
```

Después de los parámetros va el tipo del resultado y, tras el `=`, la expresión
que lo calcula. En `saludo` el tipo del resultado se omitió: el compilador lo
deduce (`string`).

Si el cálculo necesita varios pasos, el cuerpo es un bloque:

```duna
fn precio_final(precio: float, cantidad: int) float = {
    let bruto = precio * float(cantidad)
    let descuento = if cantidad >= 10 { bruto * 0.1 } else { 0.0 }
    bruto - descuento
}

init {
    print(precio_final(2.5, 4), precio_final(2.5, 10))
}
```

```salida
10.0 22.5
```

## Las funciones son puras

Una `fn` no puede imprimir, terminar el programa ni tocar datos. El compilador lo
comprueba:

```duna-error
// espera: las funciones fn son puras: no pueden usar print
fn doble(x: int) int = {
    print("doblando", x)
    x * 2
}

init {
    print(doble(2))
}
```

Si necesitas mostrar algo, la función devuelve el valor y quien la llama lo
imprime. En el capítulo 7 verás que lo que tiene efectos vive en los procesos.

## Constantes

Un valor fijo que se usa en varios lugares, como el tamaño de un tablero o una
velocidad, se declara con `const`, fuera de las funciones. Se usa por su nombre,
en cualquier parte del programa:

```duna
const lado = 8
const casillas = lado * lado
const nombre = "Duna"

fn en_tablero(x: int, y: int) bool = x >= 0 and x < lado and y >= 0 and y < lado

init {
    print(nombre, casillas, en_tablero(3, 9))
}
```

```salida
Duna 64 false
```

Como con `let`, el tipo se deduce, o se escribe: `const velocidad: float = 80.0`.
Una constante puede usar otras constantes y llamar funciones, pero, igual que una
`fn`, no puede leer datos ni tener efectos: vale siempre lo mismo. También puede
ser una lista o un diccionario (capítulos 4 y 6), como `const primos = [2, 3, 5, 7]`:
esas se calculan una sola vez, al empezar el programa.

## Repetir: recursión

Duna no tiene `for` ni `while`. Para repetir hay dos herramientas: las
**tuberías** sobre listas (capítulo 4), que cubren casi todos los casos, y la
**recursión**: una función que se llama a sí misma.

```duna
fn factorial(n: int) int = if n <= 1 { 1 } else { n * factorial(n - 1) }

init {
    print(factorial(5), factorial(20))
}
```

```salida
120 2432902008176640000
```

Cada llamada que espera un resultado ocupa un poco de pila, así que una
recursión de millones de niveles puede agotarla. La solución es la **recursión
de cola**: si la llamada a sí misma es lo último que hace la función, Duna la
convierte en un salto, como un bucle, y no usa pila. El truco es llevar el
resultado parcial en un parámetro (un **acumulador**):

```duna
// Suma 1 + 2 + ... + n. La llamada a suma es lo último: no usa pila.
fn suma(n: int, acc: int) int = if n == 0 { acc } else { suma(n - 1, acc + n) }

init {
    print(suma(100, 0), suma(10000000, 0))
}
```

```salida
5050 50000005000000
```

Si una función recursiva no tiene el tipo del resultado escrito, el compilador
no puede deducirlo y pide que lo escribas.

## match

`match` elige un valor según el caso. Funciona con enteros, strings, `bool` y
enums (capítulo 5). Con números y strings hace falta un `else` para lo demás:

```duna
fn nombre(n: int) string = match n {
    0 => "cero"
    1 => "uno"
    2 => "dos"
    else => "muchos"
}

fn es_vocal(c: string) bool = match lower(c) {
    "a" => true
    "e" => true
    "i" => true
    "o" => true
    "u" => true
    else => false
}

init {
    print(nombre(1), nombre(7), es_vocal("E"), es_vocal("z"))
}
```

```salida
uno muchos true false
```

## Funciones anónimas y funciones como parámetros

Un parámetro puede ser una función: su tipo se escribe `fn(tipos) resultado`.
Al llamar, se le pasa el nombre de una `fn` o una **función anónima**, que se
escribe `x => expresión`, o `(a, b) => expresión` si tiene varios parámetros:

```duna
fn aplicar_dos_veces(f: fn(int) int, x: int) int = f(f(x))
fn sumar1(x: int) int = x + 1

init {
    let k = 10
    print(aplicar_dos_veces(sumar1, 5))
    print(aplicar_dos_veces(x => x * k, 3))
}
```

```salida
7
300
```

La función anónima `x => x * k` usa `k`, que es de afuera: puede leer los
nombres que tiene alrededor. El compilador copia estas funciones en cada
llamada, así que no hay costo extra.

Por eso mismo, una `fn` que recibe funciones solo puede llamarse a sí misma con
recursión de cola, y pasando las mismas funciones que recibió: así la copia se
vuelve un bucle. Cualquier otra llamada a sí misma tendría que copiarse sin fin, y
el compilador la rechaza.

```duna
fn hasta(listo: fn(int) bool, paso: fn(int) int, x: int) int =
    if listo(x) { x } else { hasta(listo, paso, paso(x)) }

init {
    print(hasta(x => x > 100, x => x * 3, 1))
}
```

```salida
243
```

```duna-error
// espera: solo puede llamarse a sí misma como último paso
fn contar(f: fn(int) bool, n: int) int = if n == 0 { 0 } else { (if f(n) { 1 } else { 0 }) + contar(f, n - 1) }

init {
    print(contar(x => x % 2 == 0, 10))
}
```

## Ejercicios

1. Escribe `fn mcd(a: int, b: int) int` con el algoritmo de Euclides: el máximo
   común divisor de `a` y `b` es `a` si `b` es 0, y si no, el de `b` y `a % b`.
   ¿Es recursión de cola? Prueba con `mcd(84, 36)`.
   ([solución](soluciones/03-mcd.duna))
2. Escribe `fn dia(n: int) string` que devuelva el nombre del día de la semana
   (1 es lunes) con `match`, y `"no existe"` para otros números.
   ([solución](soluciones/03-dia.duna))

Siguiente: [Slices y tuberías](04-slices-y-tuberias.md).
