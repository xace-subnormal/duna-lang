#!/bin/sh
# Pruebas del port a Windows desde Linux: dunac genera .exe con --target, se
# enlazan con MinGW-w64 (UCRT) y se ejecutan con wine. Corre los mismos programas
# que tests/run.sh: ejemplos, tests/programas, tests/ejecucion y el tutorial.
#
# Necesita: x86_64-w64-mingw32ucrt-gcc (en Void: cross-x86_64-w64-mingw32ucrt) y wine.
# Uso: make windows
export DUNA_LANG=en  # los mensajes, en inglés (el tutorial, en español)
cd "$(dirname "$0")/.." || exit 1
MINGW=${MINGW:-x86_64-w64-mingw32ucrt}
command -v "$MINGW-gcc" > /dev/null || { echo "falta $MINGW-gcc"; exit 1; }
command -v wine > /dev/null || { echo "falta wine"; exit 1; }

mkdir -p build/win
"$MINGW-gcc" -O2 -std=c11 -Wall -Wextra -Iruntime -c runtime/duna_rt.c -o build/win/rt_nucleo.o || exit 1
"$MINGW-gcc" -O2 -std=c11 -Wall -Wextra -Iruntime -c runtime/ventana.c -o build/win/rt_ventana.o || exit 1
"$MINGW-gcc" -O2 -std=c11 -Wall -Wextra -Iruntime -c runtime/sandstorm.c -o build/win/rt_sandstorm.o || exit 1
"$MINGW-gcc" -r -nostdlib build/win/rt_nucleo.o build/win/rt_ventana.o build/win/rt_sandstorm.o -o build/win/duna_rt.o || exit 1

# dunac que genera para Windows y ejecuta con wine.
raiz=$PWD
cat > build/win/dunac <<EOF
#!/bin/sh
export WINEDEBUG=-all DUNA_CC=$MINGW-gcc DUNA_RT=$raiz/build/win/duna_rt.o DUNA_RUNNER=wine
c=\$1; shift
# dunac test corre los tests con el dunac que compila (no genera para otro sistema):
# esos bloques del tutorial se comprueban en Linux, no en Windows.
[ "\$c" = test ] && exec env -u DUNA_CC -u DUNA_RT -u DUNA_RUNNER "$raiz/build/dunac" test "\$@"
exec "$raiz/build/dunac" "\$c" --target=x86_64-w64-windows-gnu "\$@"
EOF
chmod +x build/win/dunac
DUNAC="timeout 120 $raiz/build/win/dunac"
wineboot -i > /dev/null 2>&1  # arranca wine una vez antes de medir nada

ok=0; fail=0
pass() { ok=$((ok + 1)); }
bad()  { fail=$((fail + 1)); echo "FALLA: $1"; [ -n "$2" ] && printf '%s\n' "$2" | sed 's/^/    /'; }

for f in examples/*.duna; do
    exp="tests/salidas/$(basename "$f" .duna).txt"
    [ -f "$exp" ] || continue
    out=$($DUNAC run "$f" 2>&1 < /dev/null)
    if [ "$out" = "$(cat "$exp")" ]; then pass; else bad "$f" "$out"; fi
done

for f in tests/programas/*.duna tests/http/*.duna tutorial/soluciones/*.duna tutorial/ejemplos/*.duna tutorial/proyecto/*.duna; do
    [ -f "${f%.duna}.txt" ] || continue
    head -1 "$f" | grep -q '^// solo unix' && continue  # exec todavía no está en Windows
    in="$raiz/${f%.duna}.entrada"; [ -f "$in" ] || in=/dev/null
    args=$(sed -n 's|^// args: ||p' "$f")
    opts=$(sed -n 's|^// opciones: ||p' "$f")
    env=$(sed -n 's|^// entorno: ||p' "$f")
    # tests/programas escribe en build/ (como en run.sh); el tutorial, en una carpeta temporal.
    # El tutorial está en español, y sus mensajes también.
    case $f in tests/*) t=$raiz; lang=en ;; *) t=$(mktemp -d); lang=es ;; esac
    out=$(cd "$t" && eval "$env DUNA_LANG=$lang $DUNAC run $opts \"\$raiz/\$f\" -- $args" < "$in" 2>&1)
    [ "$t" = "$raiz" ] || rm -rf "$t"
    if [ "$out" = "$(cat "${f%.duna}.txt")" ]; then pass; else bad "$f" "$out"; fi
done

for f in tests/ejecucion/*.duna; do
    want=$(sed -n 's|^// espera: ||p' "$f")
    out=$($DUNAC run "$f" 2>&1 < /dev/null)
    rc=$?
    if [ $rc -eq 101 ] && printf '%s' "$out" | grep -qF "$want"; then pass; else bad "$f (código $rc)" "$out"; fi
done

# dunac dist para Windows: la carpeta, movida, y el .exe corrido desde otra carpeta.
t=$(mktemp -d)
out=$($DUNAC dist tests/dist/leer.duna -o "$t/armado" 2>&1 < /dev/null) && mv "$t/armado" "$t/movido" &&
    out=$(cd / && WINEDEBUG=-all wine "$t/movido/leer.exe" 2>&1 | tr -d '\r'; cd "$t/movido" && find . -type f | sed 's|^\./||; s|leer\.exe$|leer|' | sort)
if [ "$out" = "$(cat tests/dist/leer.txt)" ]; then pass; else bad "dunac dist tests/dist/leer.duna" "$out"; fi
rm -rf "$t"

if command -v python3 > /dev/null; then
    if out=$(python3 -I tests/tutorial.py build/win/dunac 2>&1); then pass; else bad "tutorial/*.md" "$out"; fi
fi

echo "windows: $ok bien, $fail mal"
[ "$fail" -eq 0 ]
