#!/bin/sh
# Pruebas de dunac: ejemplos (salida esperada), errores de compilación y de ejecución.
cd "$(dirname "$0")/.." || exit 1
DUNAC=./build/dunac
ok=0; fail=0
pass() { ok=$((ok + 1)); }
bad()  { fail=$((fail + 1)); echo "FALLA: $1"; [ -n "$2" ] && printf '%s\n' "$2" | sed 's/^/    /'; }

for f in examples/*.duna; do
    exp="tests/salidas/$(basename "$f" .duna).txt"
    [ -f "$exp" ] || continue
    out=$($DUNAC run "$f" 2>&1)
    if [ "$out" = "$(cat "$exp")" ]; then pass; else bad "$f" "$out"; fi
done

for f in tests/errores/*.duna; do
    want=$(sed -n 's|^// espera: ||p' "$f")
    out=$($DUNAC check "$f" 2>&1)
    if [ $? -ne 0 ] && printf '%s' "$out" | grep -qF "$want"; then pass; else bad "$f" "$out"; fi
done

for f in tests/ejecucion/*.duna; do
    want=$(sed -n 's|^// espera: ||p' "$f")
    out=$($DUNAC run "$f" 2>&1)
    if [ $? -eq 101 ] && printf '%s' "$out" | grep -qF "$want"; then pass; else bad "$f" "$out"; fi
done

echo "$ok bien, $fail mal"
[ "$fail" -eq 0 ]
