#!/bin/sh
# Descarga el rootfs oficial de Void Linux (glibc), verifica su SHA-256 e instala
# gcc y valgrind dentro, sin root (user namespace con bwrap).
set -e
V=20250202
F=void-x86_64-ROOTFS-$V.tar.xz
D=${DUNA_GLIBC_DIR:-$HOME/.cache/duna-glibc}
mkdir -p "$D/root"
cd "$D"
[ -f "$F" ] || curl -sSfLO "https://repo-default.voidlinux.org/live/current/$F"
curl -sSfL https://repo-default.voidlinux.org/live/current/sha256sum.txt | grep " $F\$\|($F)" | sha256sum -c -
[ -x root/bin/sh ] || tar -xf "$F" -C root
bwrap --bind root / --dev /dev --proc /proc --ro-bind /etc/resolv.conf /etc/resolv.conf \
    --unshare-user --uid 0 --gid 0 --unshare-pid --die-with-parent /bin/sh -c \
    'xbps-install -Syu xbps && xbps-install -Syu && xbps-install -y gcc valgrind valgrind-devel libsanitizer-devel'
echo "entorno glibc listo en $D/root"
