# Duna en Android

Objetivo: dos apps al estilo de LÖVE. Un **ejecutor** con `dunac jit` y gráficos, que
abre programas `.duna`, y un **IDE** (editor con CodeMirror en un WebView) que arma
proyectos y los manda al ejecutor.

Estado: **etapa 0**, `dunac jit` compilado para aarch64-android y probado por `adb`.
Después vienen el APK ejecutor (SDL3, sandstorm en OpenGL ES 3, toques), el IDE y el
pulido.

## Herramientas

Todo vive fuera del repositorio, en `~/android-toolchain` (otra ruta con
`ANDROID_TOOLCHAIN`):

- `rootfs/`: un entorno glibc con JDK 21 y el SDK de Android (platform 36,
  build-tools 36.0.0, NDK 29.0.14206865). El NDK son binarios glibc; si el
  sistema es musl, `android/entorno.sh` los corre ahí adentro con `bwrap`.
- `fuentes/llvm-project/`: el código de LLVM 21.1.8 (`llvm`, `cmake` y
  `third-party` de la página de versiones de LLVM).
- `llvm-android/`: LLVM compilado para aarch64-android (lo arma `android/llvm.sh`).

En el sistema hacen falta `cmake`, `ninja`, `bwrap`, `llvm-ar`, `llvm-nm` y un
`llvm-tblgen` de la **misma versión** que el código de LLVM.

## Compilar

```sh
android/llvm.sh                      # una vez: LLVM para Android (~40 min con 8 núcleos)
make -f android/Makefile             # build/android/dunac
```

`android/bin/aarch64-clang` y `aarch64-clang++` son el clang del NDK apuntando a
Android 8 (API 26) a través del entorno. Los binarios usan páginas de 16 KB, como
pide Android 15.

## Probar por adb

```sh
adb push build/android/dunac /data/local/tmp/
adb push lib /data/local/tmp/duna-lib
adb push examples/hola.duna /data/local/tmp/
adb shell 'cd /data/local/tmp && DUNA_LIB=duna-lib ./dunac jit hola.duna'
```

`adb` está en el entorno: `android/entorno.sh adb devices`.
