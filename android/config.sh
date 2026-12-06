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
FIRMA="$ANDROID_TOOLCHAIN/firma/duna-prueba.jks"   # llave de prueba (no para publicar)
FIRMA_CLAVE=duna-prueba
