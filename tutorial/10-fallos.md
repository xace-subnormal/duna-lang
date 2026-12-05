# 10. Fallos y supervisor

Un proceso puede fallar: por un `error(...)`, por un `try` sobre algo que
falló, o por un **pánico**, como un índice fuera de rango o una división entre
cero. En Duna, un fallo detiene la activación de ese proceso, nunca el programa
entero sin aviso, y `init` decide qué hacer después.

## Un fallo no publica nada

Recuerda la publicación atómica del capítulo 7: un proceso publica sus cambios
al terminar. Si falla antes, **no publica nada**: los demás procesos siguen
viendo los datos como estaban. Lo que sí queda es lo que ya imprimió y los
`start` o `stop` que ya hizo.

```duna
fn retirar(stock: int, n: int) !int =
    if n > stock { error("no hay stock para {n}") } else { stock - n }

arena Almacen {
    data Pedido:      int = 0
    data Stock:       int = 10
    data Despachados: int = 0
    data Paso:        int = 0
}

process recibir
    on     tick(10ms)
    update Paso
    write  Pedido
= {
    let pedidos = [3, 50, 4]
    Pedido = pedidos[Paso]
    Paso = Paso + 1
    if Paso == len(pedidos) { stop recibir }
}

process despachar
    on     each(Pedido)
    update Stock, Despachados
= if Pedido > 0 {
    Despachados = Despachados + 1
    Stock = try retirar(Stock, Pedido)
    print("despacho {Pedido}: quedan {Stock}")
}

process informe
    on   changed(Paso)
    read Paso, Stock, Despachados
= if Paso == 3 {
    print("stock {Stock}, despachados {Despachados}")
}

init {
    load Almacen
    start recibir
    start despachar on error continue
    start informe
}
```

```salida
despacho 3: quedan 7
error en tiempo de ejecución (proceso 'despachar'): línea 2: no hay stock para 50; el proceso sigue activo
despacho 4: quedan 3
stock 3, despachados 2
```

Fíjate en `Despachados`: el pedido de 50 lo incrementó antes de fallar, pero
como la activación falló, ese cambio no se publicó. Al final hay 2 despachados,
los que de verdad salieron. No hace falta deshacer nada a mano.

## El supervisor

`init` dice qué hacer con cada proceso que falla, al iniciarlo:

| En init | Si el proceso falla |
|---|---|
| `start p` | se detiene; el programa sigue y, al terminar, sale con código 101 |
| `start p on error continue` | sigue activo: su próxima activación corre normal |
| `start p on error exit` | el programa termina |

¿Cuál elegir?

- `stop` (el valor por defecto) si un fallo significa un error de programación:
  mejor detener ese proceso que seguir con datos dudosos.
- `continue` si el proceso atiende cosas que pueden venir mal desde afuera, como
  una línea mal escrita o un mensaje de red, y debe seguir con las siguientes.
- `exit` si el programa no tiene sentido sin ese proceso.

Es la misma idea que los supervisores de Erlang. Allí funciona porque los
procesos no comparten memoria; en Duna, porque un proceso que falla no deja nada
a medias.

## Pánicos

Los errores que nadie espera, como leer fuera de un slice, también hacen fallar
la activación, con el proceso y la línea:

```duna
arena Lista {
    data Posicion: int = 0
}

process leer
    on     tick(10ms)
    update Posicion
= {
    let xs = [10, 20, 30]
    print("posición {Posicion}: {xs[Posicion]}")
    Posicion = Posicion + 1
}

init {
    load Lista
    start leer
}
```

```salida
posición 0: 10
posición 1: 20
posición 2: 30
error en tiempo de ejecución (proceso 'leer'): línea 10: índice 3 fuera de rango (el slice tiene 3 elementos); el proceso se detiene
```

Con la política por defecto, `leer` se detiene. Como era el único proceso con
`tick`, el programa termina, con código 101 para avisar que algo falló.

## Cuidado con continue y tick

Un proceso con `tick` y `on error continue` que falla siempre por la misma razón
fallará en cada tick, para siempre. Y como sus escrituras se descartan al
fallar, un contador que debería cortar los reintentos tampoco avanza. Si un
fallo puede repetirse, guarda el estado del reintento en un proceso que no
falle, o usa `stop`.

## Ejercicios

1. Cambia `start despachar on error continue` por `start despachar` en el
   ejemplo del almacén. ¿Qué pedidos se despachan ahora? ¿Con qué código termina
   el programa? (Mira `echo $?` después de correrlo).
   ([solución](soluciones/10-stop.duna))
2. Un proceso recibe con `each` una lista de textos (`"10"`, `"x"`, `"25"`...) y
   suma los que son números. Haz que falle con `try` ante un texto inválido y
   que, gracias al supervisor, la suma ignore solo ese.
   ([solución](soluciones/10-suma-segura.duna))

Siguiente: [El mundo exterior](11-mundo-exterior.md).
