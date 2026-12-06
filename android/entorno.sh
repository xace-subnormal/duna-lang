#!/bin/sh
# Corre un comando dentro del entorno glibc de ~/android-toolchain: el NDK y las
# build-tools de Android son binarios glibc, y el sistema puede ser musl. El $HOME y
# /tmp se ven en las mismas rutas, así que cmake y ninja del sistema pueden llamar al
# clang del NDK a través de los envoltorios de android/bin.
R="${ANDROID_TOOLCHAIN:-$HOME/android-toolchain}/rootfs"
[ -d "$R/opt/android-sdk" ] || { echo "falta $R (ver android/README.md)" >&2; exit 1; }
exec bwrap --unshare-user --uid "$(id -u)" --gid "$(id -g)" \
    --bind "$R" / --proc /proc --dev /dev --dev-bind-try /dev/bus/usb /dev/bus/usb --ro-bind /sys /sys --bind /tmp /tmp --bind "$HOME" "$HOME" \
    --ro-bind /etc/resolv.conf /etc/resolv.conf \
    --setenv JAVA_HOME /opt/jdk \
    --setenv PATH "$HOME/android-toolchain/node/bin:/opt/jdk/bin:/opt/android-sdk/platform-tools:/usr/bin:/bin" \
    --chdir "$PWD" "$@"
