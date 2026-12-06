#!/bin/sh
# Compila SDL3 para arm64 con ndk-build (dentro del entorno) y deja en $SDL_ANDROID
# libSDL3.so y las fuentes Java de SDLActivity, que el ejecutor usa tal cual.
set -eu
d=$(cd "$(dirname "$0")" && pwd)
. "$d/config.sh"
[ -d "$SDL_SRC" ] || { echo "falta el código de SDL3 en $SDL_SRC (ver android/README.md)" >&2; exit 1; }
o="$ANDROID_TOOLCHAIN/build-sdl-android"
mkdir -p "$o" "$SDL_ANDROID"
"$d/entorno.sh" "$NDK/ndk-build" -C "$SDL_SRC" -j8 \
    NDK_PROJECT_PATH=null APP_BUILD_SCRIPT="$SDL_SRC/Android.mk" APP_MODULES=SDL3 \
    APP_ABI=arm64-v8a APP_PLATFORM=android-$ANDROID_API APP_STL=c++_shared \
    NDK_OUT="$o/obj" NDK_LIBS_OUT="$o/libs" APP_SUPPORT_FLEXIBLE_PAGE_SIZES=true
cp "$o/libs/arm64-v8a/libSDL3.so" "$SDL_ANDROID/"
rm -rf "$SDL_ANDROID/java" && cp -r "$SDL_SRC/android-project/app/src/main/java" "$SDL_ANDROID/java"
echo "SDL3 para Android en $SDL_ANDROID"
