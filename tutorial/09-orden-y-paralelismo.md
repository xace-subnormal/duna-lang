# 9. Orden y paralelismo

En Duna no se crean hilos ni se usan candados. Como cada proceso declara qué lee
y qué escribe, el compilador sabe qué procesos dependen de cuáles, y corre a la
vez los que no se pisan. El resultado es siempre el mismo, con un hilo o con
ocho.

## Un programa con trabajo en paralelo

Un proceso genera un millón de muestras, tres procesos calculan estadísticas
distintas sobre ellas y un quinto las informa:

```duna
fn pesado(i: int) int = range(i % 100) |> fold(i, (a, k) => (a * 31 + k) % 1000003)

arena Datos {
    data Muestras: []int = []
    data Suma:     int = 0
    data Maximo:   int = 0
    data Pares:    int = 0
}

process generar
    on    tick(10ms)
    write Muestras
= {
    stop generar
    range(1000000) |> map(pesado)
}

process sumar
    on    changed(Muestras)
    read  Muestras
    write Suma
= Muestras |> sum

process maximo
    on    changed(Muestras)
    read  Muestras
    write Maximo
= if len(Muestras) == 0 { 0 } else { Muestras |> max }

process pares
    on    changed(Muestras)
    read  Muestras
    write Pares
= Muestras |> filter(x => x % 2 == 0) |> count

process informe
    on   changed(Suma), changed(Maximo), changed(Pares)
    read Suma, Maximo, Pares
= if Suma > 0 {
    print("suma {Suma}, máximo {Maximo}, pares {Pares}")
}

init {
    load Datos
    start generar
    start sumar
    start maximo
    start pares
    start informe
}
```

```salida
suma 500018580612, máximo 1000001, pares 504846
```

`maximo` comprueba que haya muestras porque, al cargarse la arena, `Muestras`
cuenta como publicado y está vacío; el máximo de nada no existe y haría fallar
al proceso. Es un caso típico: piensa siempre en el valor inicial de los datos.

## El plan

`dunac plan` muestra cómo va a correr el programa:

```text
Plan de ejecución: en cada oleada los niveles corren en orden; los procesos
de un mismo nivel no comparten datos escritos y corren en paralelo.

nivel 0
  generar          on tick(10ms)             write Muestras
                   ↳ corre solo: usa stop

nivel 1
  sumar            on changed(Muestras)      read Muestras  write Suma
  maximo           on changed(Muestras)      read Muestras  write Maximo
  pares            on changed(Muestras)      read Muestras  write Pares

nivel 2
  informe          on changed(Suma), changed(Maximo), changed(Pares) read Suma, Maximo, Pares
```

Cada oleada (capítulo 7) recorre el plan nivel por nivel, y en cada nivel corren
los procesos que esa oleada activó. La regla principal es: **si un proceso
escribe un dato que otro lee, va en un nivel anterior**. Los niveles corren en orden, y dentro de un nivel los procesos
no comparten datos escritos, así que corren a la vez en un grupo de hilos.
`sumar`, `maximo` y `pares` leen lo mismo, pero cada uno escribe lo suyo: no se
pisan.

Hay una excepción: los **varios escritores** del capítulo 8. Si dos procesos
escriben el mismo dato (por ejemplo, los dos con `update Saldo`), que uno lea lo
que el otro escribe no decide el orden, porque los dos lo hacen. Corren en el
orden en que están declarados, nunca a la vez, y si uno de ellos se activa con
ese dato (`changed(Saldo)` o `each(Saldo)`), va después de los demás, para ver lo
que escribieron. Por eso en la cuenta del capítulo 8 `multar` va en el nivel
siguiente a `cobrar`.

Algunos procesos corren solos, después de los demás de su nivel: los que usan
`load`, `unload`, `start`, `stop`, `exit` o `unsafe`, porque cambian el programa
entero.

## Las reglas de una oleada

Juntas, para predecir qué pasa en cualquier oleada:

1. **Una oleada, un evento.** La empieza un solo evento de afuera: el fin de
   `init`, una línea, el fin de la entrada, una tecla, un mensaje, una conexión,
   un cuadro de la ventana o un instante de los ticks. El evento siguiente espera
   a que la oleada termine.
2. **Ticks en una grilla.** Un `tick(10ms)` vence a los 10, 20, 30... ms exactos,
   contados desde la oleada en que arrancó el proceso. Los procesos que arrancan
   en la misma oleada (por ejemplo, en `init`) comparten ese punto de partida, así
   que sus ticks coinciden de forma exacta: un `tick(10ms)` y un `tick(20ms)`
   vencen juntos cada 20 ms y corren en la **misma** oleada, y en paralelo si no
   se pisan. Los ticks de instantes distintos nunca se juntan. Esto no depende de
   cuándo despierte el programa, así que cada vez agrupa igual.
3. **Niveles en orden.** La oleada recorre el plan de `dunac plan` nivel por
   nivel, y en cada nivel corren los procesos activados: primero los que pueden ir
   en paralelo, después los que corren solos, en orden de declaración.
4. **Qué activa a un proceso.** `changed(X)`, que `X` se publique con un valor
   distinto del que tenía; `each(X)`, cada valor publicado, aunque se repita
   (corre una vez por valor); `when(cond)`, que la condición pase de falsa a
   verdadera (si ya era verdadera, no vuelve a correr); `tick`, su propio tick.
   Un proceso no se activa con lo que publica él mismo.
5. **Ve lo de los niveles anteriores.** Un proceso trabaja con lo último que se
   publicó: lo que publicaron los niveles anteriores en esta misma oleada, y lo
   demás como quedó en oleadas anteriores.
6. **Una vez por pasada.** Como un proceso que lee un dato va después del que lo
   escribe, lo que activa a un proceso casi siempre ocurre antes de su nivel, y
   cada proceso corre a lo sumo una vez. La excepción es `load`: publica todos
   los datos de la arena y puede despertar a un proceso que va antes en el plan.
   Entonces la oleada da una **segunda pasada** y ese proceso corre en ella. (Los
   ciclos de `unsafe process`, del final de este capítulo, también dan más
   pasadas: la oleada sigue hasta que el ciclo se estabiliza.)
   `dunac plan` lo avisa:

   ```text
   nivel 1
     reiniciar        on changed(Pedidos)       read Pedidos
                      ↳ corre solo: usa load
                      ↳ load Juego despierta a mostrar, que va antes en el plan: corre en una segunda pasada de la oleada
   ```

Con `DUNA_TRACE=1` (capítulo 7) se ve cada una de estas reglas en acción: la
causa de cada oleada, los procesos que corren, los `when` que no corren y por
qué, los que fallan, y las segundas pasadas:

```text
── oleada 4: Line c
   nivel 0  eco  cambia: Pedidos
   nivel 1  reiniciar  cambia: Vidas
   nivel 0  mostrar  (pasada 2)
```

## Determinista

Que corran a la vez no cambia el resultado:

- cada proceso trabaja sobre sus propias copias y publica al terminar, así que
  nadie ve un dato a medio escribir;
- lo que imprimen los procesos de un nivel se guarda aparte y se muestra en el
  orden del plan.

La variable de entorno `DUNA_THREADS` fija la cantidad de hilos. Con
`DUNA_THREADS=1` todo corre en secuencia, y la salida es idéntica. Es la mejor
forma de convencerse: prueba el programa de arriba con 1 y con 8 hilos.

## Paralelismo dentro de un proceso

`generar` calcula un millón de valores con `map`. Cuando una tubería de `map`
recorre 10 000 elementos o más, el runtime la reparte en tramos entre los hilos,
y cada resultado va a su posición: el slice es el mismo con cualquier cantidad
de hilos. En la máquina donde se escribió este tutorial, el programa completo
tarda unos 200 ms con un hilo y unos 50 ms con ocho.

Para que se reparta, las funciones de la tubería no deben tener efectos (como
`print`) y el resultado no debe contener strings ni slices.

## Datos por columnas: soa

Un `[]Particula` guarda cada partícula entera, una tras otra. Si una tubería
solo usa la posición, igual tiene que pasar por encima de los demás campos. Con
`soa`, el dato se guarda por columnas, un arreglo por campo, y las tuberías leen
solo las columnas que usan:

```duna
type Particula { x: float, v: float }

arena Mundo {
    data Ps: soa []Particula = []
}

process mover
    on     tick(10ms)
    update Ps
= {
    Ps = Ps |> map(p => p with { x: p.x + p.v })
    if Ps[0].x >= 3.0 {
        print(Ps |> map(p => p.x) |> sum)
        exit()
    }
}

init {
    load Mundo
    Ps = range(100000) |> map(i => Particula(0.0, 1.0))
    start mover
}
```

```salida
300000.0
```

Los campos de un dato `soa` deben ser números o `bool`. Es una herramienta de
rendimiento: el programa se escribe igual, solo cambia cómo se guardan los
datos en memoria.

## Ciclos

Si `a` escribe lo que lee `b`, y `b` escribe lo que lee `a`, no hay un orden
posible. El compilador lo rechaza y explica el ciclo:

```duna-error
// espera: hay un ciclo entre procesos
arena Pelota {
    data Ida:    int = 0
    data Vuelta: int = 0
}

process a
    on    changed(Vuelta)
    read  Vuelta
    write Ida
= Vuelta + 1

process b
    on    changed(Ida)
    read  Ida
    write Vuelta
= Ida + 1

init {
    load Pelota
    start a
    start b
}
```

A veces un ciclo es justo lo que se quiere, como en un método que se aproxima
paso a paso a una solución. Para eso existe `unsafe process` (capítulo 13).

## Ejercicios

1. Agrega al programa de este capítulo un proceso `minimo` y otro `promedio`.
   Mira con `dunac plan` en qué nivel quedan, y comprueba con `DUNA_THREADS=1` y
   `DUNA_THREADS=8` que la salida no cambia.
   ([solución](soluciones/09-estadisticas.duna))
2. Haz que `informe` escriba un dato `Resumen: string` y que un sexto proceso lo
   imprima. ¿Cuántos niveles tiene ahora el plan?
   ([solución](soluciones/09-resumen.duna))

Siguiente: [Fallos y supervisor](10-fallos.md).
