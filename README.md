# Duna v0: compilador con LLVM

Primera implementación del lenguaje descrito en [duna.md](duna.md). Compila a
código nativo usando LLVM 21.

```sh
make                                  # genera build/dunac y build/duna_rt.o
./build/dunac run examples/hola.duna  # compila y ejecuta
make test                             # ejemplos + pruebas de errores
```

| Comando                          | Qué hace                                    |
|----------------------------------|---------------------------------------------|
| `dunac run prog.duna`            | compila y ejecuta                           |
| `dunac build prog.duna -o prog`  | genera un ejecutable                        |
| `dunac check prog.duna`          | solo revisa errores y avisos                |
| `dunac ir prog.duna [--opt]`     | muestra el LLVM IR, sin o con optimizar     |
| `dunac plan prog.duna`           | muestra el orden de los procesos y cuáles corren en paralelo |
| `-O0`                            | desactiva las optimizaciones                |
| `-lfoo`                          | enlaza una biblioteca de C (para `extern fn`) |

Al ejecutar, `DUNA_HILOS=n` fija la cantidad de hilos (`1` = todo secuencial).

## El lenguaje en una página

```
// Comentarios con //. Las instrucciones se separan con saltos de línea (o ;).

arena Estado {                       // datos con el mismo tiempo de vida
    data Contador: int = 0           // slot con valor inicial
    data Muestras: []float           // sin valor: 0, false o []
}

fn doble(x: int) int = x * 2         // función pura, de una expresión
fn cuadrado(x: float) = x * x        // el tipo de retorno se puede deducir

process contar                       // proceso: trigger + datos que usa + cuerpo
    on     tick(100ms)
    update Contador
= Contador + 1                       // el valor se guarda en el único dato escrito

process mostrar
    on changed(Contador)             // los datos del trigger se pueden leer
= {
    let mitad = Contador / 2         // let: variable local inmutable
    print("contador:", Contador, mitad)
    if Contador >= 5 { exit() }
}

init {                               // configuración inicial, no es un main
    load Estado
    start contar
    start mostrar
}
```

**Palabras clave (24):** `type arena data fn extern process on read write update
init load unload start stop let if else and or not true false unsafe`.

**Tipos:** `int` (i64), `float` (f64), `bool`, structs declarados con `type`, y
slices de todos ellos: `[]int`, `[]Vec2`... También se aceptan `i64` y `f64`. Un entero literal se
convierte solo a float donde hace falta (`x * 2` con `x: float`); entre variables
la conversión es explícita: `float(n)` o `int(x)`.

**Expresiones:** `+ - * / %`, `== != < <= > >=`, `and or not`, `xs[i]`
(con comprobación de rango), `[1, 2, 3]`, bloques `{ ... }` cuyo valor es la
última expresión, e `if c { a } else { b }` como expresión.

**Structs:**

```
type Vec2 { x: float, y: float }      // campos separados por coma o salto de línea

let a = Vec2(1.0, 2.0)                // por posición
let b = Vec2(y: 5.0)                  // por nombre; los campos omitidos valen cero
a.x                                   // acceso a campo (también Dato.campo)
a + b, a - b, -a                      // campo a campo
a * 2.0, 2.0 * a, a / 2.0             // por un número del mismo tipo que los campos
a == b, a != b
xs |> map(p => p.pos) |> sum          // sum y fold también funcionan con structs
```

Los structs pueden anidarse (`Particula { pos: Vec2, vel: Vec2 }`), pero sus
campos todavía no pueden ser slices. Los `[]Struct` guardan los elementos uno tras
otro (AoS). Un dato no se modifica campo a campo: se asigna un valor completo.

**Triggers:** `changed(Dato)`, `when(condición)` (se activa cuando la condición
pasa de falsa a verdadera) y `tick(100ms)` / `tick(1s)`. Se pueden combinar
`changed` y `tick` separándolos con comas; `when` va solo.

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

Otras funciones: `print(...)`, `exit(código?)`, `len`, `abs`, `sqrt`,
`min(a, b)`, `max(a, b)`, `int`, `float`. Dato del sistema: `Tiempo`
(segundos desde el inicio; se declara con `read Tiempo`).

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
  `unsafe`) corren solos, después de los paralelos de su nivel.

`examples/paralelo.duna`: 120 ms con `DUNA_HILOS=1`, 45 ms con 4 hilos.

### Verificación de hilos

`make hilos` busca carreras de datos con **ThreadSanitizer** y **Helgrind** dentro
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

## unsafe

`unsafe` habilita, de forma explícita y localizada, lo que el compilador prohíbe:

```
unsafe process mejorar           // puede formar parte de un ciclo de procesos
    on changed(Error) ...

extern fn cos(x: float) float    // función de C (libc, libm o -lmibiblioteca)

fn coseno(x: float) float = unsafe { cos(x) }       // llamar extern requiere unsafe
fn rapido(xs: []float, i: int) float = unsafe { xs[i] }  // sin comprobar rangos
```

- **Ciclos:** un ciclo entre procesos es un error, salvo que alguno de ellos sea
  `unsafe process`. El ciclo se corta en ese proceso: corre primero, con el valor
  anterior de lo que recibe, y se reactiva cuando cambia. El runtime itera hasta
  que los datos dejan de cambiar. Si nunca se estabilizan, el programa termina
  con un error. Ver `examples/unsafe.duna` (método de Newton).
- **extern fn:** declara una función de C. Los parámetros y el retorno son `int`,
  `float` o `bool`; sin tipo de retorno, devuelve nada.
- **`unsafe { ... }`:** dentro no se comprueban índices ni divisiones entre cero,
  y se pueden llamar funciones extern. Un proceso que usa `unsafe` corre solo.

## Memoria

Cada arena reserva memoria avanzando un puntero y la libera completa al
descargarse (`unload`) o recargarse (`load`). La arena temporal de cada hilo se
vacía después de cada proceso. Cuando un dato de tipo slice necesita más espacio:

- su capacidad se **duplica**, así que lo que queda abandonado en la arena suma
  menos que el bloque actual;
- si el bloque es lo último que se reservó en la arena, **crece en su lugar**,
  sin copiar ni abandonar nada;
- si el slice se achica, conserva su capacidad y la reutiliza.

Así, la memoria de una arena queda acotada a un múltiplo pequeño del tamaño máximo
de sus datos, aunque un proceso con `tick` corra durante horas. Con
`DUNA_MEMORIA=1`, el programa informa al terminar cuánta memoria usó y reservó
cada arena. `make test` incluye pruebas con límites (`tests/memoria/`).

| `tests/memoria/`   | antes: reservada | ahora: reservada |
|--------------------|-----------------:|-----------------:|
| `crece.duna`       | 512 MiB          | 8 MiB            |
| `intercalados.duna`| 1022 MiB         | 30 MiB           |

## Lo que revisa el compilador

- Un proceso solo lee lo que declara en `read`/`update` (o en su trigger), y
  solo escribe lo que declara en `write`/`update`. `write` es solo escritura.
- Las `fn` son puras: no leen ni escriben datos, ni usan `print`, `exit`, `load`...
- **Un solo escritor por dato.**
- **Ciclos:** si los procesos forman un ciclo de dependencias, es un error (salvo
  con `unsafe process`), y el mensaje indica qué dato causa cada paso del ciclo.
- Structs: campos inexistentes (con sugerencia), cantidad de campos al construir,
  operadores con tipos incompatibles, structs que se contienen a sí mismos.
- Orden de ejecución: si `a` escribe un dato que `b` lee, `a` corre antes.
- Avisos: datos declarados y no usados, procesos que nunca se inician, valores
  descartados, `update` que podría ser `write`.
- Sugerencias para nombres mal escritos (`¿quisiste decir 'Contador'?`).
- En ejecución: índice fuera de rango, división entre cero y `min`/`max` de un
  flujo vacío terminan con un mensaje que indica la línea y el proceso.

## Respuestas provisionales a las preguntas abiertas

Son decisiones de esta versión, pensadas para ser simples. Se pueden cambiar.

| Pregunta | Decisión en v0 |
|---|---|
| Escritores múltiples | Prohibidos: error de compilación. |
| Activaciones solapadas | Se fusionan: un proceso pendiente corre una sola vez por oleada. |
| Lectura durante escritura | Las escrituras se aplican en el momento; el orden topológico asegura que quien lee corre después de quien escribe. |
| Determinismo | Orden topológico fijo por niveles (el orden de declaración desempata). Los procesos paralelos de un nivel no comparten datos escritos y su salida se imprime en orden: el resultado es el mismo con 1 o con N hilos. |
| Pureza y memoria | Una `fn` puede reservar memoria temporal (arena interna `temporal`, que se vacía después de cada proceso). |
| Mutabilidad | Las variables `let` son inmutables. |
| Orden de arranque | `load` inicializa cada dato con su valor por defecto y lo marca como cambiado; los procesos iniciados reaccionan después del `init`. Un proceso no corre si alguna arena que usa está descargada. |
| Auto-activación | Un proceso no se reactiva por sus propias escrituras (`update X` con `on changed(X)` no hace un bucle infinito). |
| Fin del programa | Cuando no queda nada pendiente ni ticks activos, o con `exit()`. |

## Cómo está hecho

```
src/lexer.cpp     tokens; saltos de línea significativos, como en Go
src/parser.cpp    descenso recursivo → AST (src/ast.h)
src/sema.cpp      nombres, tipos, structs, permisos read/write, escritor único, niveles y ciclos
src/codegen.cpp   AST → LLVM IR (texto); fusión de tuberías
src/main.cpp      LLVM como biblioteca: verifica, optimiza (-O2), emite .o y enlaza
runtime/duna_rt.c arenas, planificador por niveles con pool de hilos, ticks, print y errores
```

Cada dato es una variable global; cada proceso es una función
`void proc.X()`; cada struct es un tipo con nombre de LLVM. El compilador genera
tablas (procesos ordenados por nivel, qué procesos despierta cada dato, qué arenas
necesita cada proceso y cuáles deben correr solos) que el runtime recorre. Las arenas reservan memoria avanzando un puntero y se liberan de una vez.

## Pendiente (siguientes pasos sugeridos)

1. Structs en formato SoA para `[]Struct` (mejor para SIMD) y campos que sean slices.
2. Paralelismo dentro de un proceso: repartir una tubería grande entre hilos.
3. `load ... from archivo`.
4. Fuentes externas reales (teclado, red) como datos escritos por el runtime.
5. Un dialecto MLIR `duna` para procesos y tuberías, con pases propios de fusión
   y paralelización antes de bajar a LLVM.
6. Texto (`string`) como tipo de primera clase.
