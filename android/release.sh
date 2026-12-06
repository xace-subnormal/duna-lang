#!/bin/sh
# Arma los dos APK firmados con la llave de release (ver firma-release.sh) y los deja
# en build/android/release/, listos para publicar. Pide la contraseña sin mostrarla
# (o la toma de DUNA_FIRMA_CLAVE).
#
#   android/release.sh [~/duna-release.jks]
set -eu
d=$(cd "$(dirname "$0")" && pwd)
r=$(cd "$d/.." && pwd)
. "$d/config.sh"
llave="${1:-${DUNA_FIRMA:-$HOME/duna-release.jks}}"
[ -f "$llave" ] || { echo "no está $llave (se crea con android/firma-release.sh)" >&2; exit 1; }
if [ -z "${DUNA_FIRMA_CLAVE:-}" ]; then
    printf 'Contraseña de %s: ' "$llave"
    trap 'stty echo' EXIT INT TERM
    stty -echo
    read -r DUNA_FIRMA_CLAVE
    stty echo
    echo
fi
DUNA_FIRMA="$llave"
export DUNA_FIRMA DUNA_FIRMA_CLAVE

"$d/apk-ejecutor.sh"
"$d/apk-ide.sh"

# Las dos tienen que llevar la misma llave (el IDE usa el revisor del ejecutor).
bt=/opt/android-sdk/build-tools/$BUILD_TOOLS
huella() { "$ENTORNO" $bt/apksigner verify --print-certs "$1" | sed -n 's/.*SHA-256 digest: //p' | head -1; }
e=$(huella "$r/build/android/duna-ejecutor.apk")
i=$(huella "$r/build/android/duna-ide.apk")
[ -n "$e" ] && [ "$e" = "$i" ] || { echo "las firmas no coinciden: $e / $i" >&2; exit 1; }

o="$r/build/android/release"
mkdir -p "$o"
cp "$r/build/android/duna-ejecutor.apk" "$o/duna-ejecutor-$VERSION.apk"
cp "$r/build/android/duna-ide.apk" "$o/duna-ide-$VERSION.apk"
(cd "$o" && sha256sum "duna-ejecutor-$VERSION.apk" "duna-ide-$VERSION.apk" > "SHA256SUMS-$VERSION.txt")
echo
echo "firma (SHA-256 del certificado): $e"
ls -la "$o"
