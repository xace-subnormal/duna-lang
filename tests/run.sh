#!/bin/sh
# Pruebas de dunac: ejemplos (salida esperada), errores de compilación y de ejecución.
cd "$(dirname "$0")/.." || exit 1
DUNAC="timeout 60 ./build/dunac"
# Los mensajes, en inglés (el idioma por omisión), aunque el sistema esté en español.
export DUNA_LANG=en
# Un mando conectado al equipo no cuenta: las pruebas usan solo el virtual.
export SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT=0x0001/0x0001
ok=0; fail=0
pass() { ok=$((ok + 1)); }
bad()  { fail=$((fail + 1)); echo "FALLA: $1"; [ -n "$2" ] && printf '%s\n' "$2" | sed 's/^/    /'; }

for f in examples/*.duna; do
    exp="tests/salidas/$(basename "$f" .duna).txt"
    [ -f "$exp" ] || continue
    out=$($DUNAC run "$f" 2>&1 < /dev/null)
    if [ "$out" = "$(cat "$exp")" ]; then pass; else bad "$f" "$out"; fi
done

# Ejemplos en carpetas, como examples/cripta (usa SDL2, no se ejecuta aquí): que
# compilen y que LLVM acepte su IR optimizado. Bastión, además, en modo bench.
for f in examples/*/*.duna; do
    out=$($DUNAC ir --opt "$f" 2>&1 > /dev/null)
    if [ $? -eq 0 ]; then pass; else bad "ir --opt $f" "$out"; fi
done

out=$($DUNAC run examples/bastion/bastion.duna -- bench 2>&1 < /dev/null)
if [ "$out" = "$(cat tests/salidas/bastion.txt)" ]; then pass; else bad "bastion bench" "$out"; fi

# Ventanas, con los drivers dummy de SDL3 (sin pantalla ni parlantes). Sin SDL3 se omiten.
for f in tests/ventana/*.duna; do
    # "// entorno: VAR=valor", una línea por variable (el valor puede tener espacios)
    set --
    while IFS= read -r l; do [ -n "$l" ] && set -- "$@" "$l"; done <<EOF
$(sed -n 's|^// entorno: ||p' "$f")
EOF
    out=$(env SDL_VIDEODRIVER=dummy SDL_AUDIO_DRIVER=dummy "$@" $DUNAC run "$f" 2>&1 < /dev/null)
    case "$out" in
        *"could not open the window"*) echo "(sin SDL3: se omite $f)"; continue ;;
    esac
    if [ "$out" = "$(cat "${f%.duna}.txt")" ]; then pass; else bad "$f" "$out"; fi
done

# El mezclador con el driver disk de SDL3, que escribe el sonido a un archivo;
# tests/audio/revisar.py lo analiza ("// revisar: ..." dice cómo). La salida del
# programa y la del análisis deben coincidir con el .txt. Sin SDL3 o numpy se omite.
for f in tests/audio/*.duna; do
    if ! python3 -c "import numpy" 2> /dev/null; then echo "(sin numpy: se omite $f)"; continue; fi
    t=$(mktemp)
    out=$(SDL_AUDIO_DRIVER=disk SDL_AUDIO_DISK_OUTPUT_FILE="$t" $DUNAC run "$f" 2> /dev/null < /dev/null)
    if [ ! -s "$t" ]; then echo "(sin SDL3: se omite $f)"; rm -f "$t"; continue; fi
    out="$out
$(python3 -I tests/audio/revisar.py $(sed -n 's|^// revisar: ||p' "$f" | cut -d' ' -f1) "$t" $(sed -n 's|^// revisar: ||p' "$f" | cut -s -d' ' -f2-) 2>&1)"
    rm -f "$t"
    if [ "$out" = "$(cat "${f%.duna}.txt")" ]; then pass; else bad "$f" "$out"; fi
done

# La GPU (sandstorm) necesita una pantalla de verdad con OpenGL 3.3: si no la hay
# (o falta SDL3), se omite. El runtime guarda el último cuadro y se revisan colores.
for f in tests/gpu/*.duna; do
    if [ -z "$DISPLAY$WAYLAND_DISPLAY" ] || ! command -v python3 > /dev/null; then
        echo "(sin pantalla: se omite $f)"
        $DUNAC check "$f" > /dev/null 2>&1 && pass || bad "check $f"
        continue
    fi
    t=$(mktemp)
    out=$(DUNA_CAPTURE="$t" $DUNAC run "$f" 2>&1 < /dev/null)
    case "$out" in
        *"could not open the window"*|*"could not use the GPU"*) echo "(sin OpenGL o SDL3: se omite $f)"; rm -f "$t"; continue ;;
    esac
    r=$(python3 -I tests/gpu/revisar.py "$f" "$t" 2>&1)
    if [ -z "$out" ] && [ "$r" = "ok" ]; then pass; else bad "$f" "$out$r"; fi
    rm -f "$t"
done

# dunac qoa: los mismos bytes que el qoaconv de referencia (tests/engine/qoa/*.qoa).
t=$(mktemp -d)
for n in estereo mono corto; do
    out=$($DUNAC qoa tests/engine/qoa/$n.wav -o "$t/$n.qoa" 2>&1 < /dev/null)
    if cmp -s "$t/$n.qoa" tests/engine/qoa/$n.qoa; then pass; else bad "dunac qoa tests/engine/qoa/$n.wav" "$out"; fi
done
out=$($DUNAC qoa tests/engine/wav/roto.wav -o "$t/x.qoa" 2>&1 < /dev/null)
case "$out" in "tests/engine/wav/roto.wav: wav: "*) pass ;; *) bad "dunac qoa con un WAV roto" "$out" ;; esac
rm -rf "$t"

# dunac gltf: dice qué trae un modelo (exportado con Blender) o qué tiene de malo.
out=$($DUNAC gltf tests/engine/gltf/blender/columna.glb 2>&1 < /dev/null)
case "$out" in "tests/engine/gltf/blender/columna.glb: 0.30 × 2.00 × 0.30 m"*"a skeleton of 2 joints: abajo, arriba"*"1 animations: doblar (1.04 s)") pass ;; *) bad "dunac gltf columna.glb" "$out" ;; esac
out=$($DUNAC gltf tests/engine/gltf/blender/caja_jpeg.glb 2>&1 < /dev/null)
if [ $? -eq 1 ] && case "$out" in *"is JPEG, and Duna reads PNG"*) true ;; *) false ;; esac; then pass; else bad "dunac gltf caja_jpeg.glb" "$out"; fi

# dunac dist: arma la carpeta, la mueve y corre el programa desde otra carpeta.
raiz=$(pwd); t=$(mktemp -d)
out=$($DUNAC dist tests/dist/leer.duna -o "$t/armado" 2>&1 < /dev/null) && mv "$t/armado" "$t/movido" &&
    out=$(cd / && "$t/movido/leer" 2>&1; cd "$t/movido" && find . -type f | sed 's|^\./||' | sort)
if [ "$out" = "$(cat tests/dist/leer.txt)" ]; then pass; else bad "dunac dist tests/dist/leer.duna" "$out"; fi
rm -rf "$t"

# Lo mismo con dunac dist --glibc, corrido en un entorno con glibc (make glibc y
# tests/glibc/preparar.sh; si falta uno, se omite). También con una ventana y su SDL3.
if [ -f build/glibc/duna_rt.o ] && tests/glibc/en-glibc.sh true 2> /dev/null; then
    t=$(mktemp -d)
    out=$($DUNAC dist --glibc tests/dist/leer.duna -o "$t/armado" 2>&1 < /dev/null) && mv "$t/armado" "$t/movido" &&
        out=$(tests/glibc/en-glibc.sh "$t/movido/leer" 2>&1; cd "$t/movido" && find . -type f | sed 's|^\./||' | sort)
    if [ "$out" = "$(cat tests/dist/leer.txt)" ]; then pass; else bad "dunac dist --glibc tests/dist/leer.duna" "$out"; fi
    out=$($DUNAC dist --glibc tests/ventana/cuadros.duna -o "$t/ventana" 2>&1 < /dev/null) &&
        out=$(tests/glibc/en-glibc.sh env SDL_VIDEODRIVER=dummy SDL_AUDIO_DRIVER=dummy "$t/ventana/prueba_ventana" 2>&1 < /dev/null)
    if [ "$out" = "$(cat tests/ventana/cuadros.txt)" ]; then pass; else bad "dunac dist --glibc tests/ventana/cuadros.duna" "$out"; fi
    rm -rf "$t"
else
    echo "(sin make glibc o el entorno de tests/glibc: se omite dunac dist --glibc)"
fi

# El juego de ejemplo (examples/forest) en modo demo: camina hasta los árboles, los
# tala y sale. Cuántos tala depende de los cuadros por segundo: al menos uno. Una vez
# como siempre, y otra desde otra carpeta (encuentra sus archivos con program_path) y
# sin dispositivo de sonido (un driver que no existe): avisa y sigue sin sonido.
if [ -n "$DISPLAY$WAYLAND_DISPLAY" ]; then
    out=$($DUNAC run examples/forest/forest.duna -- demo 600 2>&1 < /dev/null)
    case "$out" in
        *"could not open the window"*|*"could not use the GPU"*) echo "(sin OpenGL o SDL3: se omite examples/forest)" ;;
        "demo: 600 cuadros"*", "[1-9]*" árboles talados"|"warning: there is no sound device ("*"); the program goes on without sound
demo: 600 cuadros"*", "[1-9]*" árboles talados") pass
            raiz=$(pwd); t=$(mktemp -d)
            out=$(cd "$t" && SDL_AUDIO_DRIVER=ninguno timeout 60 "$raiz/build/dunac" run "$raiz/examples/forest/forest.duna" -- demo 300 2>&1 < /dev/null)
            rmdir "$t"
            case "$out" in
                "warning: there is no sound device ("*"); the program goes on without sound
demo: 300 cuadros"*", "*" árboles talados") pass ;;
                *) bad "examples/forest demo sin sonido, desde otra carpeta" "$out" ;;
            esac
            # Empaquetado con dunac dist (con su SDL3), movido y corrido desde otra carpeta.
            t=$(mktemp -d)
            out=$($DUNAC dist examples/forest/forest.duna -o "$t/armado" 2>&1 < /dev/null) && mv "$t/armado" "$t/movido" &&
                out=$(cd / && timeout 60 "$t/movido/forest" demo 200 2>&1 < /dev/null; ls "$t/movido")
            rm -rf "$t"
            case "$out" in
                "demo: 200 cuadros"*"talados
LICENSES
forest
libSDL3.so.0
musica.qoa
personaje.glb") pass ;;
                *) bad "examples/forest con dunac dist" "$out" ;;
            esac ;;
        *) bad "examples/forest demo" "$out" ;;
    esac
else
    echo "(sin pantalla: se omite examples/forest)"
fi

# El juego del capítulo 16 del tutorial (y su versión en inglés): cada paso y cada
# solución de los ejercicios corre 250 cuadros con teclas inventadas (camina hasta un
# pino, le da tres hachazos y salta) sin errores ni avisos.
if [ -n "$DISPLAY$WAYLAND_DISPLAY" ]; then
    for f in tutorial/juego3d/*.duna tutorial/en/game3d/*.duna; do
        [ -f "$f" ] || continue
        out=$(SDL_AUDIO_DRIVER=dummy DUNA_FRAMES=250 DUNA_KEYS="20-140:w;150-152:e;190-192:e;230-232:e;235-245:space" \
            timeout 60 $DUNAC run "$f" 2>&1 < /dev/null)
        if [ $? -eq 0 ] && [ -z "$out" ]; then pass; else bad "$f con teclas inventadas" "$out"; fi
    done
else
    echo "(sin pantalla: se omite tutorial/juego3d)"
fi

# Programas de prueba: la salida (stdout y stderr) debe coincidir con el .txt.
# Si hay un .entrada, es la entrada estándar; "// args: ..." da los argumentos y
# "// entorno: ..." variables de entorno (como DUNA_TRACE=1).
for f in tests/programas/*.duna tests/lib/*.duna tests/engine/*.duna tests/http/*.duna; do
    in="${f%.duna}.entrada"; [ -f "$in" ] || in=/dev/null
    args=$(sed -n 's|^// args: ||p' "$f")
    opts=$(sed -n 's|^// opciones: ||p' "$f")
    env=$(sed -n 's|^// entorno: ||p' "$f")
    out=$(eval "$env $DUNAC run $opts \"\$f\" -- $args" < "$in" 2>&1)
    if [ "$out" = "$(cat "${f%.duna}.txt")" ]; then pass; else bad "$f" "$out"; fi
done

# Paquetes con bibliotecas de C (packages/): sus pruebas en tests/<paquete>/ (cada
# una con un duna.toml que usa el paquete con [replace]) y sus ejemplos, con run y con
# jit. Si falta la biblioteca de C (libsqlite3, libz), se omiten.
for f in tests/sqlite/*.duna tests/png/*.duna tests/redis/resp.duna tests/websocket/frames.duna examples/agenda/agenda.duna; do
    [ -f "$f" ] || continue
    case "$f" in examples/*) base="tests/sqlite/$(basename "$f" .duna)" ;; *) base="${f%.duna}" ;; esac
    in="$base.entrada"; [ -f "$in" ] || in=/dev/null
    for modo in run jit; do
        out=$($DUNAC $modo "$f" < "$in" 2>&1)
        case "$out" in *"cannot find -l"*|*"C library '"*) echo "(sin su biblioteca de C: se omite $f)"; break ;; esac
        if [ "$out" = "$(cat "$base.txt")" ]; then pass; else bad "$modo $f" "$out"; fi
    done
done

# Las tuberías que llaman a C (extern o unsafe, también a través de otras fn) no se
# reparten entre hilos; la pura del mismo programa, sí: exactamente un reparto en el IR.
n=$($DUNAC ir tests/programas/paralelo_extern.duna 2>&1 | grep -c 'call void @duna_parallel_for')
if [ "$n" = 1 ]; then pass; else bad "paralelo_extern: repartos en el IR" "$n"; fi

# Las que tienen un efecto (print, window, capture_mouse...), tampoco.
if n=$($DUNAC ir tests/ir/efectos.duna 2>&1) && ! printf '%s' "$n" | grep -q 'call void @duna_parallel_for'; then pass; else bad "tests/ir/efectos.duna se reparte" "$(printf '%s' "$n" | grep -E 'error|call void @duna_parallel_for' | head -3)"; fi

# Con recursión mutua, los dos procesos llegan a C: los dos corren solos.
n=$($DUNAC plan tests/programas/unsafe_mutua.duna 2>&1 | grep -c 'which uses unsafe')
if [ "$n" = 2 ]; then pass; else bad "plan unsafe_mutua: procesos que corren solos" "$n"; fi

# Un proceso que llama a una fn con unsafe (también indirecta) corre solo; uno puro, no.
out=$($DUNAC plan tests/programas/unsafe_indirecto.duna 2>&1)
case "$out" in
    *"calls 'indirecta', which uses unsafe"*"calls 'c_abs', which uses unsafe"*)
        if echo "$out" | grep -A1 "^  p2 " | grep -q "runs alone\|corre solo"; then bad "plan unsafe_indirecto (p2)" "$out"; else pass; fi ;;
    *) bad "plan unsafe_indirecto" "$out" ;;
esac

# dunac plan avisa cuando un load despierta a un proceso que va antes en el plan.
out=$($DUNAC plan tests/programas/oleada_pasada.duna 2>&1)
case "$out" in
    *"load Juego wakes mostrar, which comes earlier in the plan"*) pass ;;
    *) bad "plan oleada_pasada" "$out" ;;
esac

# dunac jit: los ejemplos y los programas de prueba otra vez, compilados en memoria y
# corridos dentro de dunac; deben dar exactamente lo mismo. Y los fallos en ejecución,
# el mismo código de salida.
for f in examples/*.duna tests/programas/*.duna tests/lib/*.duna tests/engine/*.duna tests/http/*.duna; do
    exp="tests/salidas/$(basename "$f" .duna).txt"
    case "$f" in tests/*) exp="${f%.duna}.txt" ;; esac
    [ -f "$exp" ] || continue
    in="${f%.duna}.entrada"; [ -f "$in" ] || in=/dev/null
    args=$(sed -n 's|^// args: ||p' "$f")
    opts=$(sed -n 's|^// opciones: ||p' "$f")
    env=$(sed -n 's|^// entorno: ||p' "$f")
    out=$(eval "$env $DUNAC jit $opts \"\$f\" -- $args" < "$in" 2>&1)
    if [ "$out" = "$(cat "$exp")" ]; then pass; else bad "jit $f" "$out"; fi
done
# Avisos: el programa compila (código 0) y el aviso aparece.
# check --json: lo que usa el IDE de Android para marcar errores en cada archivo.
out=$($DUNAC check --json tests/json/revisar.duna 2>&1)
if [ "$out" = "$(cat tests/json/revisar.txt)" ]; then pass; else bad "check --json" "$out"; fi

for f in tests/avisos/*.duna; do
    want=$(sed -n 's|^// espera: ||p' "$f")
    out=$($DUNAC check "$f" 2>&1)
    if [ $? -eq 0 ] && printf '%s' "$out" | grep -qF "$want"; then pass; else bad "$f" "$out"; fi
done

for f in tests/ejecucion/*.duna; do
    want=$(sed -n 's|^// espera: ||p' "$f")
    out=$($DUNAC jit "$f" 2>&1)
    if [ $? -eq 101 ] && printf '%s' "$out" | grep -qF "$want"; then pass; else bad "jit $f" "$out"; fi
done
out=$($DUNAC jit examples/bastion/bastion.duna -- bench 2>&1 < /dev/null)
if [ "$out" = "$(cat tests/salidas/bastion.txt)" ]; then pass; else bad "jit bastion bench" "$out"; fi

# Ejemplos del tutorial sin salida esperada (los de ventana): que compilen.
for f in tutorial/ejemplos/*.duna tutorial/en/examples/*.duna; do
    [ -f "$f" ] || continue
    [ -f "${f%.duna}.txt" ] && continue
    out=$($DUNAC ir --opt "$f" 2>&1 > /dev/null)
    if [ $? -eq 0 ]; then pass; else bad "ir --opt $f" "$out"; fi
done

# Tutorial: soluciones, ejemplos y proyecto final, con su salida en el .txt.
# Corren en una carpeta temporal porque algunos escriben archivos. Los mensajes, en el
# idioma del tutorial (tutorial/en/ es el de inglés; su entrada, .input).
for f in tutorial/soluciones/*.duna tutorial/ejemplos/*.duna tutorial/proyecto/*.duna \
         tutorial/en/solutions/*.duna tutorial/en/examples/*.duna tutorial/en/project/*.duna; do
    [ -f "${f%.duna}.txt" ] || continue
    case "$f" in tutorial/en/*) idioma=en; in="$PWD/${f%.duna}.input" ;; *) idioma=es; in="$PWD/${f%.duna}.entrada" ;; esac
    [ -f "$in" ] || in=/dev/null
    args=$(sed -n 's|^// args: ||p' "$f")
    t=$(mktemp -d); raiz=$PWD
    out=$(cd "$t" && eval "DUNA_LANG=$idioma timeout 60 \"\$raiz/build/dunac\" run \"\$raiz/\$f\" -- $args" < "$in" 2>&1)
    rm -rf "$t"
    if [ "$out" = "$(cat "${f%.duna}.txt")" ]; then pass; else bad "$f" "$out"; fi
done

# Tutorial: los bloques de código de los capítulos (si hay python3).
if command -v python3 > /dev/null; then
    if out=$(python3 -I tests/tutorial.py ./build/dunac 2>&1); then pass; else bad "tutorial/*.md" "$out"; fi
fi

# dunac test: el informe (con los tiempos como "(0 ms)") y el código de salida.
for f in tests/test/*_test.duna; do
    exp="${f%_test.duna}.txt"
    out=$($DUNAC test "$f" -j 2 2>&1); rc=$?
    out=$(printf '%s\n' "$out" | sed -E 's/\([0-9]+ ms\)/(0 ms)/')
    case "$f" in *mal_test.duna) want=1 ;; *) want=0 ;; esac
    if [ "$rc" = "$want" ] && [ "$out" = "$(cat "$exp")" ]; then pass; else bad "test $f (código $rc)" "$out"; fi
done
out=$($DUNAC test tests/test --filter o 2>&1)
case "$out" in *"3 passed, 3 failed"*) pass ;; *) bad "test tests/test --filter" "$out" ;; esac
# El núcleo puro del servicio web (examples/web_service/notas.duna), sin red.
out=$($DUNAC test examples/web_service 2>&1)
if [ $? -eq 0 ]; then pass; else bad "dunac test examples/web_service" "$out"; fi
out=$($DUNAC test tests/test/bien_test.duna --json --filter textos 2>&1)
case "$out" in *'"name": "textos", "ok": true'*) pass ;; *) bad "test --json" "$out" ;; esac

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
    out=$(DUNA_MEMORY=1 $DUNAC run "$f" 2>&1)
    kib=$(printf '%s\n' "$out" | awk '/^  [^ ]/ && $1 != "arena" {if ($3 > m) m = $3} END {print m + 0}')
    if [ $? -eq 0 ] && [ "$kib" -gt 0 ] && [ "$kib" -le "$max" ]; then pass; else bad "$f (reservó $kib KiB, máximo $max)" "$out"; fi
done

# Depuración: con -g, cada fn apunta a su línea en el archivo.
if command -v llvm-symbolizer >/dev/null && command -v llvm-nm >/dev/null; then
    t=$(mktemp)
    for O in -O0 -O2; do
        ./build/dunac build -g $O tests/mlir/tuberias.duna -o "$t" >/dev/null 2>&1
        addr=$(llvm-nm "$t" | awk '$3 == "fn.caso4" {print "0x"$1}')
        where=$(llvm-symbolizer --obj="$t" "$addr" | sed -n 2p)
        case "$where" in */tests/mlir/tuberias.duna:7:*) pass ;; *) bad "dwarf $O" "fn.caso4 está en '$where'" ;; esac
    done
    rm -f "$t"
fi

# Servidor LSP: diagnósticos, formato y cierre por el protocolo.
if out=$(timeout 30 python3 tests/lsp_cliente.py ./build/dunac 2>&1); then pass; else bad "lsp" "$out"; fi

# -march=native: el programa compilado para este procesador da lo mismo.
if [ "$(./build/dunac run -march=native tests/programas/soa_paralelo.duna 2>&1)" = "$(cat tests/programas/soa_paralelo.txt)" ]; then pass; else bad "-march=native" "distinta salida"; fi

# Formateador: el código ya formateado no cambia, y sin sangría se reconstruye.
# (Con textos crudos `...` de varias líneas solo se prueba lo primero: su contenido
# va tal cual y no se puede reconstruir.)
for f in examples/*.duna examples/*/*.duna lib/*.duna packages/*/*.duna lib/tools/*.duna tests/engine/*.duna tests/http/*.duna tests/sqlite/*.duna tests/png/*.duna tests/redis/*.duna tests/websocket/*.duna tests/programas/*.duna tests/lib/*.duna tests/ventana/*.duna tests/gpu/*.duna tests/vivo/*.duna tutorial/*/*.duna tutorial/*/*/*.duna tutorial/*/*/*/*.duna; do
    [ -f "$f" ] || continue
    t=$(mktemp)
    sed -e 's/^[ \t]*//' "$f" > "$t"
    if grep -q '`' "$f"; then cp "$f" "$t"; fi
    if [ "$(./build/dunac fmt "$f")" = "$(cat "$f")" ] &&
        [ "$(./build/dunac fmt "$t" | grep -v '^$')" = "$(grep -v '^$' "$f")" ]; then pass; else bad "fmt $f" "$(./build/dunac fmt "$t" | diff "$f" - | head)"; fi
    rm -f "$t"
done

# Recarga en caliente (dunac run --live): cambia un programa mientras corre.
out=$(sh tests/vivo.sh 2>&1)
if [ "$out" = "ok" ]; then pass; else bad "vivo (tests/vivo.sh)" "$out"; fi

# Paquetes (dunac pkg): repositorios git locales y una caché propia.
out=$(sh tests/paquetes.sh 2>&1)
if [ "$out" = "ok" ]; then pass; else bad "paquetes (tests/paquetes.sh)" "$out"; fi

# Red (si hay python3). Cada prueba usa puertos libres que elige el sistema, así que
# varias copias del proyecto pueden correr make test a la vez sin pisarse: los
# servidores en Python escuchan en el puerto 0 y anuncian "listo <puerto>", y para
# los servidores en Duna, tests/puerto_libre.py elige uno y se pasa por argumentos.
if command -v python3 > /dev/null; then
    tmp=${TMPDIR:-/tmp}
    # El puerto que anunció un servidor en Python ("listo <puerto>" en el archivo $1).
    listo() {
        for i in $(seq 1 50); do
            p=$(sed -n 's/^listo \([0-9][0-9]*\)$/\1/p' "$1" 2>/dev/null)
            [ -n "$p" ] && { echo "$p"; return; }
            sleep 0.1
        done
    }

    # Un servidor de chat y dos clientes.
    p=$(python3 -I tests/puerto_libre.py)
    $DUNAC run examples/chat.duna -- "$p" > "$tmp/duna_chat.$$" 2>&1 &
    srv=$!
    cli=$(python3 -I tests/red_cliente.py "$p" 2>&1)
    wait $srv
    out="$(cat "$tmp/duna_chat.$$")
$cli"
    rm -f "$tmp/duna_chat.$$"
    if [ "$out" = "$(cat tests/salidas/chat_red.txt)" ]; then pass; else bad "red (examples/chat.duna)" "$out"; fi

    # Una conexión saliente (connect) a un servidor en Python.
    python3 -I tests/red_servidor.py > "$tmp/duna_srv.$$" 2>&1 &
    py=$!
    out=$($DUNAC run tests/red_saliente.duna -- "$(listo "$tmp/duna_srv.$$")" 2>&1 < /dev/null)
    wait $py
    rm -f "$tmp/duna_srv.$$"
    if [ "$out" = "$(cat tests/salidas/red_saliente.txt)" ]; then pass; else bad "red saliente (tests/red_saliente.duna)" "$out"; fi

    # Red binaria: connect_binary contra un servidor en Python.
    python3 -I tests/binario_servidor.py > "$tmp/duna_bin.$$" 2>&1 &
    py=$!
    out=$($DUNAC run tests/binario_cliente.duna -- "$(listo "$tmp/duna_bin.$$")" 2>&1 < /dev/null)
    wait $py
    if [ "$out" = "$(cat tests/salidas/binario_cliente.txt)" ] && grep -q "cerrado por el cliente: True" "$tmp/duna_bin.$$"; then pass
    else bad "red binaria (tests/binario_cliente.duna)" "$out$(cat "$tmp/duna_bin.$$")"; fi
    rm -f "$tmp/duna_bin.$$"

    # packages/redis con connect_stream contra un Redis falso en Python, que parte las
    # respuestas en trozos al azar (con run y con jit).
    for modo in run jit; do
        python3 -I tests/redis/servidor.py > "$tmp/duna_redis.$$" 2>&1 &
        py=$!
        out=$($DUNAC $modo tests/redis/cliente.duna -- "$(listo "$tmp/duna_redis.$$")" 2>&1 < /dev/null)
        wait $py
        rm -f "$tmp/duna_redis.$$"
        if [ "$out" = "$(cat tests/redis/cliente.txt)" ]; then pass; else bad "redis $modo (tests/redis/cliente.duna)" "$out"; fi
    done

    # packages/websocket en los dos papeles, con run y con jit: como servidor, contra un
    # cliente escrito a mano en Python (tests/websocket/cliente.py), y como cliente,
    # contra un servidor escrito a mano (tests/websocket/servidor.py). Cada lado
    # escribe lo que vio, y se comparan los dos.
    for modo in run jit; do
        p=$(python3 tests/puerto_libre.py)
        $DUNAC $modo tests/websocket/servidor.duna -- "$p" > "$tmp/duna_ws.$$" 2>&1 < /dev/null &
        dn=$!
        py=$(python3 -I tests/websocket/cliente.py "$p" 2>&1)
        wait $dn
        out="$(cat "$tmp/duna_ws.$$")
-- cliente
$py"
        if [ "$out" = "$(cat tests/websocket/servidor.txt)" ]; then pass; else bad "websocket servidor $modo (tests/websocket/servidor.duna)" "$out"; fi
        python3 -I tests/websocket/servidor.py > "$tmp/duna_ws.$$" 2>&1 &
        py=$!
        out=$($DUNAC $modo tests/websocket/cliente.duna -- "$(listo "$tmp/duna_ws.$$")" 2>&1 < /dev/null)
        wait $py
        out="$out
-- servidor
$(sed 1d "$tmp/duna_ws.$$")"
        rm -f "$tmp/duna_ws.$$"
        if [ "$out" = "$(cat tests/websocket/cliente.txt)" ]; then pass; else bad "websocket cliente $modo (tests/websocket/cliente.duna)" "$out"; fi
    done

    # connect_tls contra un servidor TLS en Python (si Python tiene ssl y hay OpenSSL 3):
    # con el certificado de prueba como confiable, y sin él (tiene que rechazarlo).
    if python3 -I -c "import ssl" 2>/dev/null; then
        python3 -I tests/tls/servidor.py > "$tmp/duna_tls.$$" 2>&1 &
        py=$!
        p=$(listo "$tmp/duna_tls.$$")
        out=$(SSL_CERT_FILE=tests/tls/cert.pem $DUNAC run tests/tls/cliente.duna -- "$p" 2>&1 < /dev/null)
        if [ "$out" = "$(cat tests/salidas/tls.txt)" ]; then pass
        elif echo "$out" | grep -q "OpenSSL 3"; then pass  # sin libssl: el error claro también vale
        else bad "tls (tests/tls/cliente.duna)" "$out"; fi
        out=$(SSL_CERT_FILE=/dev/null SSL_CERT_DIR=/dev/null $DUNAC run tests/tls/cliente.duna -- "$p" 2>&1 < /dev/null)
        if echo "$out" | grep -q "no es válido\|is not valid\|OpenSSL 3"; then pass; else bad "tls: certificado no confiable" "$out"; fi
        wait $py
        rm -f "$tmp/duna_tls.$$"
    fi

    # Proyecto de referencia 2 (examples/web_service): el servidor de notas y su
    # cliente, dos vueltas con el mismo archivo (la segunda encuentra lo guardado).
    arch="$tmp/duna_notas.$$.txt"
    rm -f "$arch"
    out=""
    for vuelta in 1 2; do
        rm -f "$tmp/duna_web.$$"  # que listo no lea el puerto de la vuelta anterior
        $DUNAC run examples/web_service/servidor.duna -- "$(python3 -I tests/puerto_libre.py)" "$arch" > "$tmp/duna_web.$$" 2>&1 < /dev/null &
        srv=$!
        p=$(listo "$tmp/duna_web.$$")
        cli=$($DUNAC run examples/web_service/cliente.duna -- "http://127.0.0.1:$p" 2>&1 < /dev/null)
        wait $srv
        out="$out$cli
$(grep -v '^listo ' "$tmp/duna_web.$$")
"
    done
    rm -f "$tmp/duna_web.$$" "$arch"
    if [ "$out" = "$(cat tests/salidas/servicio_web.txt)
" ]; then pass; else bad "servicio web (examples/web_service)" "$out"; fi

    # HTTP: el servidor de Duna con un cliente en Python, y el cliente de Duna con un
    # servidor en Python (en http, y en https con el certificado de tests/tls).
    set -- $(python3 -I tests/puerto_libre.py 2)
    $DUNAC run tests/http_servidor.duna -- "$1" "$2" > "$tmp/duna_http.$$" 2>&1 < /dev/null &
    srv=$!
    cli=$(timeout 60 python3 -I -u tests/http_peticiones.py "$1" "$2" 2>&1)
    wait $srv
    out="$(cat "$tmp/duna_http.$$")
$cli"
    rm -f "$tmp/duna_http.$$"
    if [ "$out" = "$(cat tests/salidas/http_servidor.txt)" ]; then pass; else bad "http (tests/http_servidor.duna)" "$out"; fi
    for esquema in http https; do
        case $esquema in
            https) python3 -I -c "import ssl" 2>/dev/null || continue; set -- 0 tests/tls/cert.pem tests/tls/clave.pem; host=localhost ;;
            *) set -- 0; host=127.0.0.1 ;;
        esac
        timeout 60 python3 -I tests/http_servidor.py "$@" > "$tmp/duna_https.$$" 2>&1 &
        py=$!
        url="$esquema://$host:$(listo "$tmp/duna_https.$$")"
        out=$(SSL_CERT_FILE=tests/tls/cert.pem $DUNAC run tests/http_cliente.duna -- "$url" 2>&1 < /dev/null)
        wait $py
        rm -f "$tmp/duna_https.$$"
        if [ "$out" = "$(cat tests/salidas/http_cliente.txt)" ]; then pass
        else case $esquema in https) echo "$out" | grep -q "OpenSSL 3" && { pass; continue; } ;; esac
             bad "http cliente $url (tests/http_cliente.duna)" "$out"; fi
    done
fi

echo "$ok bien, $fail mal"
[ "$fail" -eq 0 ]
