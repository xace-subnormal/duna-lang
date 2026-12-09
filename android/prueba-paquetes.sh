#!/bin/sh
# Prueba Paquetes.java (los paquetes del IDE) en la PC, contra dunac: el duna.lock y
# el vendor/ que escribe el IDE tienen que valerle a dunac, y el hash de un tarball
# (git archive, como los de GitHub) tiene que ser el mismo que el de un git clone.
# Imprime "ok" o lo que salió mal. Necesita el entorno de Android (por el JDK).
set -u
d=$(cd "$(dirname "$0")" && pwd)
r=$(cd "$d/.." && pwd)
E="$d/entorno.sh"
DUNAC="$r/build/dunac"
export DUNA_LANG=en
t=$(mktemp -d) || exit 1
trap 'rm -rf "$t"' EXIT
falla() { echo "$1"; [ -n "${2:-}" ] && printf '%s\n' "$2"; exit 1; }
g() { r0=$1; shift; git -C "$r0" -c user.name=prueba -c user.email=prueba@prueba -c commit.gpgsign=false -c tag.gpgsign=false "$@"; }

mkdir -p "$t/clases"
"$E" javac -nowarn --release 11 -encoding UTF-8 -d "$t/clases" "$d/ide/java/org/duna/ide/Paquetes.java" "$d/prueba-paquetes/Prueba.java" \
    > "$t/javac.log" 2>&1 || falla "javac" "$(cat "$t/javac.log")"
java() { "$E" env LC_ALL=C.UTF-8 java -cp "$t/clases" Prueba "$t/fuente" "$t/cache-ide" "$t/proyecto" "$@"; }

# Los repositorios (con archivos en subcarpetas y un nombre con ñ), sus tags y tarballs.
publicar() {  # publicar <ruta> <tag>
    rp="$t/repos/$1"
    git -C "$rp" add -A > /dev/null && g "$rp" commit -q --allow-empty -m "$2" && g "$rp" tag "$2" || falla "git"
    mkdir -p "$(dirname "$t/fuente/$1")"
    git -C "$rp" tag -l > "$t/fuente/$1.tags"
    n=$(basename "$1")
    git -C "$rp" archive --format=tar.gz --prefix="$n-${2#v}/" "$2" > "$t/fuente/$1@$2.tar.gz"
}
u="$t/repos/ejemplo.com/beto/util"
mkdir -p "$u/sub" && git init -q "$u"
printf '[package]\nname = "util"\n' > "$u/duna.toml"
echo 'fn doble(x: int) int = x * 2' > "$u/util.duna"
echo 'fn uno() int = 1' > "$u/sub/año.duna"
publicar ejemplo.com/beto/util v0.1.0
publicar ejemplo.com/beto/util v0.2.0
s="$t/repos/ejemplo.com/ana/saludo"
mkdir -p "$s" && git init -q "$s"
printf '[package]\nname = "saludo"\n\n[deps]\n"ejemplo.com/beto/util" = "v0.1.0"\n' > "$s/duna.toml"
printf 'use "ejemplo.com/beto/util"\nfn hola(n: string) string = "hola {n} x{util.doble(2)}"\n' > "$s/saludo.duna"
publicar ejemplo.com/ana/saludo v1.0.0

mkdir -p "$t/proyecto"
printf 'use "ejemplo.com/ana/saludo"\ninit { print(saludo.hola("mundo")) }\n' > "$t/proyecto/main.duna"
out=$(java add ejemplo.com/ana/saludo 2>&1) || falla "add" "$out"
[ "$out" = "+ ejemplo.com/ana/saludo v1.0.0
+ ejemplo.com/beto/util v0.1.0" ] || falla "add: salida" "$out"
grep -q 'name = "proyecto"' "$t/proyecto/duna.toml" || falla "duna.toml" "$(cat "$t/proyecto/duna.toml")"

# dunac compila con el vendor/ del IDE, sin caché ni red.
cd "$t/proyecto" || exit 1
out=$(DUNA_CACHE="$t/vacia" "$DUNAC" run main.duna 2>&1)
[ "$out" = "hola mundo x4" ] || falla "dunac run con vendor/ del IDE" "$out"
out=$(DUNA_CACHE="$t/vacia" "$DUNAC" pkg verify 2>&1)
case "$out" in *"vendor/ejemplo.com/beto/util: ok"*) ;; *) falla "verify del vendor del IDE" "$out" ;; esac

# git clone (dunac) da el mismo hash que el tarball (IDE): sync no se queja.
out=$(DUNA_CACHE="$t/cache-dunac" DUNA_REPOS="file://$t/repos" "$DUNAC" pkg sync 2>&1) || falla "dunac sync con el lock del IDE" "$out"
cp duna.lock "$t/lock-ide"
DUNA_CACHE="$t/cache-dunac" DUNA_REPOS="file://$t/repos" "$DUNAC" pkg vendor > /dev/null 2>&1 || falla "dunac vendor"
cmp -s duna.lock "$t/lock-ide" || falla "el lock cambió" "$(diff "$t/lock-ide" duna.lock)"

# Y al revés: lo que eligió dunac le vale al IDE (update a v0.2.0 de util).
DUNA_CACHE="$t/cache-dunac" DUNA_REPOS="file://$t/repos" "$DUNAC" pkg add ejemplo.com/beto/util@v0.2.0 > /dev/null 2>&1 || falla "dunac add"
out=$(java sync 2>&1) || falla "sync del IDE con el lock de dunac" "$out"
[ "$out" = "all up to date" ] || falla "sync del IDE" "$out"
out=$(java remove ejemplo.com/beto/util 2>&1) || falla "remove" "$out"
[ "$out" = "ejemplo.com/beto/util v0.2.0 -> v0.1.0" ] || falla "remove: salida" "$out"

# Versiones mayores: otro v1.0.0 pide util v1.0.0 y saludo pide util v0.1.0. Sin
# elegir en duna.toml es un error; elegida, un aviso. Lo mismo que dunac.
echo 'fn doble(x: int) int = x + x' > "$u/util.duna"
publicar ejemplo.com/beto/util v1.0.0
o="$t/repos/ejemplo.com/caro/otro"
mkdir -p "$o" && git init -q "$o"
printf '[package]\nname = "otro"\n\n[deps]\n"ejemplo.com/beto/util" = "v1.0.0"\n' > "$o/duna.toml"
echo 'fn nada() int = 0' > "$o/otro.duna"
publicar ejemplo.com/caro/otro v1.0.0
out=$(java add ejemplo.com/caro/otro@v1.0.0 2>&1) && falla "mayores: debió fallar" "$out"
case "$out" in *"different major versions are required of ejemplo.com/beto/util"*"v0.1.0 is required by ejemplo.com/ana/saludo@v1.0.0"*"v1.0.0 is required by ejemplo.com/caro/otro@v1.0.0"*) ;;
    *) falla "mayores: mensaje" "$out" ;; esac
java add ejemplo.com/beto/util@v1.0.0 > /dev/null 2>&1 || falla "mayores: elegir util"
out=$(java add ejemplo.com/caro/otro@v1.0.0 2>&1) || falla "mayores: con util elegido" "$out"
case "$out" in *"warning: ejemplo.com/beto/util stays at major version v1"*"v0.1.0 is required by ejemplo.com/ana/saludo@v1.0.0"*"+ ejemplo.com/caro/otro v1.0.0"*) ;;
    *) falla "mayores: aviso" "$out" ;; esac
out=$(DUNA_CACHE="$t/cache-dunac" DUNA_REPOS="file://$t/repos" "$DUNAC" pkg sync 2>&1) || falla "mayores: dunac sync" "$out"
case "$out" in *"stays at major version v1"*) ;; *) falla "mayores: aviso de dunac" "$out" ;; esac
java remove ejemplo.com/caro/otro > /dev/null 2>&1 || falla "mayores: quitar otro"
out=$(java remove ejemplo.com/beto/util 2>&1) || falla "mayores: quitar util" "$out"
[ "$out" = "ejemplo.com/beto/util v1.0.0 -> v0.1.0 (another major version: it may not be compatible)" ] || falla "mayores: vuelta" "$out"

# Un tarball distinto del lock: el IDE no lo usa.
rm -rf "$t/cache-ide"
echo 'fn otra() int = 2' >> "$s/saludo.duna"
git -C "$s" add -A && g "$s" commit -q -m otro && g "$s" tag -f v1.0.0 > /dev/null 2>&1
git -C "$s" archive --format=tar.gz --prefix=saludo-1.0.0/ v1.0.0 > "$t/fuente/ejemplo.com/ana/saludo@v1.0.0.tar.gz"
out=$(java sync 2>&1) && falla "tarball cambiado" "$out"
case "$out" in *"do not match duna.lock"*) ;; *) falla "tarball cambiado" "$out" ;; esac
echo ok
