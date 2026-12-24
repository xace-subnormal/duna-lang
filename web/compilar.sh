#!/bin/sh
# Arma la página de Duna en build/web/sitio, con el playground:
#   dunac.wasm     el compilador (el frontend de src/, sin LLVM)
#   duna_rt.wasm   el runtime de siempre (runtime/), con web/wasm/sdl_web.c en vez de SDL3
#   archivos.json  la biblioteca estándar, los paquetes y los ejemplos
#   y lo que está en web/sitio
#
#   web/compilar.sh
#   WASI_SDK=carpeta      el wasi-sdk (https://github.com/WebAssembly/wasi-sdk), con su clang
#   WASI_SYSROOT=carpeta  solo su sysroot, con el clang del sistema (y WASI_RT, su
#                         libclang_rt.builtins.a)
set -eu
cd "$(dirname "$0")/.."
if [ -n "${WASI_SDK:-}" ]; then
    CLANG=$WASI_SDK/bin/clang LD=$WASI_SDK/bin/wasm-ld NM=$WASI_SDK/bin/llvm-nm
    SR=$WASI_SDK/share/wasi-sysroot
    RT=$(find "$WASI_SDK" -path '*wasm32-unknown-wasip1/libclang_rt.builtins.a' | head -n 1)
else
    CLANG=${CLANG:-clang} LD=${WASM_LD:-wasm-ld} NM=${LLVM_NM:-llvm-nm}
    SR=${WASI_SYSROOT:?falta WASI_SDK o WASI_SYSROOT} RT=${WASI_RT:?falta WASI_RT}
fi
[ -f "$RT" ] || { echo "no encuentro libclang_rt.builtins.a para wasm32-wasip1" >&2; exit 1; }
L=$SR/lib/wasm32-wasip1
O=build/web/obj
S=build/web/sitio
mkdir -p "$O/c" "$O/rt" "$S"
# Las excepciones de WebAssembly 3 (try_table): las bibliotecas de wasi-sdk vienen así, y
# un navegador rechaza un módulo que las mezcle con las "legacy" (Node, no).
EH="-mllvm -wasm-use-legacy-eh=false"
N=$(getconf _NPROCESSORS_ONLN)

# ---- el compilador (un .o se rehace si cambió su .cpp o algún encabezado de src/)
cat > "$O/c.sh" <<FIN
f=\$1; o=$O/c/\$(basename "\$f" .cpp).o
[ -f "\$o" ] && [ -z "\$(find "\$f" src/*.h src/*.inc web/wasm web/compilar.sh -newer "\$o" | head -n 1)" ] && exit 0
exec "$CLANG" --driver-mode=g++ --target=wasm32-wasip1 --sysroot="$SR" -Oz -std=c++17 -Wno-format-security -fno-rtti -fwasm-exceptions $EH \\
    -nostdinc++ -isystem "$SR/include/wasm32-wasip1/eh/c++/v1" -isystem web/wasm/compat -c "\$f" -o "\$o"
FIN
ls src/*.cpp web/wasm/dunac_web.cpp | grep -vE '/(main|jit|dist|vivo|mlir|sistema)\.cpp$' | xargs -P "$N" -n 1 sh "$O/c.sh"
"$LD" -L"$L/eh" -L"$L" "$L/crt1-reactor.o" "$O"/c/*.o -lc++ -lc++abi -lunwind -lc "$RT" -o "$S/dunac.wasm" \
    --entry=_initialize --export=malloc --export=free -z stack-size=8388608 --stack-first --gc-sections --strip-all

# ---- el runtime
CF="--target=wasm32-wasip1 --sysroot=$SR -O2 -std=c11 -Wall -Wextra -Wno-format-security -mllvm -wasm-enable-sjlj $EH"
for f in duna_rt ventana sandstorm; do
    # shellcheck disable=SC2086
    "$CLANG" $CF -DDUNA_JIT -Dmain=duna_rt_main -D_WASI_EMULATED_SIGNAL -D_WASI_EMULATED_GETPID \
        -D_WASI_EMULATED_PROCESS_CLOCKS -isystem web/wasm/compat -include duna_web.h -c "runtime/$f.c" -o "$O/rt/$f.o"
done
# shellcheck disable=SC2086
"$CLANG" $CF -c web/wasm/sdl_web.c -o "$O/rt/sdl_web.o"
# Lo que llama el programa: los duna_* y las funciones matemáticas, que son las mismas
# de musl que usa el resto (LLVM las llama igual en un ejecutable).
MAT="sin cos tan asin acos atan atan2 sinh cosh tanh exp exp2 log log2 log10 pow fmod round hypot cbrt
     sinf cosf tanf asinf acosf atanf atan2f expf logf log2f log10f powf fmodf roundf hypotf"
E=$({ "$NM" -g --defined-only "$O"/rt/duna_rt.o "$O"/rt/ventana.o "$O"/rt/sandstorm.o | awk '$2 == "T" && $3 ~ /^duna_/ { print $3 }'
      printf '%s\n' $MAT; } | sort -u | sed 's/^/--export=/')
# shellcheck disable=SC2086
"$LD" -L"$L" "$L/crt1-reactor.o" "$O"/rt/*.o -lsetjmp -lwasi-emulated-signal -lwasi-emulated-getpid \
    -lwasi-emulated-process-clocks -lm -lc "$RT" -o "$S/duna_rt.wasm" --entry=_initialize --export=malloc --export=free \
    --export=__stack_pointer $E --export-table --growable-table -mllvm -wasm-enable-sjlj -mllvm -wasm-use-legacy-eh=false \
    -z stack-size=8388608 --stack-first --gc-sections --strip-all

cp -r web/sitio/. "$S/"
python3 -I web/archivos.py "$S"
# GitHub Pages deja cada archivo 10 minutos en el caché del navegador. Con la versión en
# la dirección, una página nueva nunca usa un archivo de la anterior.
V=$(cat "$S"/*.js "$S"/*.css "$S"/*.html "$S"/*.wasm "$S"/archivos.json | sha256sum | cut -c 1-10)
for n in $(cd "$S" && ls ./*.js ./*.css ./*.wasm ./*.json ./*.svg | sed 's|^\./||'); do
    sed -i "s#\([\"']\)\(\./\)\{0,1\}$n\([\"']\)#\1\2$n?v=$V\3#g" "$S"/*.js "$S/index.html"
done
ls -la "$S"
