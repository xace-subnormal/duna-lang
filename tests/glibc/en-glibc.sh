#!/bin/sh
# Ejecuta un comando dentro de un entorno Void Linux con glibc (sin root, con bwrap).
# El proyecto y /tmp se montan en la misma ruta. Prepara el entorno con preparar.sh.
# Si el sistema ya es glibc (Ubuntu, Debian, Fedora...), corre el comando directo.
if [ -z "${DUNA_GLIBC:-}" ] && getconf GNU_LIBC_VERSION >/dev/null 2>&1; then exec "$@"; fi
R=${DUNA_GLIBC:-$HOME/.cache/duna-glibc/root}
[ -x "$R/usr/bin/gcc" ] || { echo "no hay entorno glibc en $R: ejecuta tests/glibc/preparar.sh" >&2; exit 1; }
P=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$R$P" "$R/tmp"  # puntos de montaje dentro del rootfs
exec bwrap --ro-bind "$R" / --dev /dev --proc /proc --bind /tmp /tmp --bind "$P" "$P" \
    --chdir "$(pwd)" --unshare-pid --die-with-parent "$@"
