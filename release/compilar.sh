#!/bin/sh
# Compila el dunac que se publica: con LLVM, la biblioteca de C++ y (cuando están)
# zlib y zstd estáticas, para que corra sin instalar nada. Sirve en Linux (glibc o
# musl) y en MSYS2 UCRT64 (Windows, todo estático).
#
#   release/compilar.sh <versión>        (LLVM_CONFIG=... para otro llvm-config)
set -eu
cd "$(dirname "$0")/.."
ver=${1:-dev}
LLVM_CONFIG=${LLVM_CONFIG:-llvm-config}
CXX=${CXX:-c++}
libs=$($LLVM_CONFIG --link-static --libs core irreader asmparser passes target native orcjit)
# Las bibliotecas del sistema que pide LLVM, en su versión estática si existe.
# libxml2 es de partes de LLVM que dunac no usa.
sys=""
# Se reconocen escritas como -lzstd, -lzstd.dll (MSYS2) o una ruta a libzstd.dll.a.
for l in $($LLVM_CONFIG --link-static --system-libs); do
    case "$l" in
        -l*) b=${l#-l} ;;
        */lib*.a) b=$(basename "$l"); b=${b#lib}; b=${b%.a} ;;
        *) sys="$sys $l"; continue ;;
    esac
    b=${b%.dll}
    case "$b" in
        xml2) ;;
        z|zstd|z3|ffi|edit|tinfo|ncurses|ncursesw)
            a="lib$b.a"
            if [ "$($CXX -print-file-name="$a")" != "$a" ]; then sys="$sys -l:$a"; else sys="$sys -l$b"; fi ;;
        *) sys="$sys $l" ;;
    esac
done
echo "bibliotecas del sistema:$sys"
case "$(uname -s)" in
    MINGW*|MSYS*) ld="-static" ;;
    *) ld="-static-libstdc++ -static-libgcc" ;;
esac
rm -rf build/obj build/dunac build/dunac.exe build/duna_rt.o
make -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)" DUNA_VERSION="$ver" LLVM_CONFIG="$LLVM_CONFIG" \
    LLVM_LIBS="$libs" LLVM_SYSLIBS="$sys" LDFLAGS="$ld"
