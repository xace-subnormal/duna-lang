# Duna

[English](README.md) · **Español**

Un lenguaje compilado y concurrente, basado en **datos y procesos reactivos**: no hay
`main`, sino datos con nombre y procesos que se activan cuando cambian los datos que
leen. Como cada proceso declara qué lee y qué escribe, el compilador ordena la
ejecución, reparte el trabajo entre los hilos sin carreras y detecta los errores.
**Bajo nivel con mucha ayuda.** Compila a código nativo con LLVM, y abre ventanas y
dibuja en 2D y 3D (también con la GPU) sin salir del lenguaje.

```
// Un contador que avanza cada 100ms y termina al llegar a 5.
arena Estado {
    data Contador: int = 0
}

process contar
    on     tick(100ms)
    update Contador
= Contador + 1

process mostrar
    on changed(Contador)
= {
    print("contador:", Contador)
    if Contador >= 5 { exit() }
}

init {
    load Estado
    start contar
    start mostrar
}
```

**[Pruébalo en tu navegador](https://xace-subnormal.github.io/duna-lang/)**: el compilador de verdad, con
errores en vivo, un juego de disparos en 3D y un bosque que puedes cambiar mientras juegas.

## Instalar

Linux (x86_64):

```sh
curl -fsSL https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.sh | sh
```

Windows 10 y 11 (en PowerShell):

```powershell
irm https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.ps1 | iex
```

No pide permisos de administrador ni compila nada. Después, `dunac jit programa.duna`
corre un programa. Repetir el comando actualiza Duna. `dunac run` y `dunac build`
necesitan además un compilador de C (`gcc` o `clang`), y en Linux las ventanas necesitan
SDL3.

También puedes descargarla a mano del
[último release](https://github.com/xace-subnormal/duna-lang/releases/latest), que trae
además las apps de Android, o [compilarla desde el código](#compilar-desde-el-código).
Dónde queda y cómo quitarla: [BIBLIA.md](BIBLIA.md#instalar).

## Por dónde empezar

- **[Tutorial: Duna de cero a experto](tutorial/README.md)**: 16 capítulos con
  ejercicios, desde el primer `print` hasta un juego de la vida en paralelo y un juego
  3D empaquetado para compartir.
- **[La biblia de Duna](BIBLIA.md)**: la referencia completa (el lenguaje, la
  biblioteca, gráficos, GPU, paralelismo, memoria, herramientas y cómo está hecho).
- **[Ejemplos](examples/)**: desde `hola.duna` hasta Bastión, un juego de disparos
  en 3D (`examples/bastion`, y `bastion_gpu` con la tarjeta gráfica), y el bosque
  (`examples/forest`): un leñador con esqueleto que camina con física y tala árboles,
  con sonido 3D y música, hecho con el paquete del motor 3D (`packages/engine`).
- **[Paquetes](packages/)**: ayudas para HTTP, el motor 3D, Redis, WebSocket y SQLite,
  que se agregan con `dunac pkg add github.com/xace-subnormal/duna-http` (ver la
  [biblia](BIBLIA.md#paquetes-del-repositorio)).
- [docs/diseno.md](docs/diseno.md): el documento de diseño original. [docs/playtest.md](docs/playtest.md):
  la guía para probar Duna y contar qué falló.

## Rendimiento

Nueve pruebas con el mismo algoritmo en cada lenguaje, escrito como es normal en él,
y la misma salida byte a byte (también las de `float`). Tiempo total del proceso en
segundos, el mejor de 3, en un i7-1165G7 (4 núcleos, 8 hilos):

| prueba | Duna | Duna, 1 hilo | C (clang -O2) | Rust | Go | LuaJIT | Python 3 |
|---|---:|---:|---:|---:|---:|---:|---:|
| fib (llamadas) | 0,082 | 0,082 | 0,083 | 0,079 | 0,159 | 0,243 | 3,45 |
| primos (enteros) | 0,060 | 0,211 | 0,211 | 0,212 | 0,348 | 0,216 | 8,13 |
| collatz (ramas) | 0,023 | 0,125 | 0,123 | 0,119 | 0,182 | 0,566 | 7,06 |
| mandelbrot (float) | 0,016 | 0,095 | 0,094 | 0,094 | 0,095 | 0,095 | 3,90 |
| nbody (structs) | 0,042 | 0,042 | 0,026 | 0,023 | 0,042 | 0,204 | 2,63 |
| palabras (diccionarios) | 0,465 | 0,457 | 0,376 | 0,278 | 0,147 | 0,277 | 0,75 |
| matriz (slices) | 0,005 | 0,024 | 0,021 | 0,021 | 0,025 | 0,056 | 5,32 |
| texto (armar texto) | 0,282 | 0,282 | 0,484 | 0,334 | 0,101 | 1,91 | 0,37 |
| reduccion (suma) | 0,027 | 0,068 | 0,067 | 0,073 | 0,092 | 0,101 | 7,82 |

Con un hilo, Duna va a la par de C y Rust en cálculo; sin cambiar el programa,
reparte los `map` y las reducciones entre los hilos (la primera columna). Los otros
programas son de un hilo, como se escriben normalmente. Donde Duna queda atrás:
`nbody` (structs de `float`) y los diccionarios, que son ordenados y no tablas hash;
`palabras` y `texto` también usan más memoria que C. Las tablas completas, con
memoria, compilación y Lua 5.4, y el script para repetirlas están en
[bench/lenguajes](bench/lenguajes/).

## Compilar desde el código

Hace falta LLVM 21 o 23 con sus archivos de desarrollo (`llvm-config` en el PATH), un
compilador de C++17 y uno de C (`cc`, que también enlaza los programas). Para las
ventanas, SDL3 (opcional: el runtime la carga recién al abrir una).

- Void Linux: `sudo xbps-install llvm21 llvm21-devel clang make SDL3`.
- Ubuntu/Debian: LLVM 21 desde [apt.llvm.org](https://apt.llvm.org) y
  `make LLVM_CONFIG=llvm-config-21` (así lo prueba GitHub Actions).
- Windows (MSYS2, LLVM 23): ver [docs/windows.md](docs/windows.md).
- Android: dos apps (ver abajo), o Termux: ver [docs/termux.md](docs/termux.md).

```sh
make                                  # genera build/dunac y build/duna_rt.o
./build/dunac run examples/hola.duna  # compila y ejecuta
make test                             # ejemplos, pruebas y tutorial
make install PREFIX=~/.local          # solo para tu usuario (~/.local/bin en el PATH)
sudo make install                     # o para todos, en /usr/local
```

| Comando                       | Qué hace                                        |
|-------------------------------|-------------------------------------------------|
| `dunac run prog.duna`         | compila y ejecuta                               |
| `dunac build prog.duna -o p`  | genera un ejecutable                            |
| `dunac check prog.duna`       | solo revisa errores y avisos                    |
| `dunac fmt -w prog.duna`      | formatea                                        |
| `dunac lsp`                   | servidor LSP para el editor (ver `editors/`)   |

Todos los comandos y opciones: [BIBLIA.md](BIBLIA.md#comandos).

## Android

Dos apps para Android: un **ejecutor** (corre programas `.duna` con ventanas,
OpenGL ES y pantalla táctil) y un **IDE** (editor con los errores mientras se
escribe, proyectos y el tutorial con cada programa listo para probar). Cómo
compilarlas: [android/README.md](android/README.md).

## Plataformas

Linux (probado con glibc y musl), Windows 10 y 11 (MSYS2) y Android. macOS y
FreeBSD tienen el código pero falta probarlos. Detalles:
[BIBLIA.md](BIBLIA.md#plataformas).

## Pendiente

- Probar en macOS y FreeBSD (`make test`).
- Probar en un Windows real la consola interactiva, `dunac.exe` y los gráficos
  (también sandstorm).
- sandstorm: dibujar a una textura y un segundo motor sobre
  la API de GPU de SDL3 (Vulkan, Direct3D 12, Metal).
- `exec` y `dunac run --live` en Windows.
- Publicar los paquetes de `packages/` en repositorios propios.
- Leer JSON directo a un struct, y `dunac doc`.

La lista completa, con lo que ya hay: [docs/madurez.md](docs/madurez.md).

## Licencia

Licencia mixta (ver [LICENSE](LICENSE)):

- **MPL-2.0**: el compilador y el IDE (`src/`, `mlir/`, `android/ide/`).
- **Apache-2.0**: el runtime, la biblioteca estándar, los paquetes y el ejecutor de
  Android (`runtime/`, `lib/`, `packages/`, `android/runner/`), más el código de los ejemplos, las
  pruebas y las herramientas.
- **CC-BY-4.0**: los textos (este README, la biblia, el tutorial y las guías).

Los programas que escribas en Duna son tuyos: el runtime que llevan adentro es
Apache-2.0, sin copyleft.
