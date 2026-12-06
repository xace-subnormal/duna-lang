# 7. Arenas, datos y procesos

Hasta ahora todo pasaba dentro de `init`. Un programa real en Duna tiene otra
forma: **datos** que cambian y **procesos** que reaccionan cuando cambian. Este
capítulo es el más importante del tutorial: el resto se construye sobre él.

## La idea

Piensa en una hoja de cálculo. Hay celdas con valores, y celdas con fórmulas
que se recalculan solas cuando cambia una celda de la que dependen. Nadie
escribe «primero calcula esto, después aquello»: el orden sale de las
dependencias.

Un programa de Duna funciona igual:

- los **datos** son las celdas: valores con nombre que el programa guarda;
- los **procesos** son las fórmulas: dicen qué los activa, qué datos leen y qué
  datos escriben;
- el compilador mira esas declaraciones y decide el orden, y qué puede correr a
  la vez.

## Un contador

```duna
arena Estado {
    data Contador: int = 0
}

process contar
    on     tick(10ms)
    update Contador
= Contador + 1

process mostrar
    on   changed(Contador)
    read Contador
= {
    print("contador:", Contador)
    if Contador >= 3 { exit() }
}

init {
    load Estado
    start contar
    start mostrar
}
```

```salida
contador: 0
contador: 1
contador: 2
contador: 3
```

Vamos por partes.

**`arena Estado { ... }`** agrupa datos. Una arena es un grupo de datos que
nacen y mueren juntos: se carga entera y se libera entera (en el capítulo 11
verás por qué eso importa). Cada `data` tiene un nombre, un tipo y un valor
inicial obligatorio, así que un dato nunca está sin valor. Por convención, los
datos se escriben con mayúscula.

**`process contar`** declara un proceso:

- `on tick(10ms)`: el **trigger**, lo que lo activa. Aquí, cada 10 milisegundos.
- `update Contador`: lee y escribe `Contador`.
- `= Contador + 1`: el cuerpo. Su valor se guarda en el dato que escribe.

**`process mostrar`** se activa con `changed(Contador)`: cada vez que
`Contador` cambia. Lo lee y lo imprime. Al llegar a 3, `exit()` termina el
programa.

**`init`** carga la arena (`load`) y pone en marcha los procesos (`start`).
Nada más: `init` no tiene la lógica del programa, solo lo prepara. Al cargarse
la arena, sus datos cuentan como recién publicados, por eso `mostrar` ve el 0
inicial.

## Leer y escribir: lo que un proceso declara

Un proceso solo puede tocar los datos que declara:

| Declaración | Significa |
|---|---|
| `read A, B` | lee esos datos |
| `write A` | escribe `A` sin leerlo |
| `update A` | lee y escribe `A` |

Los datos de un trigger (`changed(A)`) también se pueden leer. El compilador
comprueba cada acceso:

```duna-error
// espera: el proceso 'mostrar' no declara que lee 'Total'
arena Estado {
    data Contador: int = 0
    data Total:    int = 0
}

process mostrar
    on   changed(Contador)
    read Contador
= print(Contador, Total)

init {
    load Estado
    start mostrar
}
```

Parece burocracia, pero es lo que permite al compilador ordenar los procesos y
correr en paralelo los que no se pisan (capítulo 9). Además, leyendo solo la
cabecera de un proceso sabes todo lo que puede tocar.

## Escribir varios datos

Si un proceso escribe más de un dato, el cuerpo los asigna por nombre. Dentro
de un proceso hay **variables que cambian**, `var`, e `if` sin `else` para
hacer algo solo si se cumple una condición:

```duna
arena Banco {
    data Saldo:       int = 100
    data Movimientos: int = 0
}

process mover
    on     tick(10ms)
    update Saldo, Movimientos
= {
    var monto = 25
    if Movimientos % 2 == 1 { monto = -10 }
    Saldo = Saldo + monto
    Movimientos = Movimientos + 1
}

process informar
    on   changed(Movimientos)
    read Saldo, Movimientos
= {
    print("movimiento {Movimientos}: saldo {Saldo}")
    if Movimientos == 4 { exit() }
}

init {
    load Banco
    start mover
    start informar
}
```

```salida
movimiento 0: saldo 100
movimiento 1: saldo 125
movimiento 2: saldo 115
movimiento 3: saldo 140
movimiento 4: saldo 130
```

Dentro de un proceso, al leer un dato que ya escribiste ves tu propio valor
nuevo. Los demás procesos, en cambio, no ven nada hasta que el proceso
**termina**: entonces publica todos sus cambios juntos. Por eso `informar`
nunca ve un `Saldo` nuevo con un `Movimientos` viejo. A esto se le llama
**publicación atómica**, y la vas a encontrar en todo el resto del tutorial.

## Oleadas: cómo avanza un programa

Los procesos no corren todo el tiempo: corren en **oleadas**. El runtime espera
a que pase algo de afuera (un tick, y más adelante una línea, una tecla o un
mensaje de red) y entonces empieza una oleada:

1. corren los procesos que ese evento activó;
2. si publicaron cambios, corren los procesos que reaccionan a esos cambios
   (`changed`), y así en cadena;
3. cuando ya no queda ningún proceso activado, la oleada termina y el runtime
   espera el siguiente evento.

Cada evento de afuera tiene **su propia oleada**: un tick y una línea, o dos
líneas, nunca se juntan en una sola, aunque lleguen casi al mismo tiempo. Y el
siguiente evento no se atiende hasta que la oleada anterior terminó. La única
excepción son los ticks que vencen en el mismo instante, como dos `tick(10ms)`
que arrancaron juntos: esos comparten oleada (capítulo 9).

En el ejemplo del banco, cada tick empieza una oleada: corre `mover`, publica
`Saldo` y `Movimientos`, eso activa a `informar`, que imprime, y la oleada
termina. Por eso se imprime una línea por movimiento, sin saltearse ninguno. Al
terminar `init` hay una primera oleada, la de los datos recién cargados: es la
que muestra el movimiento 0.

Dentro de una oleada, un proceso que lee un dato siempre corre después del que
lo escribe, para ver el valor nuevo. En el capítulo 9 verás cómo el compilador
arma ese orden y qué procesos de una oleada corren a la vez.

Para ver las oleadas de un programa mientras corre, usa la variable de entorno
`DUNA_TRACE=1`. Por cada oleada, el programa muestra qué la empezó, qué procesos
corrieron y qué datos cambió cada uno, y debajo, lo que imprimió cada proceso. Con
el banco:

```text
$ DUNA_TRACE=1 dunac run banco.duna
── oleada 1: init
   nivel 1  informar
movimiento 0: saldo 100
── oleada 2: tick mover
   nivel 0  mover  cambia: Saldo, Movimientos
   nivel 1  informar
movimiento 1: saldo 125
...
```

La traza va a la salida de errores, así que no se mezcla con la salida del
programa si la rediriges a un archivo. El nivel de cada proceso es su lugar en el
orden de la oleada: lo vas a ver en el capítulo 9.

## init también puede poner valores

Después de cargar una arena, `init` puede darle a sus datos valores distintos de
los iniciales:

```duna
arena Config {
    data Nombre: string = "sin nombre"
    data Veces:  int = 1
}

process saludar
    on   changed(Veces)
    read Nombre, Veces
= {
    print(range(Veces) |> map(i => "hola, {Nombre}"))
    exit()
}

init {
    load Config
    Nombre = "Ana"
    Veces = 2
    start saludar
}
```

```salida
["hola, Ana", "hola, Ana"]
```

`init` no puede usar un dato antes de cargar su arena: el compilador lo
comprueba.

## Cuándo termina un programa

Un programa termina con `exit()` (o `exit(código)`), o solo, cuando ya no queda
nada por hacer: ningún proceso pendiente, ningún `tick` activo y ninguna
entrada por leer. Un proceso se puede detener con `stop nombre`, desde `init` o
desde otro proceso.

## Ejercicios

1. Haz un temporizador de cuenta regresiva: un dato `Quedan` que empieza en 5,
   un proceso que lo baja cada 10 ms y otro que lo muestra; al llegar a 0
   imprime `¡despegue!` y termina.
   ([solución](soluciones/07-cuenta-regresiva.duna))
2. Agrega al contador de este capítulo un dato `Pares` que cuente cuántos
   valores pares tomó `Contador`, actualizado por un tercer proceso que reacciona
   a `changed(Contador)`. Muestra los dos al final.
   ([solución](soluciones/07-pares.duna))

Siguiente: [Eventos](08-eventos.md).
