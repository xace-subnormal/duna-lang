#!/bin/sh
# Crea la llave para firmar los APK que se publican (una vez, y se guarda para
# siempre: Android solo acepta actualizaciones firmadas con la misma llave).
#
#   android/firma-release.sh [~/duna-release.jks]
#
# keytool pide la contraseña y los datos del certificado. Después, para armar los APK
# firmados con ella:
#
#   DUNA_SIGN_KEY=~/duna-release.jks DUNA_SIGN_PASSWORD='...' android/apk-runner.sh
#   DUNA_SIGN_KEY=~/duna-release.jks DUNA_SIGN_PASSWORD='...' android/apk-ide.sh
#
# Guarda la llave y su contraseña fuera del repositorio, con una copia de respaldo.
# Las dos apps tienen que ir firmadas con la misma: el IDE usa el revisor del
# ejecutor con un permiso de firma.
set -eu
d=$(cd "$(dirname "$0")" && pwd)
llave="${1:-$HOME/duna-release.jks}"
[ ! -e "$llave" ] || { echo "ya existe $llave: no la piso" >&2; exit 1; }
"$d/entorno.sh" keytool -genkeypair -keystore "$llave" -alias duna -keyalg RSA -keysize 4096 -validity 10000
chmod 600 "$llave"
echo "lista: $llave"
