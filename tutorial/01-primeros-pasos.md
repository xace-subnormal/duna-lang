# 1. Primeros pasos

En este capítulo instalas `dunac`, corres tu primer programa y conoces las
herramientas que vas a usar en el resto del tutorial.

## Instalar

**La forma más rápida de empezar** es la versión JIT de `dunac`. En Linux:

```sh
curl -fsSL https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.sh | sh
```

Y en Windows, en PowerShell:

```powershell
irm https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.ps1 | iex
```

Con eso corres los programas con `dunac jit programa.duna`, sin instalar nada más.
También puedes descargarla a mano de la [página de
releases](https://github.com/xace-subnormal/duna-lang/releases). Duna es un lenguaje **compilado**: `dunac` convierte los
programas a código de máquina con LLVM, y normalmente a un ejecutable. La versión
JIT hace lo mismo en memoria y corre el código en el acto, así que no necesita un
compilador de C.

Para compilar `dunac` desde el código, Duna necesita LLVM 21 o 23 (con sus archivos de desarrollo), un compilador de
C++17 y uno de C. En Windows, sigue [la guía de Windows](../docs/windows.md), que
instala todo con MSYS2 (LLVM 23); en un teléfono Android, [la guía de
Termux](../docs/termux.md). En Void Linux:

```sh
sudo xbps-install llvm21 llvm21-devel clang make
```

Desde la carpeta del proyecto:

```sh
make                              # compila build/dunac y el runtime
make install PREFIX=~/.local      # instala dunac en ~/.local/bin
```

Comprueba que `~/.local/bin` esté en tu `PATH` y que `dunac` responda.

## El primer programa

Crea `hola.duna`:

```duna
init {
    print("hola, Duna")
}
```

```salida
hola, Duna
```

Y córrelo:

```sh
dunac run hola.duna
```

`dunac run` compila el programa a código nativo y lo ejecuta en un solo paso. Con
la versión JIT, usa `dunac jit hola.duna`: el resultado es el mismo.

`init` es el bloque donde arranca un programa. En Duna no hay `main`: más
adelante verás que `init` solo prepara el programa y que la lógica vive en
**procesos**. Por ahora, en los capítulos 1 a 6, usamos `init` como un lugar
cómodo donde probar cosas.

## print

`print` muestra sus argumentos separados por un espacio y termina con un salto
de línea. Acepta cualquier valor: números, texto, listas...

```duna
init {
    print("dos más dos es", 2 + 2)
    print(10, 2.5, true, [1, 2, 3])
}
```

```salida
dos más dos es 4
10 2.5 true [1, 2, 3]
```

## Comentarios e instrucciones

Los comentarios empiezan con `//` y llegan hasta el final de la línea. Cada
instrucción va en su propia línea; si quieres poner dos en una, sepáralas con `;`.

```duna
// Esto es un comentario.
init {
    print("uno"); print("dos")    // dos instrucciones en una línea
}
```

```salida
uno
dos
```

## Cuando algo está mal

El compilador revisa el programa antes de correrlo. Si escribes mal un nombre,
te lo dice, con la línea y una sugerencia:

```duna-error
// espera: ¿quisiste decir 'print'?
init {
    prnt("hola")
}
```

Si `hola.duna` tiene ese error en la línea 2, la respuesta completa se ve así:

```text
error: no existe la función 'prnt'
 --> hola.duna:2:5
  |
2 |     prnt("hola")
  |     ^
  = ayuda: ¿quisiste decir 'print'?

1 error
```

Acostúmbrate a leer los mensajes enteros: casi siempre dicen qué hacer.

Los mensajes salen en español si tu sistema está en español, y si no, en inglés,
el idioma del lenguaje: las palabras de Duna (`print`, `init`, `let`...) y las de
su biblioteca están en inglés. Para elegirlo a mano, usa `--lang=es` o
`--lang=en`, o la variable `DUNA_LANG`:

```sh
dunac check --lang=en hola.duna     # error: there is no function 'prnt'
```

## Las herramientas

| Comando | Qué hace |
|---|---|
| `dunac run prog.duna` | compila y ejecuta |
| `dunac jit prog.duna` | igual, compilando en memoria, sin enlazar un ejecutable |
| `dunac run --live prog.duna` | igual, y al guardar un cambio sigue con el código nuevo sin perder el estado (experimental, capítulo 14) |
| `dunac build prog.duna -o prog` | genera un ejecutable que puedes copiar y correr sin `dunac` |
| `dunac check prog.duna` | solo revisa errores y avisos, sin compilar (es lo más rápido) |
| `dunac fmt -w prog.duna` | ordena la sangría del archivo (4 espacios por nivel) |
| `dunac plan prog.duna` | muestra el orden en que corren los procesos (capítulo 9) |
| `dunac ir prog.duna` | muestra el código intermedio de LLVM que genera el compilador; con `--opt`, ya optimizado (para curiosos) |
| `--lang=es` o `--lang=en` | el idioma de los mensajes (por omisión, el de tu sistema) |

Para tu editor hay resaltado de sintaxis en `editores/` (Vim y VS Code) y un
servidor de lenguaje, `dunac lsp`, que muestra los errores mientras escribes.

## Ejercicios

1. Escribe un programa que imprima tu nombre en una línea y, en la siguiente,
   el resultado de `365 * 24` con el texto `horas en un año:` delante.
   ([solución](soluciones/01-presentacion.duna))
2. Escribe a propósito `Print` (con mayúscula) en lugar de `print` y lee lo que
   responde el compilador. ¿Qué te sugiere?

Siguiente: [Valores y tipos](02-valores-y-tipos.md).
