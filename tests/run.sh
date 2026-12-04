#!/bin/sh
# Pruebas de dunac: ejemplos (salida esperada), errores de compilación y de ejecución.
cd "$(dirname "$0")/.." || exit 1
DUNAC="timeout 60 ./build/dunac"
ok=0; fail=0
pass() { ok=$((ok + 1)); }
bad()  { fail=$((fail + 1)); echo "FALLA: $1"; [ -n "$2" ] && printf '%s\n' "$2" | sed 's/^/    /'; }

for f in examples/*.duna; do
    exp="tests/salidas/$(basename "$f" .duna).txt"
    [ -f "$exp" ] || continue
    out=$($DUNAC run "$f" 2>&1)
    if [ "$out" = "$(cat "$exp")" ]; then pass; else bad "$f" "$out"; fi
done

# Programas de prueba: la salida (stdout y stderr) debe coincidir con el .txt.
for f in tests/programas/*.duna; do
    out=$($DUNAC run "$f" 2>&1)
    if [ "$out" = "$(cat "${f%.duna}.txt")" ]; then pass; else bad "$f" "$out"; fi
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

# Memoria: la arena no debe reservar más que el límite indicado en el archivo.
for f in tests/memoria/*.duna; do
    max=$(sed -n 's|^// max-kib: ||p' "$f")
    out=$(DUNA_MEMORIA=1 $DUNAC run "$f" 2>&1)
    kib=$(printf '%s\n' "$out" | awk '/^  [^ ]/ && $1 != "arena" {if ($3 > m) m = $3} END {print m + 0}')
    if [ $? -eq 0 ] && [ "$kib" -gt 0 ] && [ "$kib" -le "$max" ]; then pass; else bad "$f (reservó $kib KiB, máximo $max)" "$out"; fi
done

echo "$ok bien, $fail mal"
[ "$fail" -eq 0 ]
