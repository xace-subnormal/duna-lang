# 13. unsafe y C

Las reglas de Duna protegen: no hay ciclos entre procesos, los índices se
comprueban, no hay punteros. A veces hace falta saltarse una regla, por
rendimiento o para usar una biblioteca de C. Para eso está `unsafe`: un permiso
explícito, escrito en el código y limitado a un bloque o a un proceso.

Para gráficos no hace falta: la ventana, el teclado y el ratón son datos del
sistema (capítulo 14).

La regla de oro: **todo lo que no está dentro de `unsafe` conserva las garantías
del lenguaje**. Si algo raro pasa con la memoria, se empieza buscando esa
palabra.

## Funciones de C

`extern fn` declara una función de C. Los parámetros y el resultado pueden ser
números, `bool` o punteros. Llamarla requiere `unsafe`, porque el compilador no
puede saber qué hace:

```duna
extern fn exp(x: float) float
extern fn pow(base: float, exp: float) float

fn exponencial(x: float) float = unsafe { exp(x) }

init {
    print(exponencial(0.0), unsafe { pow(2.0, 10.0) })
}
```

```salida
1.0 1024.0
```

```duna-error
// espera: 'exp' es una función extern (escrita en C): llamarla requiere unsafe
extern fn exp(x: float) float

init {
    print(exp(0.0))
}
```

Las funciones de libc y libm ya están disponibles. Para otra biblioteca, enlázala
con `-l`: `dunac build programa.duna -lsqlite3 -o programa`.

Una llamada a C ocurre dentro de la oleada del proceso que la hace (capítulo 7), y
la oleada no termina hasta que la función vuelve. Si la función tarda, porque
espera la red, lee un archivo grande o duerme con `sleep`, el programa entero
espera con ella: no corren otros procesos ni se atienden ticks, teclas o líneas
nuevas. Las líneas, teclas y mensajes que llegan mientras tanto no se pierden:
se atienden después, cada uno en su propia oleada. Los ticks, en cambio, no se
acumulan: un `tick(10ms)` trabado 100 ms no corre diez veces seguidas al volver,
sino una sola, y sigue con su ritmo (los detalles están en «Cuando el programa se
atrasa», en el capítulo 9). Para leer de afuera sin trabar el programa están los
datos del sistema del capítulo 11.

## Sin comprobaciones

Dentro de `unsafe { ... }` no se comprueban los índices ni las divisiones entre
cero. Es más rápido, y es responsabilidad tuya que el índice sea válido:

```duna
fn suma_rapida(xs: []float) float =
    range(len(xs)) |> map(i => unsafe { xs[i] }) |> sum

init {
    print(suma_rapida([1.5, 2.5, 3.0]))
}
```

```salida
7.0
```

En la práctica, LLVM suele quitar solo las comprobaciones que puede demostrar
innecesarias, como en este caso. Usa esto solo si mediste que hace falta.

## Punteros

Dentro de `unsafe` hay punteros crudos, `*T`, como en C:

```duna
extern fn malloc(n: int) *u8
extern fn free(p: *u8)

init {
    unsafe {
        let buf: *int = malloc(4 * 8)
        buf[0] = 10
        buf[1] = 20
        buf[2] = buf[0] + buf[1]
        buf[3] = (buf + 2)[0] * 2
        print(as_slice(buf, 4))
        free(buf)
    }
}
```

```salida
[10, 20, 30, 60]
```

- `malloc` devuelve un `*u8`, que se convierte a cualquier `*T`, como `void*` en C.
- `p[i]` lee o escribe; `p + n` avanza `n` elementos.
- `ptr(xs)` da la dirección del primer elemento de un slice, y `as_slice(p, n)`
  mira `n` elementos como un slice.
- `is_null(p)` dice si el puntero es nulo.

Los punteros pueden estar en variables y parámetros, pero nunca en datos, campos
ni slices: así no sobreviven a la activación del proceso que los creó, ni
pueden quedar apuntando a una arena descargada. Para guardar un objeto de una
biblioteca de C (una base abierta, por ejemplo) está `extern type Base`: un tipo que
solo se guarda, se compara y se pasa a funciones `extern`. `Base()` es el nulo.

## Ciclos a propósito: unsafe process

En el capítulo 9 viste que un ciclo entre procesos es un error. Pero algunos
cálculos son justamente un ciclo: mejorar una estimación, medir el error,
volver a mejorar. Si uno de los procesos del ciclo es `unsafe process`, el ciclo
se corta ahí: ese proceso corre primero, con el valor anterior de lo que recibe,
y el runtime repite hasta que los datos dejan de cambiar. Todas esas vueltas
ocurren dentro de una misma oleada: ningún evento de afuera se atiende hasta que
el ciclo se estabiliza.

El método de Newton para la raíz cuadrada de 2:

```duna
arena Calculo {
    data Estimacion: float = 1.0
    data Error:      float = 1.0
    data Vueltas:    int = 0
}

// mejorar → Estimacion → medir → Error → mejorar: un ciclo a propósito.
unsafe process mejorar
    on     changed(Error)
    update Estimacion, Vueltas
= if Error > 0.000000001 {
    Estimacion = (Estimacion + 2.0 / Estimacion) / 2.0
    Vueltas = Vueltas + 1
}

process medir
    on    changed(Estimacion)
    write Error
= abs(Estimacion * Estimacion - 2.0)

process informar
    on   changed(Vueltas)
    read Estimacion, Vueltas
= print("vuelta {Vueltas}: {Estimacion}")

init {
    load Calculo
    start mejorar
    start medir
    start informar
}
```

```salida
vuelta 1: 1.5
vuelta 2: 1.4166666666666665
vuelta 3: 1.4142156862745097
vuelta 4: 1.4142135623746899
```

Cuando el error baja del umbral, `mejorar` deja de cambiar los datos, el ciclo
se estabiliza y el programa termina. Si un ciclo nunca se estabiliza, el runtime
lo detiene con un error en vez de colgarse.

Un proceso que usa `unsafe` corre solo, nunca en paralelo con otros: como no se
sabe qué memoria toca, es la única forma de conservar el determinismo del resto
del programa.

## Ejercicios

1. Declara `extern fn hypot(x: float, y: float) float` (de libm) y escribe una
   función que devuelva la distancia entre los puntos `(x1, y1)` y `(x2, y2)`.
   Pruébala con `(0, 0)`–`(3, 4)` y `(1, 1)`–`(4, 5)`.
   ([solución](soluciones/13-distancia.duna))
2. Con un `unsafe process`, calcula la raíz cúbica de 10 por el método de Newton:
   la estimación siguiente es `(2 * e + 10 / (e * e)) / 3`.
   ([solución](soluciones/13-raiz-cubica.duna))

Siguiente: [Gráficos](14-graficos.md).
