#!/bin/sh
# Camino MLIR: dunac mlir → duna-opt (fusión y bajada a scf.parallel) → LLVM, en
# secuencial y con OpenMP; los resultados deben coincidir con dunac run.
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
for f in tests/mlir/*.duna; do
    n=$(basename "$f" .duna)
    want=$(timeout 60 ./build/dunac run "$f") || { echo "FALLA: dunac run $f"; fail=1; continue; }
    ./build/dunac mlir "$f" > "$tmp/$n.mlir" || { fail=1; continue; }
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
            "$B/clang" -O2 -w "tests/mlir/${n}_driver.c" "$tmp/$n.$modo.ll" -o "$tmp/$n.$modo" $libs -lm || { echo "FALLA: $n ($modo) no compila"; fail=1; continue; }
        got=$(OMP_NUM_THREADS=4 "$tmp/$n.$modo")
        if python3 -I -c '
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
[ $fail = 0 ] && echo "camino MLIR: los resultados coinciden"
exit $fail
