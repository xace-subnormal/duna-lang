# 12. Módulos y biblioteca estándar

Cuando un programa crece, conviene repartirlo en archivos. Con `use`, un archivo
suma a tu programa las declaraciones de otro.

## La biblioteca estándar

`use nombre` carga un módulo de la biblioteca estándar:

| Módulo | Contenido |
|---|---|
| `math` | `pi`, `tau`, `clamp`, `clamp_int`, `lerp`, `sign`, `radians`, `degrees`, `pow`, `pow_int`, `gcd`, `lcm`, `factorial`, `is_prime`, `mean` |
| `lists` | para slices de cualquier tipo (genéricas): `all`, `any`, `count_if`, `position`, `index_of`, `has`, `reverse`, `take`, `skip`, `step_range` |
| `text` | `repeat`, `pad_left`, `pad_right`, `capitalize`, `count_of`, `reverse_text`, `words` |
| `graphics` | colores (`rgb`, `mix_color`...), imágenes y texto para dibujar (capítulo 14) |
| `three` | 3D por software: vectores, cámara, cajas y `draw3d` (capítulo 14) |
| `sandstorm` | 3D en la tarjeta gráfica: mallas, texturas, sombreadores y matrices (capítulo 14) |

```duna
use math
use lists
use text

init {
    print(gcd(84, 36), is_prime(97), pow_int(2, 10), clamp(7.5, 0.0, 5.0))
    let xs = [3, 8, 1, 9, 4]
    print(any(xs, x => x > 8), reverse(xs), take(xs, 2))
    print(repeat("ab", 3), pad_left("7", 3, "0"), capitalize("árbol"))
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

## Tus propios módulos

`use "archivo.duna"` carga un archivo tuyo; la ruta es relativa al archivo que lo
usa. Un módulo puede declarar tipos, funciones, arenas y procesos, pero no
`init`: el `init` es del programa principal.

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
    let triangulo = [Punto(0.0, 0.0), Punto(3.0, 0.0), Punto(3.0, 4.0)]
    print("perímetro:", perimetro(triangulo))
    print("circunferencia de radio 1:", 2.0 * pi())
}
```

```text
$ dunac run figuras.duna
perímetro: 12.0
circunferencia de radio 1: 6.283185307179586
```

Algunas reglas:

- Cada archivo se carga una sola vez, aunque varios lo usen.
- Todos los nombres son comunes: no hay prefijos como `geometria.distancia`. Si
  dos módulos declaran el mismo nombre, es un error.
- Los errores señalan el archivo donde ocurren, no el que hizo `use`.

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
