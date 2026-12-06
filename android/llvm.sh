#!/bin/sh
# Compila las bibliotecas estáticas de LLVM para aarch64-android (solo lo que usa
# dunac: el núcleo, los pases, el backend AArch64 y el JIT ORC) y las instala en
# $LLVM_ANDROID. Usa cmake y ninja del sistema, el clang del NDK por los envoltorios
# de android/bin y el llvm-tblgen del sistema (tiene que ser la misma versión).
set -eu
d=$(cd "$(dirname "$0")" && pwd)
. "$d/config.sh"
v=$(llvm-tblgen --version | sed -n 's/.*LLVM version \([0-9.]*\).*/\1/p')
[ "$v" = "$LLVM_VERSION" ] || { echo "llvm-tblgen es $v; hace falta $LLVM_VERSION" >&2; exit 1; }
[ -d "$LLVM_SRC" ] || { echo "falta el código de LLVM en $LLVM_SRC (ver android/README.md)" >&2; exit 1; }
b="$ANDROID_TOOLCHAIN/build-llvm-android"
cmake -S "$LLVM_SRC" -B "$b" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
    -DCMAKE_C_COMPILER="$d/bin/aarch64-clang" -DCMAKE_CXX_COMPILER="$d/bin/aarch64-clang++" \
    -DCMAKE_AR="$(command -v llvm-ar)" -DCMAKE_RANLIB="$(command -v llvm-ranlib)" \
    -DCMAKE_INSTALL_PREFIX="$LLVM_ANDROID" \
    -DLLVM_HOST_TRIPLE=aarch64-linux-android$ANDROID_API \
    -DLLVM_TARGETS_TO_BUILD=AArch64 \
    -DLLVM_TABLEGEN="$(command -v llvm-tblgen)" -DLLVM_NATIVE_TOOL_DIR="$(dirname "$(command -v llvm-tblgen)")" \
    -DLLVM_ENABLE_RTTI=ON -DLLVM_ENABLE_BACKTRACES=OFF -DHAVE_BACKTRACE=0 \
    -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_LIBEDIT=OFF \
    -DLLVM_ENABLE_TERMINFO=OFF -DLLVM_ENABLE_LIBPFM=OFF -DLLVM_ENABLE_BINDINGS=OFF \
    -DLLVM_BUILD_TOOLS=OFF -DLLVM_BUILD_UTILS=OFF -DLLVM_INCLUDE_TOOLS=ON \
    -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_INCLUDE_DOCS=OFF -DLLVM_INCLUDE_UTILS=OFF \
    -DLLVM_TOOL_LTO_BUILD=OFF -DLLVM_TOOL_REMARKS_SHLIB_BUILD=OFF
ninja -C "$b" install-llvm-libraries install-llvm-headers
echo "LLVM para Android en $LLVM_ANDROID"
