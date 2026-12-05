# Duna

> Este es el documento de diseño original, escrito antes del compilador. La
> sintaxis cambió en algunos detalles (por ejemplo, todo dato lleva valor
> inicial) y las preguntas abiertas del final ya tienen respuesta: ver
> [README.md](README.md), sección «Respuestas a las preguntas abiertas».

Lenguaje de programación de sistemas, compilado y concurrente, basado en datos y
procesos reactivos. Busca ofrecer el control y el rendimiento del bajo nivel con
la comodidad de herramientas de alto nivel: **bajo nivel con mucha ayuda**.

## Filosofía

- **Los datos y las funciones están desacoplados.** Los datos viven en slots con
  nombre; las funciones los leen, los transforman y escriben sus resultados en
  otros slots.
- **No hay `main`.** Un programa es un sistema de procesos concurrentes que se
  activan cuando cambian los datos de los que dependen.
- **Todo es datos que cambian.** Un temporizador, una tecla presionada o un
  paquete de red son lo mismo: datos que se actualizan.
- **El compilador ayuda.** Como cada proceso declara qué lee y qué escribe, el
  compilador puede ordenar la ejecución, paralelizar y detectar errores.
- **Núcleo mínimo.** Si algo puede construirse con otras primitivas, va en la
  biblioteca estándar y no en el lenguaje.

## Características generales

| Eje                   | Decisión                                              |
|-----------------------|-------------------------------------------------------|
| Paradigma             | Declarativo, con elementos procedurales; orientado a datos |
| Nivel                 | Bajo nivel, con abstracciones de costo cero           |
| Ejecución             | Compilado a código nativo (LLVM)                      |
| Tipado                | Estático y fuerte                                     |
| Memoria               | Arenas                                                |
| Concurrencia          | Procesos ligeros activados por triggers, inspirados en las goroutines |
| Sintaxis              | Simple, inspirada en Go                               |

## Conceptos principales

### Datos (slots)

Los datos se declaran con nombre dentro de una arena. Cada nombre corresponde a un
espacio distinto en memoria. Si un dato se actualiza, se reescribe en el mismo slot.

```
arena Nivel {
    data RawData:       []Muestra
    data ProcessedData: []Resultado
}
```

### Arenas

Las arenas agrupan datos con un mismo tiempo de vida. Se cargan y se descargan
completas, liberando toda su memoria de una vez.

Ejemplo en un juego: la arena `Engine` vive durante todo el programa y contiene
la lógica que interpreta los niveles; la arena `Nivel` se descarga y se vuelve a
cargar con el contenido del siguiente nivel.

```
arena Engine {
    data Entrada: Teclado
}

arena Nivel {
    data Posiciones:  []Vec2
    data Velocidades: []Vec2
    data Mapa:        Tilemap
}
```

### Funciones puras (`fn`)

Calculan un resultado a partir de sus entradas, sin efectos colaterales. Son
reutilizables y se pueden componer con tuberías (`|>`), que el compilador
transforma en código eficiente sin estructuras intermedias.

```
fn tieneStock(p: Producto) bool = p.stock > 0

fn valorInventario(ps: []Producto) f64 =
    ps |> filter(tieneStock) |> map(valor) |> sum
```

### Procesos

Los procesos son la unidad de ejecución. Declaran:

- qué datos **leen** (`read`),
- qué datos **escriben** (`write`),
- qué datos **leen y reescriben** (`update`),
- qué **trigger** los activa (`on`).

```
process fisica
    on     changed(Tiempo)
    read   Velocidades
    update Posiciones
= zip(Posiciones, Velocidades) |> map((p, v) => p + v * Tiempo)
```

### Triggers

El lenguaje tiene una sola primitiva de activación:

- **`changed(dato)`**: el proceso se activa cuando cambia el dato.

Sobre ella se construyen:

- **`when(condición)`**: azúcar sintáctico; se activa cuando la condición pasa a
  ser verdadera.
- **`tick(intervalo)`**: disponible en la biblioteca estándar, implementado con
  temporizadores del sistema operativo para no consumir CPU.

### Fuentes externas

Algunos slots los escribe el runtime a partir del hardware o del sistema
operativo: reloj, entrada, red, archivos. Los procesos del programa solo los leen.

### `init`

Punto de arranque del sistema. Carga las arenas iniciales y pone en marcha los
procesos. No es un `main`: no contiene la lógica del programa, solo la
configuración inicial.

```
init {
    load Engine
    load Nivel from "nivel1.dat"

    start entrada
    start fisica
    start render
    start logica
}
```

### `unsafe`

Por defecto, el compilador impone reglas de seguridad. `unsafe` habilita de forma
explícita y localizada lo que esas reglas prohíben:

- ciclos de triggers intencionales,
- referencias entre arenas con tiempos de vida distintos,
- acceso directo al sistema operativo y al hardware,
- manejo de memoria sin control.

La biblioteca estándar usa `unsafe` internamente para ofrecer funciones seguras
al programador.

## Garantías que da el compilador

- **Ordenamiento:** si un proceso escribe un dato que otro lee, se ejecuta antes.
- **Paralelismo automático:** los procesos que no comparten datos pueden correr
  al mismo tiempo.
- **Detección de ciclos:** los ciclos de triggers no declarados con `unsafe` son
  un error de compilación.
- **Seguridad entre arenas:** una arena de vida más larga no puede apuntar a una
  de vida más corta.

## Ejemplo completo

```
arena Engine {
    data Entrada: Teclado
}

arena Nivel {
    data Posiciones:  []Vec2
    data Velocidades: []Vec2
    data Mapa:        Tilemap
    data Terminado:   bool
}

process fisica
    on     changed(Tiempo)
    read   Velocidades
    update Posiciones
= zip(Posiciones, Velocidades) |> map((p, v) => p + v * Tiempo)

process render
    on   changed(Posiciones)
    read Posiciones, Mapa
= dibujar(Mapa, Posiciones)

process cambioDeNivel
    on when(Nivel.Terminado)
= {
    unload Nivel
    load Nivel from siguienteNivel()
}

init {
    load Engine
    load Nivel from "nivel1.dat"

    start fisica
    start render
    start cambioDeNivel
}
```

## Preguntas abiertas

- [ ] **Escritores múltiples:** ¿qué pasa si dos procesos escriben el mismo slot?
      (prohibirlo, orden fijo o combinar resultados)
- [ ] **Activaciones solapadas:** ¿qué pasa si un trigger se activa mientras su
      proceso sigue corriendo? (descartar, encolar o fusionar)
- [ ] **Lectura durante escritura:** ¿doble buffer o escrituras aplicadas al final
      de cada ciclo?
- [ ] **Determinismo:** ¿cómo garantizar que el programa se comporte igual en cada
      ejecución?
- [ ] **Manejo de errores:** ¿cómo informa una función que falló?
- [ ] **Fallos de procesos:** ¿`init` actúa como supervisor, al estilo Erlang/OTP?
- [ ] **Pureza y memoria:** ¿una `fn` puede reservar memoria en una arena?
- [ ] **Mutabilidad:** ¿las variables locales son mutables por defecto?
- [ ] **Orden de arranque:** ¿cómo se garantiza que los datos existan antes de
      que un proceso los necesite?

## Referencias e inspiración

- **Go:** sintaxis simple y goroutines.
- **Rust:** abstracciones de costo cero y `unsafe`.
- **Zig y Odin:** memoria explícita y allocators.
- **Erlang/OTP:** procesos ligeros y supervisores.
- **Bevy (ECS):** sistemas que declaran qué datos leen y escriben.
- **Data-Oriented Design**, de Richard Fabian.
- **Crafting Interpreters**, de Robert Nystrom.
