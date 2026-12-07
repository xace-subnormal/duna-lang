# Duna VERSION: versión JIT para PLATAFORMA

**Duna es un lenguaje compilado.** Su forma normal de uso es `dunac build programa.duna`,
que compila con LLVM a un ejecutable nativo, y `dunac run`, que compila y lo ejecuta.

Este paquete es la **versión JIT**: trae `dunac` listo para correr programas
compilándolos en memoria, con **`dunac jit`**, sin instalar nada más (ni LLVM ni un
compilador de C). Es la forma más rápida de empezar. El código se compila igual, a
código de máquina; solo que en memoria, en lugar de a un archivo ejecutable.

```sh
bin/dunac jit examples/hola.duna        # corre un programa
bin/dunac check programa.duna           # solo revisa errores
bin/dunac fmt -w programa.duna          # formatea
bin/dunac --version
```

En Windows: `bin\dunac.exe jit examples\hola.duna`.

- **Ejecutables (`dunac build` y `dunac run`):** también funcionan desde este paquete,
  pero necesitan un compilador de C instalado (`cc`, `gcc` o `clang`; en Windows, el
  gcc de MSYS2 UCRT64), que enlaza el programa con el runtime que trae `lib/duna/`.
- **Ventanas y GPU:** SPEC_SDL
- **Paquetes (`dunac pkg`):** necesitan `git`.
- **Documentación:** `BIBLIA.md` (la referencia) y el tutorial en
  https://github.com/xace-subnormal/duna-lang/tree/main/tutorial

---

# Duna VERSION: JIT build for PLATAFORMA

**Duna is a compiled language.** It is normally used with `dunac build program.duna`,
which compiles it with LLVM into a native executable, and `dunac run`, which compiles
and runs it.

This package is the **JIT build**: `dunac` ready to run programs by compiling them in
memory with **`dunac jit`**, with nothing else to install (no LLVM, no C compiler).
The code is still compiled to machine code, in memory instead of to an executable file.

- **Executables (`dunac build`, `dunac run`):** they work from this package too, but
  need a C compiler (`cc`, `gcc` or `clang`; on Windows, MSYS2 UCRT64's gcc).
- **Graphics windows and GPU:** SPEC_SDL_EN
- **Packages (`dunac pkg`):** need `git`.
- **Docs:** `BIBLIA.md` (in Spanish) and https://github.com/xace-subnormal/duna-lang

Licencias / licenses: `LICENSE`, `LICENSES/` y `TERCEROS.txt` (LLVM, SDL3...).
