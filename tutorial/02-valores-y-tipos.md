# 2. Valores y tipos

Duna tiene tipos estáticos: el compilador sabe de qué tipo es cada valor antes
de correr el programa, y no deja mezclar tipos por accidente. A cambio, casi
nunca hace falta escribir los tipos: el compilador los deduce.

## let

`let` le da un nombre a un valor:

```duna
init {
    let nombre = "Ana"
    let edad = 30
    let altura = 1.68
    let adulta = edad >= 18
    print(nombre, edad, altura, adulta)
}
```

```salida
Ana 30 1.68 true
```

Un `let` no cambia: una vez que `edad` vale 30, vale 30 hasta el final del bloque.

```duna-error
// espera: las variables let no se pueden reasignar
init {
    let edad = 30
    edad = 31
}
```

Más adelante, dentro de los procesos, habrá variables que sí cambian (`var`).
Que todo lo demás sea inmutable hace que un programa sea más fácil de seguir: si
ves un `let`, sabes que su valor no se toca.

## Los tipos básicos

| Tipo | Valores | Ejemplo |
|---|---|---|
| `int` | enteros de 64 bits | `42`, `-7` |
| `float` | reales de 64 bits | `3.14`, `1e-3` |
| `bool` | verdadero o falso | `true`, `false` |
| `string` | texto UTF-8 | `"ñandú"` |

Puedes escribir el tipo si quieres dejarlo claro, o si el compilador no puede
deducirlo:

```duna
init {
    let precio: float = 10.0
    let cantidad: int = 3
    print(precio * 2.0, cantidad + 1)
}
```

```salida
20.0 4
```

## Operaciones

Los números usan `+ - * / %`; las comparaciones, `== != < <= > >=`; y los
valores lógicos, `and`, `or` y `not`.

```duna
init {
    print(7 / 2, 7 % 2, 7.0 / 2.0)
    print(3 > 2 and not (1 == 2), "ab" < "b")
}
```

```salida
3 1 3.5
true true
```

`7 / 2` es 3: entre enteros, la división descarta los decimales.

## Sin mezclas: conversiones explícitas

Un `int` y un `float` no se mezclan en una operación. Así nunca pierdes precisión
sin darte cuenta:

```duna-error
// espera: no se pueden mezclar int y float en '+'
init {
    let edad = 30
    let extra = 0.5
    print(edad + extra)
}
```

Para convertir, usa el nombre del tipo como función: `float(edad)`, `int(x)`.
De real a entero se descartan los decimales.

```duna
init {
    let edad = 30
    print(float(edad) + 0.5, int(9.99), int(-9.99))
}
```

```salida
30.5 9 -9
```

Los números escritos en el código (los **literales**) se adaptan solos: en
`altura * 2`, el `2` se vuelve real si `altura` es real.

## Funciones matemáticas

Duna trae incluidas las funciones matemáticas más comunes, sin ningún `use`:

| Función | Qué da |
|---|---|
| `abs(x)` | el valor absoluto, para `int` o `float` |
| `min(a, b)`, `max(a, b)` | el menor y el mayor de dos números del mismo tipo |
| `sqrt(x)` | la raíz cuadrada |
| `floor(x)` | el entero más cercano hacia abajo, como `float` (usa `int(...)` para convertirlo) |
| `sin(x)`, `cos(x)`, `tan(x)` | seno, coseno y tangente, con el ángulo en radianes |
| `atan2(y, x)` | el ángulo, en radianes, del punto `(x, y)` |
| `ceil(x)`, `round(x)` | hacia arriba, y al más cercano (`round(2.5)` es `3.0`, `round(-2.5)` es `-3.0`), como `float` |
| `exp(x)`, `log(x)`, `log10(x)` | e elevado a `x`, el logaritmo natural y el de base 10 |
| `pow(x, y)` | `x` elevado a `y`; `y` puede ser `int` o `float`: `pow(2.0, 0.5)` |
| `hypot(x, y)` | `sqrt(x*x + y*y)`, sin desbordar |
| `PI`, `E` | las constantes π y e |

```duna
init {
    print(abs(-7), abs(-2.5), min(3, 8), max(3.5, 1.0))
    print(sqrt(2.0), floor(2.7), floor(-2.7))
    print(sin(0.0), cos(0.0), atan2(1.0, 1.0) * 4.0)
    print(ceil(1.2), round(2.5), pow(2.0, 10), hypot(3.0, 4.0), log(E), PI)
}
```

```salida
7 2.5 3 3.5
1.4142135623730951 2.0 -3.0
0.0 1.0 3.141592653589793
2.0 3.0 1024.0 5.0 1.0 3.141592653589793
```

Salvo `abs`, `min` y `max`, que también aceptan enteros, trabajan con `float`. Para
más, como `pi`, `pow` o `clamp`, está la biblioteca `math` (capítulo 12).

## Tipos chicos

Para ahorrar memoria hay `i32` (entero de 32 bits), `u8` (de 0 a 255) y `f32`
(real de 32 bits). Un `[]u8` ocupa un byte por elemento. Los enteros **dan la
vuelta** al pasarse de su rango, como un cuentakilómetros:

```duna
init {
    let b: u8 = 250
    print(b + 10, u8(300), i32(2147483647) + 1)
}
```

```salida
4 44 -2147483648
```

Dar la vuelta está definido y no cuesta nada: el procesador ya lo hace. Un
literal que no cabe en su tipo, en cambio, es un error: `let b: u8 = 300` no
compila.

## Texto

Los strings son texto UTF-8 que no cambia. La **interpolación** mete valores en
el texto con llaves, y acepta cualquier expresión:

```duna
init {
    let nombre = "Ana"
    let edad = 30
    print("{nombre} tiene {edad} años; en 5 años tendrá {edad + 5}")
    print("las llaves se escriben así: {{ y }}")
}
```

```salida
Ana tiene 30 años; en 5 años tendrá 35
las llaves se escriben así: { y }
```

Un texto entre comillas invertidas, `` `...` ``, es **crudo**: se toma tal cual,
sin interpolación ni secuencias como `\n`, y puede ocupar varias líneas. Sirve para
textos largos con llaves o comillas:

```duna
init {
    let poema = `Arena y viento,
la duna {cambia} de forma.`
    print(poema)
}
```

```salida
Arena y viento,
la duna {cambia} de forma.
```

Las posiciones y los largos cuentan caracteres, no bytes, así que la ñ y las
tildes no dan sorpresas:

```duna
init {
    let s = "ñandú"
    print(len(s), s[0], s[1:3], upper(s))
    print(split("a,b,c", ","), join(["x", "y"], " + "), replace("hola", "o", "0"))
    print(trim("  hola  "), contains("ñandú", "and"), find("ñandú", "dú"))
}
```

```salida
5 ñ an ÑANDÚ
["a", "b", "c"] x + y h0la
hola true 3
```

`s[1:3]` es un **trozo**: los caracteres desde la posición 1 hasta antes de la 3.
Las posiciones empiezan en 0. Dentro de una lista, `print` muestra los strings
entre comillas.

## if es una expresión

`if` devuelve un valor, así que se puede usar donde va cualquier valor. Un
bloque `{ ... }` vale su última expresión:

```duna
init {
    let edad = 15
    let etapa = if edad < 13 { "niñez" } else if edad < 18 { "adolescencia" } else { "adultez" }
    let total = {
        let base = 100
        let impuesto = base / 5
        base + impuesto
    }
    print(etapa, total)
}
```

```salida
adolescencia 120
```

Las dos ramas de un `if` usado como valor deben ser del mismo tipo, y debe
haber `else`: si no, ¿qué valdría cuando la condición es falsa?

## Ejercicios

1. Calcula el índice de masa corporal (peso dividido por la altura al cuadrado)
   de alguien de 70 kg y 1.75 m, y muéstralo con una frase que use
   interpolación. Muestra también si está entre 18.5 y 25.
   ([solución](soluciones/02-imc.duna))
2. Dado un texto como `"  Duna Es Un Lenguaje  "`, muestra: el texto sin espacios
   a los costados, en minúsculas, cuántos caracteres tiene sin esos espacios y
   cuántas palabras tiene (pista: `split` y `len`).
   ([solución](soluciones/02-texto.duna))

Siguiente: [Funciones](03-funciones.md).
