# Versiones y rutas comunes de los scripts de android/ (se usa con `.`).
NDK_VERSION=29.0.14206865
BUILD_TOOLS=36.0.0
ANDROID_API=26                      # minSdk: Android 8
LLVM_VERSION=21.1.8                 # la misma que dunac en el escritorio
ANDROID_TOOLCHAIN="${ANDROID_TOOLCHAIN:-$HOME/android-toolchain}"
NDK=/opt/android-sdk/ndk/$NDK_VERSION   # dentro del entorno
NDK_BIN=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
LLVM_SRC="$ANDROID_TOOLCHAIN/fuentes/llvm-project/llvm"
LLVM_ANDROID="$ANDROID_TOOLCHAIN/llvm-android"   # instalación de LLVM para aarch64-android
SDL_VERSION=3.4.20
SDL_SRC="$ANDROID_TOOLCHAIN/fuentes/SDL3-$SDL_VERSION"
SDL_ANDROID="$ANDROID_TOOLCHAIN/sdl-android"     # libSDL3.so y las clases Java de SDL
ENTORNO="$(cd "$(dirname "$0")" && pwd)/entorno.sh"   # el script que hace `. config.sh` está en android/
# La versión de las dos apps (versionName y versionCode).
VERSION=0.10.0
VERSION_CODIGO=1000

# La firma. Sin más, la llave de prueba (se crea sola; no sirve para publicar). Para
# un release: DUNA_FIRMA=<llave .jks> y DUNA_FIRMA_CLAVE=<su contraseña> en el
# entorno (ver android/firma-release.sh).
FIRMA_PRUEBA="$ANDROID_TOOLCHAIN/firma/duna-prueba.jks"

# firmar <apk alineado> <apk firmado>
firmar() {
    _bt=/opt/android-sdk/build-tools/$BUILD_TOOLS
    if [ -n "${DUNA_FIRMA:-}" ]; then
        [ -n "${DUNA_FIRMA_CLAVE:-}" ] || { echo "falta DUNA_FIRMA_CLAVE (la contraseña de $DUNA_FIRMA)" >&2; return 1; }
        "$ENTORNO" $_bt/apksigner sign --ks "$DUNA_FIRMA" --ks-pass env:DUNA_FIRMA_CLAVE --out "$2" "$1"
        echo "firmado con $DUNA_FIRMA"
    else
        if [ ! -f "$FIRMA_PRUEBA" ]; then
            mkdir -p "$(dirname "$FIRMA_PRUEBA")"
            "$ENTORNO" keytool -genkeypair -keystore "$FIRMA_PRUEBA" -alias duna -storepass duna-prueba -keypass duna-prueba \
                -dname "CN=Duna (prueba)" -keyalg RSA -keysize 2048 -validity 10000 2>/dev/null
        fi
        "$ENTORNO" $_bt/apksigner sign --ks "$FIRMA_PRUEBA" --ks-pass pass:duna-prueba --out "$2" "$1"
        echo "firmado con la llave de prueba (para publicar: android/firma-release.sh)"
    fi
}
