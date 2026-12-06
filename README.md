# Duna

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

## Por dónde empezar

- **[Tutorial: Duna de cero a experto](tutorial/README.md)**: 15 capítulos con
  ejercicios, desde el primer `print` hasta un juego de la vida en paralelo.
- **[La biblia de Duna](BIBLIA.md)**: la referencia completa (el lenguaje, la
  biblioteca, gráficos, GPU, paralelismo, memoria, herramientas y cómo está hecho).
- **[Ejemplos](examples/)**: desde `hola.duna` hasta Bastión, un juego de disparos
  en 3D (`examples/bastion`, y `bastion_gpu` con la tarjeta gráfica).
- [docs/diseno.md](docs/diseno.md): el documento de diseño original. [docs/playtest.md](docs/playtest.md):
  la guía para probar Duna y contar qué falló.

## Instalación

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
| `dunac lsp`                   | servidor LSP para el editor (ver `editores/`)   |

Todos los comandos y opciones: [BIBLIA.md](BIBLIA.md#comandos).

## Android

Dos apps al estilo de LÖVE: un **ejecutor** (corre programas `.duna` con ventanas,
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
- `dunac run --live` en Windows.
- Ampliar el dialecto MLIR más allá de las tuberías puras sobre `range`.

## Licencia

Licencia mixta (ver [LICENSE](LICENSE)):

- **MPL-2.0**: el compilador y el IDE (`src/`, `mlir/`, `android/ide/`).
- **Apache-2.0**: el runtime, la biblioteca estándar y el ejecutor de Android
  (`runtime/`, `lib/`, `android/ejecutor/`), más el código de los ejemplos, las
  pruebas y las herramientas.
- **CC-BY-4.0**: los textos (este README, la biblia, el tutorial y las guías).

Los programas que escribas en Duna son tuyos: el runtime que llevan adentro es
Apache-2.0, sin copyleft.
