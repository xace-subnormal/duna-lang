#!/bin/sh
# Corre en un teléfono conectado por adb los ejemplos y tests/programas con
# dunac jit, como hace tests/run.sh, y compara con la salida esperada.
set -eu
cd "$(dirname "$0")/.."
A=android/entorno.sh
D=/data/local/tmp/duna
$A adb shell "rm -rf $D && mkdir -p $D/tests $D/build"
$A adb push build/android/dunac lib examples $D/ > /dev/null
$A adb push tests/programas tests/salidas $D/tests/ > /dev/null
$A adb shell "cd $D && chmod +x dunac && sh -s" <<'FIN'
export DUNA_LIB=lib DUNA_LANG=en
ok=0; mal=0
for f in examples/*.duna tests/programas/*.duna; do
    exp="tests/salidas/$(basename "$f" .duna).txt"
    case "$f" in tests/*) exp="${f%.duna}.txt" ;; esac
    [ -f "$exp" ] || continue
    in="${f%.duna}.entrada"; [ -f "$in" ] || in=/dev/null
    args=$(sed -n 's|^// args: ||p' "$f")
    opts=$(sed -n 's|^// opciones: ||p' "$f")
    env=$(sed -n 's|^// entorno: ||p' "$f")
    out=$(eval "$env ./dunac jit $opts \"\$f\" -- $args" < "$in" 2>&1)
    if [ "$out" = "$(cat "$exp")" ]; then ok=$((ok + 1)); else mal=$((mal + 1)); echo "FALLA: $f"; printf '%s\n' "$out" | head -4 | sed 's/^/    /'; fi
done
echo "$ok bien, $mal mal"
FIN
