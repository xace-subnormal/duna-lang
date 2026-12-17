#!/bin/sh
# Busca errores de memoria y comportamiento indefinido en el runtime y en el código
# generado: AddressSanitizer y UndefinedBehaviorSanitizer, dentro del entorno glibc
# (tests/glibc/preparar.sh). Corre los mismos programas que make test con su salida
# esperada; un programa falla si su salida cambia o si un sanitizador avisa.
# Un control (un runtime que escribe fuera de un bloque a propósito) debe fallar.
export DUNA_LANG=en
cd "$(dirname "$0")/.." || exit 1
G=tests/glibc/en-glibc.sh
yo=tests/sanitize.sh
[ "$1" = --uno ] || $G true || exit 1
uno() {  # $1 archivo, $2 salida esperada ("-": tests/ejecucion, con "// espera:"), $3 código
    f=$1; n=$(echo "$f" | tr / _)
    in="$PWD/${f%.duna}.entrada"; [ -f "$in" ] || in=/dev/null
    args=$(sed -n 's|^// args: ||p' "$f")
    opts=$(sed -n 's|^// opciones: ||p' "$f")
    env=$(sed -n 's|^// entorno: ||p' "$f")
    idioma=en; case "$f" in tutorial/*) idioma=es ;; esac
    if ! b=$(DUNA_RT="$tmp/rt.o" DUNA_CC="$tmp/cc" ./build/dunac build --asan $opts "$f" -o "$tmp/$n" 2>&1); then
        echo "FALLA (compilar): $f"; printf '%s\n' "$b" | head -5 | sed 's/^/    /'; return
    fi
    # Los del tutorial corren en una carpeta temporal (algunos escriben archivos).
    d=.; case "$f" in tutorial/*) d=$(mktemp -d -p "$tmp") ;; esac; raiz=$PWD
    out=$(cd "$d" && eval "$env DUNA_LANG=$idioma ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1 timeout 300 \"\$raiz/\$G\" \"\$tmp/\$n\" $args" < "$in" 2>&1); rc=$?
    [ "$d" = . ] || rm -rf "$d"
    out=$(printf '%s%s' "$b${b:+
}" "$out")
    # UBSan escribe "archivo.c:línea:columna: runtime error: ..." (los errores de Duna no
    # llevan archivo de C) y AddressSanitizer, "ERROR: AddressSanitizer: ...".
    if printf '%s\n' "$out" | grep -qE 'Sanitizer|\.[ch]:[0-9]+:[0-9]+: runtime error:'; then
        echo "FALLA (sanitizador): $f"
        printf '%s\n' "$out" | grep -EA12 'Sanitizer|\.[ch]:[0-9]+:[0-9]+: runtime error:' | head -30 | sed 's/^/    /'; return
    fi
    if [ "$2" = - ]; then
        want=$(sed -n 's|^// espera: ||p' "$f")
        [ $rc -eq $3 ] && printf '%s' "$out" | grep -qF "$want" && { echo ok; return; }
    elif [ "$out" = "$(cat "$2")" ] && { [ "$3" = any ] || [ $rc -eq $3 ]; }; then echo ok; return; fi
    echo "FALLA (salida, código $rc): $f"; printf '%s\n' "$out" | diff - "$2" 2>/dev/null | head -8 | sed 's/^/    /'
}
# Cada programa escribe su resultado de una vez (corren varios a la vez).
if [ "$1" = --uno ]; then shift; r=$(uno "$@"); printf '%s\n' "$r"; exit 0; fi

tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
printf '#!/bin/sh\nexec %s/%s gcc "$@"\n' "$PWD" "$G" > "$tmp/cc" && chmod +x "$tmp/cc"
SAN="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined"

# El runtime instrumentado, y el control: main escribe un byte después de un bloque.
for v in rt:runtime/duna_rt.c roto:$tmp/roto.c; do
    k=${v%%:*} src=${v#*:}
    if [ $k = roto ]; then
        sed 's/^\(int main(int argc, char \*\*argv) {\)$/\1 if (getenv("DUNA_ROTO")) { volatile char *p = malloc(8); p[8] = 1; free((void *)p); }/' runtime/duna_rt.c > "$src"
        grep -q DUNA_ROTO "$src" || { echo "el control no pudo romper el runtime"; exit 1; }
    fi
    $G gcc -O1 -g -std=c11 $SAN -Iruntime -c "$src" -o "$tmp/nucleo_$k.o" || exit 1
done
$G gcc -O1 -g -std=c11 $SAN -c runtime/ventana.c -o "$tmp/ventana.o" || exit 1
$G gcc -O1 -g -std=c11 $SAN -c runtime/sandstorm.c -o "$tmp/sandstorm.o" || exit 1
for k in rt roto; do
    $G gcc -r -nostdlib "$tmp/nucleo_$k.o" "$tmp/ventana.o" "$tmp/sandstorm.o" -o "$tmp/$k.o" || exit 1
done

# Una línea por programa: archivo, salida esperada y código de salida esperado.
{
    for f in examples/*.duna; do
        e="tests/salidas/$(basename "$f" .duna).txt"; [ -f "$e" ] && echo "$f $e 0"
    done
    for f in tests/programas/*.duna tests/lib/*.duna tests/engine/*.duna tests/http/*.duna tests/redis/resp.duna tests/websocket/frames.duna tutorial/soluciones/*.duna tutorial/proyecto/*.duna; do
        # program_path dice dónde está el ejecutable: aquí, en una carpeta temporal.
        case "$f" in */program_path.duna) continue ;; esac
        [ -f "${f%.duna}.txt" ] && echo "$f ${f%.duna}.txt any"
    done
    # Las de pila desbordada no: ahí AddressSanitizer avisa él mismo (y es lo esperado).
    for f in tests/ejecucion/*.duna; do case "$f" in */pila*) continue ;; esac; echo "$f - 101"; done
} > "$tmp/lista"
# tests/sanitize.sh texto: solo los programas cuyo nombre lo contiene.
if [ -n "$1" ]; then grep -F -- "$1" "$tmp/lista" > "$tmp/l2"; mv "$tmp/l2" "$tmp/lista"; fi

export tmp G

# En paralelo, de a nproc programas.
P=$(nproc 2>/dev/null || echo 4)
res=$(while read -r f e c; do echo "$f $e $c"; done < "$tmp/lista" |
      xargs -P "$P" -L 1 sh "$yo" --uno)
ok=$(printf '%s\n' "$res" | grep -c '^ok$')
printf '%s\n' "$res" | grep -v '^ok$'

# Control: el runtime roto tiene que avisar.
DUNA_RT="$tmp/roto.o" DUNA_CC="$tmp/cc" ./build/dunac build --asan examples/hola.duna -o "$tmp/roto" > /dev/null 2>&1 || exit 1
if DUNA_ROTO=1 ASAN_OPTIONS=detect_leaks=0 $G "$tmp/roto" 2>&1 | grep -qE "AddressSanitizer: heap-buffer-overflow|roto.c:[0-9]+:[0-9]+: runtime error: store"; then
    echo "control: runtime roto detectado"
else
    echo "control: NO se detectó el runtime roto"; ok=-1
fi
# Control del código generado: leer después del final de un slice (dentro del bloque de
# la arena, que es memoria del mismo malloc) también tiene que avisar.
DUNA_RT="$tmp/rt.o" DUNA_CC="$tmp/cc" ./build/dunac build --asan tests/sanitize/fuera.duna -o "$tmp/fuera" > /dev/null 2>&1 || exit 1
if ASAN_OPTIONS=detect_leaks=0 $G "$tmp/fuera" a b c d e 2>&1 | grep -q "ERROR: AddressSanitizer: use-after-poison"; then
    echo "control: lectura fuera de un slice detectada"
else
    echo "control: NO se detectó la lectura fuera de un slice"; ok=-1
fi
total=$(wc -l < "$tmp/lista")
echo "$ok de $total programas sin avisos"
[ "$ok" = "$total" ]
