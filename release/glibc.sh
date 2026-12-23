#!/bin/sh
# Prepara lo que usa dunac dist --glibc (lo llama make glibc): una carpeta con
#   sysroot/         la glibc 2.31 de Debian 11: encabezados, archivos de arranque y
#                    bibliotecas para enlazar (no van con el programa: usa las de quien juega)
#   libSDL3.so.0     SDL 3.4, la que compila LWJGL para glibc 2.27 o más nueva. Carga X11,
#                    Wayland, PulseAudio y las demás solo si están. Esta sí va con el programa
# Lo que baja se comprueba con la suma escrita aquí. No instala nada en el sistema.
#
#   release/glibc.sh <carpeta>     necesita curl, ar, tar, xz y unzip (o python3)
set -eu
d=$1
[ "$(uname -s)-$(uname -m)" = Linux-x86_64 ] || { echo "make glibc: solo para Linux x86-64" >&2; exit 1; }
for c in curl ar tar xz sha256sum; do
    command -v "$c" > /dev/null || { echo "make glibc: falta $c" >&2; exit 1; }
done
DEBIAN=https://archive.debian.org/debian/pool/main
LWJGL=https://repo1.maven.org/maven2/org/lwjgl/lwjgl-sdl/3.4.3/lwjgl-sdl-3.4.3-natives-linux.jar

mkdir -p "$d"
d=$(cd "$d" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
rm -rf "$d/sysroot"
mkdir -p "$d/sysroot"

# bajar <url> <sha256> <carpeta donde se abre>
bajar() {
    echo "  $(basename "$1")"
    curl -sSfL --retry 3 -o "$t/p.deb" "$1"
    echo "$2  $t/p.deb" | sha256sum -c - > /dev/null || { echo "make glibc: la suma de $1 no coincide" >&2; exit 1; }
    mkdir -p "$3"
    (cd "$t" && ar x p.deb data.tar.xz)
    tar -xJf "$t/data.tar.xz" -C "$3"
}

bajar "$DEBIAN/g/glibc/libc6_2.31-13+deb11u11_amd64.deb" 05f7264da867b37f4c5ce49266b558ea1e81e05a9464f623152fca70f3550282 "$d/sysroot"
bajar "$DEBIAN/g/glibc/libc6-dev_2.31-13+deb11u11_amd64.deb" e7f7b45d9c5cfcf37609f0b6efd3c645272c812144703af89dfd32218fcb0fd3 "$d/sysroot"
bajar "$DEBIAN/l/linux/linux-libc-dev_5.10.223-1_amd64.deb" e3be603bd12377bb90fcfb0f2048ca3a81c886e49d6f09945b82159d1c54f7b2 "$d/sysroot"

# Los enlaces a rutas absolutas (/lib/...) apuntarían a las del sistema, no a las de aquí.
find "$d/sysroot" -type l | while IFS= read -r l; do
    a=$(readlink "$l")
    case "$a" in /*) ln -sfn "$d/sysroot$a" "$l" && cp -L "$l" "$l.tmp" 2> /dev/null && mv -f "$l.tmp" "$l" || rm -f "$l" ;; esac
done
rm -rf "$d/sysroot/usr/share" "$d/sysroot/usr/lib/x86_64-linux-gnu/gconv"

# La SDL3, dentro de un .jar (un .zip).
echo "  $(basename "$LWJGL")"
curl -sSfL --retry 3 -o "$t/sdl.jar" "$LWJGL"
echo "e1880683a4af33299e9a1b8d7ec1799bed8fb709064ea08dcc2a15cd1101c0b3  $t/sdl.jar" | sha256sum -c - > /dev/null ||
    { echo "make glibc: la suma de $LWJGL no coincide" >&2; exit 1; }
so=linux/x64/org/lwjgl/sdl/libSDL3.so
if command -v unzip > /dev/null; then unzip -p "$t/sdl.jar" "$so" > "$t/sdl.so"
else python3 -I -c 'import sys, zipfile; sys.stdout.buffer.write(zipfile.ZipFile(sys.argv[1]).read(sys.argv[2]))' "$t/sdl.jar" "$so" > "$t/sdl.so"; fi
mv "$t/sdl.so" "$d/libSDL3.so.0"
: > "$d/sysroot/listo"
echo "listo: dunac dist --glibc usa $d"
