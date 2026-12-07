#!/bin/sh
# Camino MLIR: dunac mlir → duna-opt (fusión y bajada a scf.parallel) → LLVM, en
# secuencial y con OpenMP; los resultados deben coincidir con dunac run. Primero lo
# seguro (tests/mlir/, sin flags) y después lo experimental (tests/mlir/experimental/,
# con dunac mlir --experimental).
cd "$(dirname "$0")/.." || exit 1
B=$(llvm-config --bindir)
OPT=mlir/duna-opt
[ -x "$OPT" ] || { echo "falta $OPT (make mlir)"; exit 1; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
# Los motivos de lo que el dialecto no representa salen en el idioma de los mensajes.
for l in es en; do
    m=tests/mlir/motivos/motivos
    if DUNA_LANG=$l ./build/dunac mlir $m.duna | grep "^ *//" | diff -u $m.$l - >"$tmp/motivos.diff"; then
        echo "  ok motivos ($l)"
    else
        echo "FALLA: motivos ($l):"; cat "$tmp/motivos.diff"; fail=1
    fi
done
# probar <carpeta> [--experimental]: cada programa por dunac mlir y por dunac run
# debe dar la misma salida, el mismo código de salida y el mismo error.
probar() {
    dir=$1
    flag=$2
    for f in "$dir"/*.duna; do
        n=$(basename "$f" .duna)
        want=$(DUNA_LANG=es timeout 60 ./build/dunac run "$f" 2>"$tmp/$n.want.err")
        wantcode=$?
        [ $wantcode = 0 ] || [ $wantcode = 101 ] || { echo "FALLA: dunac run $f (código $wantcode)"; fail=1; continue; }
        ./build/dunac mlir $flag "$f" > "$tmp/$n.mlir" || { fail=1; continue; }
        if [ -z "$flag" ] && grep -q "duna.experimental" "$tmp/$n.mlir"; then
            echo "FALLA: $n: sin --experimental salió algo experimental"; fail=1
        fi
        antes=$(grep -c "duna.map" "$tmp/$n.mlir")
        despues=$($OPT "$tmp/$n.mlir" --duna-fuse | grep -c "duna.map")
        # La fusión se comprueba en los programas que tienen map tras map.
        if [ "$antes" -ge 2 ]; then
            if [ "$despues" -lt "$antes" ]; then echo "  ok $n (duna-fuse: $antes map → $despues)"; else echo "FALLA: $n: duna-fuse no fusionó"; fail=1; fi
        fi
        for modo in secuencial openmp; do
            if [ $modo = secuencial ]; then
                pases="--duna-fuse --duna-lower --convert-scf-to-cf --convert-to-llvm --reconcile-unrealized-casts"
                libs=""
            else
                pases="--duna-fuse --duna-lower --convert-scf-to-openmp --finalize-memref-to-llvm --convert-scf-to-cf --convert-openmp-to-llvm --convert-to-llvm --reconcile-unrealized-casts"
                libs="-L$(llvm-config --libdir) -lomp -Wl,-rpath,$(llvm-config --libdir)"
            fi
            $OPT "$tmp/$n.mlir" $pases -o "$tmp/$n.$modo.mlir" &&
                "$B/mlir-translate" --mlir-to-llvmir "$tmp/$n.$modo.mlir" -o "$tmp/$n.$modo.ll" &&
                "$B/clang" -O2 -w "$dir/${n}_driver.c" "$tmp/$n.$modo.ll" -o "$tmp/$n.$modo" $libs -lm || { echo "FALLA: $n ($modo) no compila"; fail=1; continue; }
            got=$(OMP_NUM_THREADS=4 "$tmp/$n.$modo" 2>"$tmp/$n.got.err")
            gotcode=$?
            if [ $gotcode != $wantcode ] || ! cmp -s "$tmp/$n.want.err" "$tmp/$n.got.err"; then
                echo "FALLA: $n ($modo): dunac run termina con $wantcode, MLIR con $gotcode:"
                diff "$tmp/$n.want.err" "$tmp/$n.got.err"
                fail=1
            elif python3 -I -c '
import sys
a, b = sys.argv[1].split(), sys.argv[2].split()
ok = len(a) == len(b) and all(abs(float(x) - float(y)) <= 1e-9 * max(1.0, abs(float(x))) for x, y in zip(a, b))
sys.exit(0 if ok else 1)' "$want" "$got"; then
                echo "  ok $n ($modo)"
            else
                echo "FALLA: $n ($modo): dunac run da '$want', MLIR da '$got'"
                fail=1
            fi
        done
    done
}
probar tests/mlir
# Lo experimental (ver BIBLIA.md) solo sale con dunac mlir --experimental.
probar tests/mlir/experimental --experimental
[ $fail = 0 ] && echo "camino MLIR: los resultados coinciden"
exit $fail
