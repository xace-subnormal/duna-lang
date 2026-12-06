#!/bin/sh
# dunac run --live: cambia el programa mientras corre y comprueba que sigue con
# el código nuevo y conserva el estado. Imprime "ok" o lo que salió mal.
export DUNA_LANG=en  # los mensajes, en inglés
cd "$(dirname "$0")/.." || exit 1
d=$(mktemp -d) || exit 1
cp tests/vivo/contador.duna "$d/c.duna"
./build/dunac run --live "$d/c.duna" > "$d/salida" 2> "$d/errores" &
pid=$!
esperar() {  # hasta que aparezca el texto en el archivo (como mucho 20 s)
    i=0
    while ! grep -q "$1" "$2" 2>/dev/null; do
        i=$((i + 1)); [ $i -gt 200 ] && return 1
        sleep 0.1
    done
}
fin() { kill -TERM $pid 2>/dev/null; wait $pid 2>/dev/null; rm -rf "$d"; }
esperar "v1 n=3 " "$d/salida" || { echo "no arrancó"; cat "$d/errores"; fin; exit 1; }
# Otro tipo (un campo menos, uno nuevo), otro valor inicial en una arena fija.
sed -e 's/x: int, nombre: string/x: int, vel: float/' -e 's/Bicho(1, "uno"), Bicho(2, "dos")/Bicho(1, 0.5), Bicho(2, 0.5)/' \
    -e 's/K: int = 10/K: int = 20/' -e 's/print("v1 n={N} k={K} x={Bichos\[0\].x}")/print("v2 n={N} k={K} x={Bichos[0].x} vel={Bichos[0].vel}")/' \
    "$d/c.duna" > "$d/nuevo" && cat "$d/nuevo" > "$d/c.duna"
esperar "^v2" "$d/salida" || { echo "no recargó"; cat "$d/errores"; fin; exit 1; }
# Un error: sigue la versión anterior.
sed "s/print(\"v2/print((\"v2/" "$d/c.duna" > "$d/nuevo" && cat "$d/nuevo" > "$d/c.duna"
esperar "the previous version keeps running" "$d/errores" || { echo "no avisó del error"; cat "$d/errores"; fin; exit 1; }
sleep 0.3
v1=$(grep '^v1' "$d/salida" | tail -1)
v2=$(grep '^v2' "$d/salida" | head -1)
fin
n1=$(echo "$v1" | sed 's/.*n=\([0-9]*\).*/\1/'); x1=$(echo "$v1" | sed 's/.*x=\([0-9]*\).*/\1/')
esp="v2 n=$((n1 + 1)) k=20 x=$((x1 + 1)) vel=0.0"
if [ "$v2" = "$esp" ]; then echo ok; else echo "después de '$v1' esperaba '$esp', salió '$v2'"; fi
