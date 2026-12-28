#!/bin/sh
# Busca carreras de datos en el runtime y en el código generado, dentro de un
# entorno glibc (tests/glibc/preparar.sh), donde ThreadSanitizer y Helgrind
# funcionan bien. Cada herramienta se valida con un control que debe fallar.
export DUNA_LANG=en  # los mensajes, en inglés
cd "$(dirname "$0")/.." || exit 1
G=tests/glibc/en-glibc.sh
$G true || exit 1
LLVM_BIN=$(${LLVM_CONFIG:-llvm-config} --bindir)
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
printf '#!/bin/sh\nexec %s/%s gcc "$@"\n' "$PWD" "$G" > "$tmp/cc" && chmod +x "$tmp/cc"
fail=0
ok()  { echo "  ok   $1"; }
bad() { echo "  MAL  $1"; fail=1; }
tsan_warnings() { DUNA_THREADS=4 timeout 300 $G "$1" < /dev/null 2>&1 >/dev/null | grep -c "WARNING: ThreadSanitizer"; }

# Runtime normal y runtime roto a propósito (sin los mutex de las arenas).
sed -e '/^ *mu_lock(&arena_mu\[[a-z]*\]);$/d' -e '/^ *mu_unlock(&arena_mu\[[a-z]*\]);$/d' runtime/duna_rt.c > "$tmp/roto.c"
[ "$(grep -c 'mu_lock(&arena_mu' "$tmp/roto.c")" = 0 ] || { echo "el control no pudo quitar los mutex de las arenas"; exit 1; }
# El runtime es el núcleo más la ventana y la GPU (ver el Makefile), unidos en un objeto.
for v in tsan:-fsanitize=thread hg:-DDUNA_HELGRIND; do
    f=${v#*:} k=${v%%:*}
    $G gcc -O1 -g -std=c11 $f -c runtime/ventana.c -o "$tmp/ventana_$k.o" || exit 1
    $G gcc -O1 -g -std=c11 $f -c runtime/sandstorm.c -o "$tmp/sandstorm_$k.o" || exit 1
    $G gcc -O1 -g -std=c11 $f -Iruntime -c runtime/duna_rt.c -o "$tmp/nucleo_$k.o" || exit 1
    $G gcc -O1 -g -std=c11 $f -Iruntime -c "$tmp/roto.c" -o "$tmp/nroto_$k.o" || exit 1
    $G gcc -r -nostdlib "$tmp/nucleo_$k.o" "$tmp/ventana_$k.o" "$tmp/sandstorm_$k.o" -o "$tmp/rt_$k.o" || exit 1
    $G gcc -r -nostdlib "$tmp/nroto_$k.o" "$tmp/ventana_$k.o" "$tmp/sandstorm_$k.o" -o "$tmp/roto_$k.o" || exit 1
done

echo "ThreadSanitizer (runtime y código generado instrumentados, 4 hilos):"
for f in examples/*.duna tests/hilos/*.duna; do
    n=$(basename "$f" .duna)
    # Solo los ejemplos que terminan solos (los que tienen salida esperada; chat espera conexiones).
    case "$f" in examples/*) [ -f "tests/salidas/$n.txt" ] || continue ;; esac
    sed 's/30_000_000/2_000_000/' "$f" > "$tmp/$n.duna"   # paralelo.duna, más corto
    DUNA_RT="$tmp/rt_tsan.o" DUNA_CC="$tmp/cc" ./build/dunac build --tsan "$tmp/$n.duna" -o "$tmp/$n" || exit 1
    w=$(tsan_warnings "$tmp/$n")
    [ "$w" = 0 ] && ok "$n" || bad "$n: $w avisos"
done
DUNA_RT="$tmp/roto_tsan.o" DUNA_CC="$tmp/cc" ./build/dunac build --tsan tests/hilos/estres.duna -o "$tmp/roto" || exit 1
w=$(tsan_warnings "$tmp/roto")
[ "$w" != 0 ] && ok "control: runtime roto detectado ($w avisos)" || bad "control: no detectó el runtime roto"
# Control del código generado: forzar al mismo nivel dos procesos que comparten un dato.
./build/dunac ir tests/hilos/carrera.control > "$tmp/c.ll" || exit 1
sed -i -e 's/^@duna_proc_level = constant \[2 x i64\] \[i64 0, i64 1\]/@duna_proc_level = constant [2 x i64] [i64 0, i64 0]/' \
       -e 's/^\(define .*\)) {$/\1) sanitize_thread {/' "$tmp/c.ll"
"$LLVM_BIN/opt" -O2 "$tmp/c.ll" | "$LLVM_BIN/opt" -passes='tsan-module,function(tsan)' -o "$tmp/c.bc" &&
    "$LLVM_BIN/llc" -filetype=obj -relocation-model=pic "$tmp/c.bc" -o "$tmp/c.o" &&
    "$tmp/cc" "$tmp/c.o" "$tmp/rt_tsan.o" -o "$tmp/carrera" -pthread -lm -ldl -fsanitize=thread || exit 1
w=$(tsan_warnings "$tmp/carrera")
[ "$w" != 0 ] && ok "control: procesos mal planificados detectados ($w avisos)" || bad "control: no detectó la carrera entre procesos"

echo "Helgrind (runtime; pending se marca como atómico, Helgrind no entiende C11 atomics):"
hg() { DUNA_THREADS=4 timeout 600 $G valgrind --tool=helgrind --fair-sched=yes "$1" < /dev/null 2>&1 >/dev/null |
       sed -n 's/.*ERROR SUMMARY: \([0-9]*\) errors.*/\1/p'; }
for n in estres orden fallos textos paralelo_interno soa_paralelo pesado; do
    DUNA_RT="$tmp/rt_hg.o" DUNA_CC="$tmp/cc" ./build/dunac build tests/hilos/$n.duna -o "$tmp/hg_$n" || exit 1
    e=$(hg "$tmp/hg_$n")
    [ "$e" = 0 ] && ok "$n" || bad "$n: $e errores"
done
DUNA_RT="$tmp/roto_hg.o" DUNA_CC="$tmp/cc" ./build/dunac build tests/hilos/estres.duna -o "$tmp/hg_roto" || exit 1
e=$(hg "$tmp/hg_roto")
[ "$e" != 0 ] && ok "control: runtime roto detectado ($e errores)" || bad "control: no detectó el runtime roto"

[ $fail = 0 ] && echo "sin carreras de datos" || echo "HAY PROBLEMAS"
exit $fail
