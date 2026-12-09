#!/bin/sh
# dunac pkg: paquetes en repositorios git locales (DUNA_REPOS=file://...), con una
# caché propia. Imprime "ok" o lo que salió mal.
export DUNA_LANG=en  # los mensajes, en inglés
cd "$(dirname "$0")/.." || exit 1
command -v git > /dev/null || { echo ok; exit 0; }  # sin git no hay paquetes
DUNAC=$PWD/build/dunac
d=$(mktemp -d) || exit 1
trap 'rm -rf "$d"' EXIT
export DUNA_CACHE="$d/cache" DUNA_REPOS="file://$d/repos"
g() { r0=$1; shift; git -C "$r0" -c user.name=prueba -c user.email=prueba@prueba -c commit.gpgsign=false -c tag.gpgsign=false "$@"; }
falla() { echo "$1"; [ -n "$2" ] && printf '%s\n' "$2"; exit 1; }
publicar() {  # publicar <repo> <tag>: commit de todo y tag
    r="$d/repos/$1"
    git -C "$r" add -A > /dev/null && g "$r" commit -q --allow-empty -m "$2" && g "$r" tag "$2" || falla "git falló en $1"
}

# ejemplo.com/beto/util: v0.1.0 y v0.2.0.
u="$d/repos/ejemplo.com/beto/util"
mkdir -p "$u" && git init -q "$u"
printf '[package]\nname = "util"\nversion = "v0.1.0"\n' > "$u/duna.toml"
echo 'fn doble(x: int) int = x * 2' > "$u/util.duna"
publicar ejemplo.com/beto/util v0.1.0
echo 'fn triple(x: int) int = x * 3' >> "$u/util.duna"
publicar ejemplo.com/beto/util v0.2.0

# ejemplo.com/ana/saludo-duna (se llama saludo): v1.0.0; v1.1.0 usa util v0.1.0
# y trae un archivo más (extra.duna); v2.0.0 no se elige con update.
s="$d/repos/ejemplo.com/ana/saludo-duna"
mkdir -p "$s" && git init -q "$s"
printf '[package]\nname = "saludo"\n' > "$s/duna.toml"
echo 'fn hola(n: string) string = "hola {n}"' > "$s/saludo.duna"
publicar ejemplo.com/ana/saludo-duna v1.0.0
printf '[package]\nname = "saludo"\n\n[deps]\n"ejemplo.com/beto/util" = "v0.1.0"\n' > "$s/duna.toml"
printf 'use "ejemplo.com/beto/util"\nfn hola(n: string) string = "hola {n} x{util.doble(2)}"\n' > "$s/saludo.duna"
echo 'fn chau() string = "chau"' > "$s/extra.duna"
publicar ejemplo.com/ana/saludo-duna v1.1.0
publicar ejemplo.com/ana/saludo-duna v2.0.0

p="$d/proyecto"
mkdir -p "$p" && cd "$p" || exit 1
cat > main.duna << 'FIN'
use "ejemplo.com/ana/saludo-duna"
init { print(saludo.hola("mundo")) }
FIN

# Sin duna.toml.
out=$($DUNAC run main.duna 2>&1)
case "$out" in *"there is no duna.toml"*"dunac pkg init"*) ;; *) falla "sin duna.toml" "$out" ;; esac
out=$($DUNAC pkg init juego 2>&1) || falla "pkg init" "$out"
grep -q 'name = "juego"' duna.toml || falla "init: name" "$(cat duna.toml)"

# Sin la dependencia.
out=$($DUNAC run main.duna 2>&1)
case "$out" in *"is not among the dependencies"*"dunac pkg add ejemplo.com/ana/saludo-duna"*) ;; *) falla "sin dep" "$out" ;; esac

# add con versión; después, con util pedido directamente más nuevo (selección mínima).
out=$($DUNAC pkg add ejemplo.com/ana/saludo-duna@v1.0.0 2>&1) || falla "add" "$out"
[ "$($DUNAC run main.duna 2>&1)" = "hola mundo" ] || falla "run v1.0.0" "$($DUNAC run main.duna 2>&1)"
out=$($DUNAC pkg add ejemplo.com/ana/saludo-duna@v1.1.0 ejemplo.com/beto/util@v0.2.0 2>&1) || falla "add 2" "$out"
[ "$($DUNAC run main.duna 2>&1)" = "hola mundo x4" ] || falla "run v1.1.0" "$($DUNAC run main.duna 2>&1)"
out=$($DUNAC pkg list 2>&1)
[ "$out" = "ejemplo.com/ana/saludo-duna v1.1.0
ejemplo.com/beto/util v0.2.0" ] || falla "list" "$out"

# Sin util directo: queda v0.1.0, la que pide saludo, como indirecta.
$DUNAC pkg remove ejemplo.com/beto/util > /dev/null 2>&1 || falla "remove"
out=$($DUNAC pkg list 2>&1)
[ "$out" = "ejemplo.com/ana/saludo-duna v1.1.0
ejemplo.com/beto/util v0.1.0 (indirect)" ] || falla "list tras remove" "$out"

# Un archivo del paquete: use "ruta/extra".
printf 'use "ejemplo.com/ana/saludo-duna/extra"\ninit { print(extra.chau()) }\n' > otro.duna
[ "$($DUNAC run otro.duna 2>&1)" = "chau" ] || falla "subarchivo" "$($DUNAC run otro.duna 2>&1)"

# update: de v1.0.0 a v1.1.0 (no a v2.0.0, otra versión mayor).
$DUNAC pkg add ejemplo.com/ana/saludo-duna@v1.0.0 > /dev/null 2>&1
$DUNAC pkg update > /dev/null 2>&1 || falla "update"
grep -q '"ejemplo.com/ana/saludo-duna" = "v1.1.0"' duna.toml || falla "update: versión" "$(cat duna.toml)"
out=$($DUNAC pkg update 2>&1)
[ "$out" = "all up to date" ] || falla "update 2" "$out"
# add sin versión: la última.
$DUNAC pkg add ejemplo.com/beto/util > /dev/null 2>&1
grep -q '"ejemplo.com/beto/util" = "v0.2.0"' duna.toml || falla "add sin versión" "$(cat duna.toml)"

# Sin la caché: run avisa; sync descarga lo del lock.
rm -rf "$DUNA_CACHE"
out=$($DUNAC run main.duna 2>&1)
case "$out" in *"is not downloaded"*"dunac pkg sync"*) ;; *) falla "sin caché" "$out" ;; esac
$DUNAC pkg sync > /dev/null 2>&1 || falla "sync"
[ "$($DUNAC run main.duna 2>&1)" = "hola mundo x4" ] || falla "run tras sync"

# vendor/: los paquetes dentro del proyecto; compila sin la caché.
out=$($DUNAC pkg vendor 2>&1) || falla "vendor" "$out"
[ -f vendor/ejemplo.com/beto/util/util.duna ] || falla "vendor: archivos" "$(find vendor)"
mv "$DUNA_CACHE" "$d/cache.guardada"
[ "$($DUNAC run main.duna 2>&1)" = "hola mundo x4" ] || falla "run con vendor" "$($DUNAC run main.duna 2>&1)"
out=$($DUNAC pkg verify 2>&1)
case "$out" in *"vendor/ejemplo.com/beto/util: ok"*) ;; *) falla "verify vendor" "$out" ;; esac
echo '# otro' >> vendor/duna.lock
out=$($DUNAC run main.duna 2>&1)
case "$out" in *"vendor/ does not match duna.lock"*"dunac pkg vendor"*) ;; *) falla "vendor viejo" "$out" ;; esac
rm -rf vendor
mv "$d/cache.guardada" "$DUNA_CACHE"

# Alguien cambia un archivo en la caché: verify y sync lo notan.
echo '// cambiado' >> "$DUNA_CACHE/ejemplo.com/beto/util@v0.2.0/util.duna"
out=$($DUNAC pkg verify 2>&1) && falla "verify debió fallar" "$out"
case "$out" in *"util v0.2.0: MODIFIED"*) ;; *) falla "verify" "$out" ;; esac
out=$($DUNAC pkg sync 2>&1) && falla "sync debió fallar" "$out"
case "$out" in *"do not match duna.lock"*) ;; *) falla "sync modificado" "$out" ;; esac
rm -rf "$DUNA_CACHE/ejemplo.com/beto/util@v0.2.0"

# Un tag movido (la misma versión con otros archivos): el lock lo detecta.
echo 'fn cuadruple(x: int) int = x * 4' >> "$u/util.duna"
git -C "$u" add -A && g "$u" commit -q -m otro && g "$u" tag -f v0.2.0 > /dev/null 2>&1
out=$($DUNAC pkg sync 2>&1) && falla "tag movido" "$out"
case "$out" in *"do not match duna.lock"*) ;; *) falla "tag movido" "$out" ;; esac

# [replace]: una copia local en lugar del repositorio.
mkdir -p "$d/local" && printf '[package]\nname = "saludo"\n' > "$d/local/duna.toml"
echo 'fn hola(n: string) string = "local {n}"' > "$d/local/saludo.duna"
printf '\n[replace]\n"ejemplo.com/ana/saludo-duna" = "../local"\n' >> duna.toml
[ "$($DUNAC run main.duna 2>&1)" = "local mundo" ] || falla "replace" "$($DUNAC run main.duna 2>&1)"
out=$($DUNAC pkg list 2>&1)
[ "$out" = "ejemplo.com/ana/saludo-duna v1.1.0 => ../local
ejemplo.com/beto/util v0.2.0" ] || falla "list con replace" "$out"
printf '"ejemplo.com/nadie/nada" = "../no-existe"\n' >> duna.toml
out=$($DUNAC pkg list 2>&1)
[ "$out" = "ejemplo.com/ana/saludo-duna v1.1.0 => ../local
ejemplo.com/beto/util v0.2.0
ejemplo.com/nadie/nada => ../no-existe (unused) (the folder does not exist)" ] || falla "list con replace sin carpeta" "$out"
sed -i '/no-existe/d' duna.toml

# libs: un paquete pide una biblioteca de C (libm), con run y con jit; un nombre
# que parece una opción del enlazador se rechaza.
# (round: la cbrt de glibc da 3.0000000000000004, la de musl da 3 exacto.)
printf '[package]\nname = "saludo"\nlibs = "m"\n' > "$d/local/duna.toml"
printf 'extern fn cbrt(x: float) float\nfn hola(n: string) string = "raiz {round(unsafe { cbrt(27.0) })} {n}"\n' > "$d/local/saludo.duna"
[ "$($DUNAC run main.duna 2>&1)" = "raiz 3.0 mundo" ] || falla "libs (run)" "$($DUNAC run main.duna 2>&1)"
[ "$($DUNAC jit main.duna 2>&1)" = "raiz 3.0 mundo" ] || falla "libs (jit)" "$($DUNAC jit main.duna 2>&1)"
# El paquete en su propia carpeta (sus pruebas, por ejemplo) también enlaza sus libs.
printf 'use "saludo.duna"\ninit { print(saludo.hola("adentro")) }\n' > "$d/local/probar.duna"
[ "$(cd "$d/local" && $DUNAC run probar.duna 2>&1)" = "raiz 3.0 adentro" ] || falla "libs propias" "$(cd "$d/local" && $DUNAC run probar.duna 2>&1)"
printf '[package]\nname = "saludo"\nlibs = "-Wl,-x"\n' > "$d/local/duna.toml"
out=$($DUNAC run main.duna 2>&1) && falla "libs con opción" "$out"
case "$out" in *"invalid name"*) ;; *) falla "libs con opción" "$out" ;; esac

# Versiones mayores: saludo v1.1.0 pide util v0.1.0 y otro v1.0.0 pide util v1.0.0.
# Sin elegir una en [deps] es un error; elegida, un aviso que nombra a quién no le sirve.
echo 'fn doble(x: int) int = x + x' > "$u/util.duna"
publicar ejemplo.com/beto/util v1.0.0
o="$d/repos/ejemplo.com/caro/otro"
mkdir -p "$o" && git init -q "$o"
printf '[package]\nname = "otro"\n\n[deps]\n"ejemplo.com/beto/util" = "v1.0.0"\n' > "$o/duna.toml"
echo 'fn nada() int = 0' > "$o/otro.duna"
publicar ejemplo.com/caro/otro v1.0.0
mkdir -p "$d/mayores" && cd "$d/mayores" || exit 1
$DUNAC pkg init > /dev/null 2>&1 || falla "init mayores"
$DUNAC pkg add ejemplo.com/ana/saludo-duna@v1.1.0 > /dev/null 2>&1 || falla "add saludo (mayores)"
out=$($DUNAC pkg add ejemplo.com/caro/otro@v1.0.0 2>&1) && falla "mayores: debió fallar" "$out"
case "$out" in *"different major versions are required of ejemplo.com/beto/util"*"v0.1.0 is required by ejemplo.com/ana/saludo-duna@v1.1.0"*"v1.0.0 is required by ejemplo.com/caro/otro@v1.0.0"*"dunac pkg add ejemplo.com/beto/util@v1.0.0"*) ;;
    *) falla "mayores: mensaje" "$out" ;; esac
grep -q otro duna.toml && falla "mayores: no debió escribir duna.toml" "$(cat duna.toml)"
out=$($DUNAC pkg add ejemplo.com/caro/otro@v1.0.0 ejemplo.com/beto/util@v1.0.0 2>&1) || falla "mayores: elegida" "$out"
case "$out" in *"warning: ejemplo.com/beto/util stays at major version v1"*"v0.1.0 is required by ejemplo.com/ana/saludo-duna@v1.1.0"*) ;;
    *) falla "mayores: aviso" "$out" ;; esac
grep -q 'beto/util v1.0.0' duna.lock || falla "mayores: lock" "$(cat duna.lock)"
out=$($DUNAC pkg add ejemplo.com/beto/util@v0.2.0 2>&1) || falla "mayores: volver a v0" "$out"
case "$out" in *"v1.0.0 is required by ejemplo.com/caro/otro@v1.0.0"*"ejemplo.com/beto/util v1.0.0 -> v0.2.0 (another major version"*) ;;
    *) falla "mayores: cambio de mayor" "$out" ;; esac
cd "$p" || exit 1

# Rutas y versiones no válidas.
out=$($DUNAC pkg add ejemplo.com/../x 2>&1) && falla "ruta mala" "$out"
out=$($DUNAC pkg add ejemplo.com/a/b@1.x 2>&1) && falla "versión mala" "$out"
out=$($DUNAC pkg add ejemplo.com/nadie/nada 2>&1) && falla "repo inexistente" "$out"
echo ok
