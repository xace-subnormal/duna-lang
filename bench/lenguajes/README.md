# Duna frente a otros lenguajes

Nueve pruebas, cada una con el mismo algoritmo en Duna, C, Rust, Go, Python y Lua
(el mismo archivo para Lua 5.4 y LuaJIT). Cada programa está escrito como se
escribiría normalmente en su lenguaje: en Duna con tuberías y recursión de cola, en
C y Go con bucles, en Rust con iteradores donde es lo habitual, en Python con
generadores. Todos imprimen **exactamente lo mismo**, también en las pruebas con
`float` (las operaciones van en el mismo orden), y `correr.py` lo comprueba antes de
anotar un tiempo.

```sh
bench/lenguajes/correr.py                  # todo (Python y Lua tardan varios minutos)
bench/lenguajes/correr.py --sin-lentos     # sin Python ni Lua 5.4
bench/lenguajes/correr.py fib nbody        # solo algunas pruebas
```

Necesita `clang`, `rustc`, `go`, `python3`, `lua` y `luajit` (los que falten se
saltan) y un compilador de C para `medir.c`, que corre cada programa desde un
proceso chico para medir su memoria máxima.

| prueba | qué mide |
|---|---|
| `fib` | llamadas: `fib(38)` recursivo, sin memoria |
| `primos` | enteros y divisiones: los primos por debajo de 3 millones, probando divisores |
| `collatz` | enteros y ramas: la cadena de Collatz más larga por debajo de un millón |
| `mandelbrot` | `float`: 800 × 600 puntos, hasta 256 vueltas |
| `nbody` | structs y `float`: 4 cuerpos, 500 000 pasos |
| `palabras` | texto y diccionarios: 2 millones de palabras al azar entre 50 000 |
| `matriz` | slices de `float` e índices: el producto de dos matrices de 300 × 300 |
| `texto` | armar un texto grande: los números de 0 a 3 millones unidos con comas |
| `reduccion` | una suma de enteros sobre 100 millones de elementos |
| `ordenar` | `sort` de 10 millones de `int` y un millón de strings (sin Lua; el `qsort` de C es el de musl, muy lento) |

## Cómo leer los resultados

- **Duna aparece dos veces:** con todos los hilos (lo normal) y con `DUNA_THREADS=1`.
  Duna reparte solo entre hilos los `map` y las reducciones de enteros, sin que el
  programa lo pida; los demás programas son de un hilo, como se escriben
  normalmente. La comparación de igual a igual es la columna de un hilo; la otra
  muestra lo que se gana sin escribir nada distinto. En C, Rust o Go se puede
  paralelizar a mano (hilos, rayon, goroutines), pero eso es otro programa.
- **El tiempo es el de todo el proceso**, con el arranque y la salida, el mejor de
  3 corridas (los que pasan de 20 s corren una vez). La memoria es la máxima
  residente.
- **La compilación** se mide aparte: `dunac build`, `clang -O2`, `rustc -C
  opt-level=3` y `go build` (la primera vez Go también compila su biblioteca, así
  que el número puede variar).
- Son pruebas chicas: dicen cómo se comporta cada lenguaje en un tipo de trabajo,
  no cuál es "el más rápido" en general.

Los resultados de la última medición están en [`resultados.md`](resultados.md).
