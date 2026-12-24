# Duna

**English** · [Español](README.es.md)

A compiled, concurrent language built on **data and reactive processes**: there is
no `main`, only named data and processes that run when the data they read changes.
Since every process declares what it reads and what it writes, the compiler orders
the execution, spreads the work across threads without data races, and catches the
mistakes. **Low level with a lot of help.** It compiles to native code with LLVM, and
opens windows and draws in 2D and 3D (on the GPU too) without leaving the language.

```
// A counter that ticks every 100ms and stops at 5.
arena State {
    data Counter: int = 0
}

process count
    on     tick(100ms)
    update Counter
= Counter + 1

process show
    on changed(Counter)
= {
    print("counter:", Counter)
    if Counter >= 5 { exit() }
}

init {
    load State
    start count
    start show
}
```

**[Try it in your browser](https://xace-subnormal.github.io/duna-lang/)**: the real compiler, with live
errors, a 3D shooter and a forest to edit while you play.

## Install

Linux (x86_64):

```sh
curl -fsSL https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.sh | sh
```

Windows 10 and 11 (in PowerShell):

```powershell
irm https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.ps1 | iex
```

No administrator rights and nothing to compile. Then `dunac jit program.duna` runs a
program. Running the command again updates Duna. `dunac run` and `dunac build` also
need a C compiler (`gcc` or `clang`), and on Linux windows need SDL3.

You can also download it by hand from the
[latest release](https://github.com/xace-subnormal/duna-lang/releases/latest), which has
the Android apps too, or [build it from source](#building-from-source). Where it is
installed and how to remove it: [BIBLIA.md](BIBLIA.md#instalar) (in Spanish).

## Where to start

- **[Tutorial: Duna from zero to expert](tutorial/en/README.md)**: 16 chapters with
  exercises, from the first `print` to a parallel game of life and a 3D game packaged
  to share.
- **[The Duna bible](BIBLIA.md)** (in Spanish): the complete reference (the language,
  the library, graphics, GPU, parallelism, memory, tools and how it is built).
- **[Examples](examples/)**: from `hola.duna` to Bastión, a 3D shooter
  (`examples/bastion`, and `bastion_gpu` on the graphics card), and the forest
  (`examples/forest`): a lumberjack with a skeleton who walks with physics and fells
  trees, with 3D sound and streamed music, made with the 3D engine
  package (`packages/engine`).
- **[Packages](packages/)**: HTTP helpers, the 3D engine, Redis, WebSocket and SQLite,
  added with `dunac pkg add github.com/xace-subnormal/duna-http` (see the
  [bible](BIBLIA.md#paquetes-del-repositorio)).
- [docs/diseno.md](docs/diseno.md): the original design document. [docs/playtest.md](docs/playtest.md):
  the guide for trying Duna out and reporting what broke (both in Spanish).

## Performance

Nine benchmarks with the same algorithm in every language, written the way that is
normal in each one, and the same output byte for byte (the `float` ones too). Total
process time in seconds, best of 3, on an i7-1165G7 (4 cores, 8 threads):

| benchmark | Duna | Duna, 1 thread | C (clang -O2) | Rust | Go | LuaJIT | Python 3 |
|---|---:|---:|---:|---:|---:|---:|---:|
| fib (calls) | 0.082 | 0.082 | 0.083 | 0.079 | 0.159 | 0.243 | 3.45 |
| primos (integers) | 0.060 | 0.211 | 0.211 | 0.212 | 0.348 | 0.216 | 8.13 |
| collatz (branches) | 0.023 | 0.125 | 0.123 | 0.119 | 0.182 | 0.566 | 7.06 |
| mandelbrot (float) | 0.016 | 0.095 | 0.094 | 0.094 | 0.095 | 0.095 | 3.90 |
| nbody (structs) | 0.042 | 0.042 | 0.026 | 0.023 | 0.042 | 0.204 | 2.63 |
| palabras (dictionaries) | 0.465 | 0.457 | 0.376 | 0.278 | 0.147 | 0.277 | 0.75 |
| matriz (slices) | 0.005 | 0.024 | 0.021 | 0.021 | 0.025 | 0.056 | 5.32 |
| texto (building text) | 0.282 | 0.282 | 0.484 | 0.334 | 0.101 | 1.91 | 0.37 |
| reduccion (sum) | 0.027 | 0.068 | 0.067 | 0.073 | 0.092 | 0.101 | 7.82 |

On one thread, Duna keeps up with C and Rust on computation; without changing the
program, it spreads `map` and reductions across threads (the first column). The other
programs are single-threaded, as they are normally written. Where Duna falls behind:
`nbody` (structs of `float`) and dictionaries, which are sorted rather than hash
tables; `palabras` and `texto` also use more memory than C. The full tables, with
memory, compile times and Lua 5.4, and the script to reproduce them are in
[bench/lenguajes](bench/lenguajes/).

## Building from source

You need LLVM 21 or 23 with its development files (`llvm-config` on the PATH), a
C++17 compiler and a C compiler (`cc`, which also links the programs). For windows,
SDL3 (optional: the runtime only loads it when one is opened).

- Void Linux: `sudo xbps-install llvm21 llvm21-devel clang make SDL3`.
- Ubuntu/Debian: LLVM 21 from [apt.llvm.org](https://apt.llvm.org) and
  `make LLVM_CONFIG=llvm-config-21` (this is how GitHub Actions tests it).
- Windows (MSYS2, LLVM 23): see [docs/windows.md](docs/windows.md).
- Android: two apps (see below), or Termux: see [docs/termux.md](docs/termux.md).

```sh
make                                  # builds build/dunac and build/duna_rt.o
./build/dunac run examples/hola.duna  # compiles and runs
make test                             # examples, tests and the tutorial
make install PREFIX=~/.local          # just for your user (~/.local/bin on the PATH)
sudo make install                     # or for everyone, in /usr/local
```

| Command                       | What it does                                    |
|-------------------------------|-------------------------------------------------|
| `dunac run prog.duna`         | compiles and runs                               |
| `dunac build prog.duna -o p`  | builds an executable                            |
| `dunac check prog.duna`       | only checks for errors and warnings             |
| `dunac fmt -w prog.duna`      | formats                                         |
| `dunac lsp`                   | LSP server for your editor (see `editors/`)    |

Error messages come in Spanish or English (`--lang=en`, `DUNA_LANG`, or the system
language). All the commands and options: [BIBLIA.md](BIBLIA.md#comandos).

## Android

Two Android apps: a **runner** (runs `.duna` programs with windows, OpenGL ES and
the touch screen) and an **IDE** (an editor that shows errors as you type, projects,
and the tutorial with every program ready to try). How to build them:
[android/README.md](android/README.md).

## Platforms

Linux (tested with glibc and musl), Windows 10 and 11 (MSYS2) and Android. macOS and
FreeBSD have the code but have not been tested yet. Details:
[BIBLIA.md](BIBLIA.md#plataformas).

## To do

- Test on macOS and FreeBSD (`make test`).
- Test the interactive console, `dunac.exe` and graphics (sandstorm too) on a real
  Windows machine.
- sandstorm: render to a texture, and a second engine on SDL3's GPU API (Vulkan,
  Direct3D 12, Metal).
- `exec` and `dunac run --live` on Windows.
- Publish the packages in `packages/` in repositories of their own.
- Read JSON straight into a struct, and `dunac doc`.

The full list, with what is already there: [docs/madurez.md](docs/madurez.md) (in
Spanish).

## License

Mixed license (see [LICENSE](LICENSE)):

- **MPL-2.0**: the compiler and the IDE (`src/`, `mlir/`, `android/ide/`).
- **Apache-2.0**: the runtime, the standard library, the packages and the Android
  runner (`runtime/`, `lib/`, `packages/`, `android/runner/`), plus the code of the examples, the
  tests and the tools.
- **CC-BY-4.0**: the texts (this README, the bible, the tutorial and the guides).

The programs you write in Duna are yours: the runtime inside them is Apache-2.0,
with no copyleft.
