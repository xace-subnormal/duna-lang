# 8. Eventos

Un proceso se activa con un **trigger**. Ya conoces `tick` y `changed`; en este
capítulo están todos, y la diferencia entre reaccionar a un estado y reaccionar
a cada evento.

| Trigger | Se activa |
|---|---|
| `tick(100ms)`, `tick(1s)` | periódicamente |
| `changed(Dato)` | cuando el dato cambia de valor |
| `each(Dato)` | una vez por cada valor publicado, en orden, aunque se repita |
| `when(condición)` | cuando la condición pasa de falsa a verdadera |

`changed` y `tick` se pueden combinar separados por comas: `on changed(A),
changed(B)` se activa cuando cambia cualquiera de los dos.

## changed o each

`changed` sirve para **estado**: le interesa el valor actual. Si el dato se
publica con el mismo valor, no se activa; y si cambia varias veces en la misma
oleada (capítulo 7) antes de que el proceso corra, corre una sola vez con el
último valor.

`each` sirve para **eventos**: le interesa cada valor publicado, aunque se
repita. Los valores esperan en una cola hasta que el proceso los atiende.

```duna
arena Caja {
    data Pago: int = 0
    data Paso: int = 0
}

process cobrar
    on     tick(10ms)
    update Paso
    write  Pago
= {
    let pagos = [5, 5, 20]
    Pago = pagos[Paso]
    Paso = Paso + 1
    if Paso == len(pagos) { stop cobrar }
}

process estado
    on   changed(Pago)
    read Pago
= print("changed ve", Pago)

process eventos
    on   each(Pago)
    read Pago
= print("    each ve", Pago)

init {
    load Caja
    start cobrar
    start estado
    start eventos
}
```

```salida
changed ve 0
    each ve 0
changed ve 5
    each ve 5
    each ve 5
changed ve 20
    each ve 20
```

El segundo pago de 5 es un pago nuevo, pero el dato no cambió de valor: `each`
lo ve y `changed` no. Si cada pago debe sumarse a la caja, el proceso que suma
tiene que usar `each`, o perdería pagos. Cuando `cobrar` termina su lista, se
detiene a sí mismo con `stop cobrar`; sin ticks ni nada pendiente, el programa
termina solo.

## when

`when(condición)` se activa cuando la condición se vuelve verdadera, no
mientras lo es:

```duna
arena Tanque {
    data Nivel: int = 0
}

process llenar
    on     tick(10ms)
    update Nivel
= if Nivel < 6 { Nivel + 1 } else { Nivel }

process alarma
    on   when(Nivel >= 4)
    read Nivel
= print("¡alarma! nivel", Nivel)

process fin
    on   when(Nivel == 6)
    read Nivel
= {
    print("lleno")
    exit()
}

init {
    load Tanque
    start llenar
    start alarma
    start fin
}
```

```salida
¡alarma! nivel 4
lleno
```

El nivel pasa por 4, 5 y 6, y la condición `Nivel >= 4` es verdadera en los tres,
pero `alarma` corre una sola vez: cuando la condición pasó de falsa a
verdadera.

La condición se vuelve a mirar solo cuando cambia alguno de los datos que lee.
Por eso una condición sin datos, como `when(true)`, nunca activa al proceso, y el
compilador lo avisa: «la condición de when no lee ningún dato, así que 'p' nunca
se va a activar». Para que un proceso corra seguido, usa `tick`.

## Un proceso no se despierta a sí mismo

`llenar` escribe `Nivel` y la condición de `alarma` lo lee, pero ¿qué pasa con
un proceso que escribe el mismo dato que lo activa? En Duna, un proceso no se
reactiva por sus propias escrituras: `update X` con `on changed(X)` no hace un
bucle infinito.

## Varios escritores

Dos procesos pueden escribir el mismo dato. Nunca corren a la vez: dentro de una
oleada corren en orden fijo, el de su declaración en el archivo, y cada uno ve lo
que escribió el anterior.

```duna
arena Cuenta {
    data Compra: int = 0
    data Saldo:  int = 100
    data Paso:   int = 0
}

process comprar
    on     tick(10ms)
    update Paso
    write  Compra
= {
    let compras = [30, 50, 40]
    Compra = compras[Paso]
    Paso = Paso + 1
    if Paso == len(compras) { stop comprar }
}

// Primer escritor de Saldo: descuenta cada compra.
process cobrar
    on     each(Compra)
    update Saldo
= Saldo - Compra

// Segundo escritor: si el saldo queda negativo, cobra una multa.
process multar
    on     changed(Saldo)
    update Saldo
= if Saldo < 0 { Saldo - 5 } else { Saldo }

process mostrar
    on   changed(Paso)
    read Paso, Saldo
= print("compra {Paso}: saldo {Saldo}")

init {
    load Cuenta
    start comprar
    start cobrar
    start multar
    start mostrar
}
```

```salida
compra 0: saldo 100
compra 1: saldo 70
compra 2: saldo 20
compra 3: saldo -25
```

La tercera compra deja el saldo en -20, y `multar` le resta 5 más. `multar` se
activa con `changed(Saldo)`, el dato que él mismo escribe; como también lo
escribe `cobrar`, el compilador hace que `multar` corra después de él, para ver
lo que escribió.

## Ejercicios

1. Simula un semáforo: un dato `Luz` que pasa por `"verde"`, `"amarillo"` y
   `"rojo"` en cada tick, y un proceso con `when(Luz == "rojo")` que cuente
   cuántas veces se puso en rojo. Termina tras 7 cambios de luz.
   ([solución](soluciones/08-semaforo.duna))
2. En el ejemplo de la caja, agrega un dato `Total` que sume todos los pagos.
   ¿Con qué trigger tiene que activarse el proceso que lo suma para que el total
   sea 30? Pruébalo también con el otro.
   ([solución](soluciones/08-total.duna))

Siguiente: [Orden y paralelismo](09-orden-y-paralelismo.md).
