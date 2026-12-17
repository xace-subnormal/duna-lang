#!/bin/sh
# Arma el paquete de la versión JIT después de release/compilar.sh:
#   build/release/duna-jit-<versión>-<plataforma>.tar.gz (en Windows, .zip)
# con bin/dunac, lib/duna/ (runtime y biblioteca estándar), los ejemplos, los paquetes, la BIBLIA,
# el LEEME y las licencias. Antes revisa que dunac no dependa de bibliotecas que no
# vienen con el sistema (LLVM, libstdc++...).
#
#   release/empaquetar.sh <versión> <plataforma>   (linux-x86_64-glibc, linux-x86_64-musl, windows-x86_64)
#   LLVM_LICENCIA=<LICENSE.TXT de LLVM>  SDL3_DLL=<SDL3.dll>  SDL3_LICENCIA=<su LICENSE.txt>
set -eu
cd "$(dirname "$0")/.."
ver=$1
plat=$2
n="duna-jit-$ver-$plat"
o="build/release/$n"
rm -rf "$o" "build/release/$n.tar.gz" "build/release/$n.zip"
mkdir -p "$o"
case "$plat" in windows*) exe=.exe ;; *) exe= ;; esac
# Como make install, pero sin make: recompilaría dunac con las opciones de siempre.
mkdir -p "$o/bin" "$o/lib/duna/std"
cp "build/dunac$exe" "$o/bin/"
cp build/duna_rt.o "$o/lib/duna/"
cp lib/*.duna "$o/lib/duna/std/"
cp -r lib/tools "$o/lib/duna/std/"
mkdir -p "$o/lib/duna/packages" && cp -r packages/engine "$o/lib/duna/packages/"  # lo que usan dunac gltf y dunac qoa
strip "$o/bin/dunac$exe"

# Las dependencias: solo las del sistema.
case "$plat" in
    windows*)
        deps=$(objdump -p "$o/bin/dunac$exe" | sed -n 's/.*DLL Name: //p' | tr 'A-Z' 'a-z' | sort -u)
        malas=$(printf '%s\n' "$deps" | grep -Ev '^(kernel32|user32|advapi32|shell32|ole32|oleaut32|uuid|ws2_32|winmm|ntdll|psapi|bcrypt|crypt32|dbghelp|version|shlwapi|msvcrt|ucrtbase|api-ms-win-.*)\.dll$' || true) ;;
    *)
        deps=$(ldd "$o/bin/dunac" 2>&1 || true)
        malas=$(printf '%s\n' "$deps" | grep -Ev 'linux-vdso|ld-linux|ld-musl|libc\.so|libm\.so|libdl\.so|librt\.so|libpthread\.so|^\s*$' || true) ;;
esac
if [ -n "$malas" ]; then
    echo "dunac depende de bibliotecas que no trae el sistema:" >&2
    printf '%s\n' "$malas" >&2
    exit 1
fi

cp -r examples "$o/examples"
cp -r packages "$o/packages"  # el [replace] de los ejemplos apunta a ../../packages
cp -r LICENSE LICENSES BIBLIA.md "$o/"
if [ -n "${SDL3_DLL:-}" ]; then
    cp "$SDL3_DLL" "$o/bin/"
    sdl="trae SDL3.dll en bin/: las ventanas y la GPU (OpenGL 3.3) funcionan sin instalar nada."
    sdl_en="SDL3.dll comes in bin/: windows and the GPU (OpenGL 3.3) work with nothing to install."
else
    sdl="necesitan SDL3 instalado (libSDL3.so.0, el paquete sdl3 de tu distribución) y, para la GPU, OpenGL 3.3."
    sdl_en="they need SDL3 installed (libSDL3.so.0, your distribution's sdl3 package) and, for the GPU, OpenGL 3.3."
fi
sed -e "s|VERSION|$ver|g" -e "s|PLATAFORMA|$plat|g" -e "s|SPEC_SDL_EN|$sdl_en|" -e "s|SPEC_SDL|$sdl|" release/LEEME.md > "$o/LEEME.md"
{
    echo "Duna $ver ($plat): https://github.com/xace-subnormal/duna-lang"
    echo
    echo "dunac lleva adentro LLVM (y la biblioteca de C++ de GCC, con su excepción de"
    echo "biblioteca de ejecución). En Windows, también el runtime de MinGW-w64."
    echo
    echo "======================================================================"
    echo "LLVM (https://llvm.org): Apache-2.0 WITH LLVM-exception"
    echo "======================================================================"
    if [ -n "${LLVM_LICENCIA:-}" ]; then cat "$LLVM_LICENCIA"; else echo "https://github.com/llvm/llvm-project/blob/main/llvm/LICENSE.TXT"; fi
    if [ -n "${SDL3_DLL:-}" ]; then
        echo
        echo "======================================================================"
        echo "SDL3 (https://libsdl.org): zlib"
        echo "======================================================================"
        if [ -n "${SDL3_LICENCIA:-}" ]; then cat "$SDL3_LICENCIA"; else echo "https://github.com/libsdl-org/SDL/blob/main/LICENSE.txt"; fi
    fi
} > "$o/TERCEROS.txt"

# Que el paquete funcione desde su carpeta: corre hola.duna con jit.
out=$("$o/bin/dunac$exe" jit "$o/examples/hola.duna" 2>&1 | tr -d '\r')
[ "$out" = "$(tr -d '\r' < tests/salidas/hola.txt)" ] || { echo "hola.duna no dio lo esperado:" >&2; echo "$out" >&2; exit 1; }

# Y que los ejemplos que usan paquetes los encuentren.
for t in "$o"/examples/*/duna.toml; do
    for f in "$(dirname "$t")"/*.duna; do
        "$o/bin/dunac$exe" check "$f" > "$o.log" 2>&1 || { echo "$f no compila desde el paquete:" >&2; cat "$o.log" >&2; exit 1; }
    done
done
rm -f "$o.log"

cd build/release
case "$plat" in
    windows*) rm -f "$n.zip"; (command -v zip > /dev/null && zip -qr "$n.zip" "$n") || powershell -NoProfile -Command "Compress-Archive -Path '$n' -DestinationPath '$n.zip'" ;;
    *) tar czf "$n.tar.gz" "$n" ;;
esac
ls -la "$n".*
