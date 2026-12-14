# Duna: de cero a experto

Un recorrido por Duna en 16 capítulos, desde el primer `print` hasta un programa
que corre en paralelo, guarda su estado en archivos y se recupera de los fallos,
pasando por una ventana con gráficos en 2D y 3D, hasta un juego 3D empaquetado para
compartir.

Está pensado para quien sabe lo básico de programación (variables, funciones,
condicionales) en cualquier lenguaje. No hace falta saber nada de memoria,
hilos ni compiladores: el tutorial explica lo que Duna necesita de eso.

*(This tutorial is also [in English](en/README.md).)*

## Cómo leerlo

Cada capítulo explica una idea con programas cortos y completos. Cópialos a un
archivo y córrelos:

```sh
dunac run programa.duna
```

Cuando un programa va seguido de un bloque **salida**, eso es exactamente lo que
imprime. Los bloques marcados como error muestran lo que responde el compilador
ante un programa con un problema: leerlos es parte de aprender el lenguaje.

Todos los programas del tutorial se comprueban con `make test`: si el lenguaje
cambia y un ejemplo deja de funcionar, la suite falla.

Al final de cada capítulo hay ejercicios. Sus soluciones están en
[`soluciones/`](soluciones/), una por archivo (las del capítulo 16, junto al juego, en
[`juego3d/`](juego3d/)); inténtalos antes de mirarlas.

## Capítulos

**Parte 1: el lenguaje.** Lo que se puede hacer dentro de `init`, sin procesos.

1. [Primeros pasos](01-primeros-pasos.md): instalar, el primer programa y las herramientas
2. [Valores y tipos](02-valores-y-tipos.md): `let`, números, texto y conversiones
3. [Funciones](03-funciones.md): `fn`, recursión, `match` y funciones como parámetros
4. [Slices y tuberías](04-slices-y-tuberias.md): listas de valores y `|>`
5. [Structs y enums](05-structs-y-enums.md): tus propios tipos, genéricos y tuplas
6. [Errores como valores](06-errores.md): `!T`, `try` y `else`

**Parte 2: programas que reaccionan.** Datos que cambian y procesos que responden.

7. [Arenas, datos y procesos](07-arenas-y-procesos.md): la forma de un programa en Duna
8. [Eventos](08-eventos.md): `changed`, `each`, `when`, `start`, `next` y varios escritores
9. [Orden y paralelismo](09-orden-y-paralelismo.md): cómo decide el compilador qué corre a la vez
10. [Fallos y supervisor](10-fallos.md): qué pasa cuando un proceso falla

**Parte 3: programas de verdad.**

11. [El mundo exterior](11-mundo-exterior.md): argumentos, entrada, teclado, archivos, red y sonido
12. [Módulos, biblioteca estándar y paquetes](12-modulos.md): `use`, `private` y `dunac pkg`
13. [unsafe y C](13-unsafe.md): la salida de emergencia
14. [Gráficos](14-graficos.md): una ventana, teclado y ratón, 2D y 3D, y la tarjeta gráfica
15. [Proyecto final: el juego de la vida](15-proyecto-final.md): todo junto
16. [Un juego 3D: el leñador](16-juego-3d.md): modelos, física, animaciones, sonido y empaquetar

## Referencia

- [`BIBLIA.md`](../BIBLIA.md): la referencia completa del lenguaje y de `dunac`.
- [`docs/diseno.md`](../docs/diseno.md): la filosofía y el diseño original.
- [`examples/`](../examples/): programas más largos, como un pong en la terminal, un chat por red y
  Bastión, un juego de disparos en 3D.
