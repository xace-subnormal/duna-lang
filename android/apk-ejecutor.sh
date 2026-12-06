#!/bin/sh
# Arma build/android/duna-ejecutor.apk sin Gradle: javac + d8 (las clases de SDL y
# las del ejecutor), aapt2 (manifiesto y assets: lib/ y ejemplos), las bibliotecas
# nativas sin símbolos y comprimidas, y la firma de prueba.
set -eu
d=$(cd "$(dirname "$0")" && pwd)
r=$(cd "$d/.." && pwd)
. "$d/config.sh"
E="$d/entorno.sh"
BT=/opt/android-sdk/build-tools/$BUILD_TOOLS
JAR=/opt/android-sdk/platforms/android-36/android.jar
o="$r/build/android/apk"

[ -f "$SDL_ANDROID/libSDL3.so" ] || "$d/sdl.sh"
make -C "$r" -f android/Makefile -j8 build/android/libmain.so

rm -rf "$o" && mkdir -p "$o/clases" "$o/lib/arm64-v8a" "$o/assets/ejemplos"

# Nativas: sin símbolos (libmain exporta solo lo que busca Java: ver exporta.map).
llvm-strip --strip-all -o "$o/lib/arm64-v8a/libmain.so" "$r/build/android/libmain.so"
llvm-strip --strip-all -o "$o/lib/arm64-v8a/libSDL3.so" "$SDL_ANDROID/libSDL3.so"
"$E" cp "$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$o/cxx.so"
llvm-strip --strip-all -o "$o/lib/arm64-v8a/libc++_shared.so" "$o/cxx.so"

# Assets: la biblioteca estándar y los ejemplos que no necesitan el escritorio.
cp -r "$r/lib" "$o/assets/lib"
for f in "$r"/examples/*.duna "$r"/examples/sandstorm/*.duna; do cp "$f" "$o/assets/ejemplos/"; done
for ej in bastion bastion_gpu; do mkdir -p "$o/assets/ejemplos/$ej" && cp "$r"/examples/$ej/*.duna "$o/assets/ejemplos/$ej/"; done

# Java → dex
find "$SDL_ANDROID/java" "$d/ejecutor/java" -name '*.java' > "$o/fuentes.txt"
"$E" javac -nowarn --release 11 -encoding UTF-8 -classpath "$JAR" -d "$o/clases" @"$o/fuentes.txt" \
    > "$o/javac.log" 2>&1 || { grep -v "^warning: \[options\]" "$o/javac.log"; exit 1; }
"$E" sh -c "cd '$o/clases' && $BT/d8 --release --min-api $ANDROID_API --lib $JAR --output '$o' \$(find . -name '*.class')"

# Manifiesto + assets → apk; después el dex y las nativas.
"$E" $BT/aapt2 link -o "$o/base.apk" --manifest "$d/ejecutor/AndroidManifest.xml" -I "$JAR" \
    --min-sdk-version $ANDROID_API --target-sdk-version 36 -A "$o/assets"
python3 - "$o" <<'PY'
import sys, zipfile, os
o = sys.argv[1]
with zipfile.ZipFile(o + "/base.apk", "a") as z:
    z.write(o + "/classes.dex", "classes.dex", zipfile.ZIP_DEFLATED)
    for n in sorted(os.listdir(o + "/lib/arm64-v8a")):
        # Comprimidas: el APK pesa la mitad; Android las descomprime al instalar.
        z.write(o + "/lib/arm64-v8a/" + n, "lib/arm64-v8a/" + n, zipfile.ZIP_DEFLATED, 9)
PY
"$E" $BT/zipalign -P 16 -f 4 "$o/base.apk" "$o/alineado.apk"

if [ ! -f "$FIRMA" ]; then
    mkdir -p "$(dirname "$FIRMA")"
    "$E" keytool -genkeypair -keystore "$FIRMA" -alias duna -storepass "$FIRMA_CLAVE" -keypass "$FIRMA_CLAVE" \
        -dname "CN=Duna (prueba)" -keyalg RSA -keysize 2048 -validity 10000 2>/dev/null
fi
"$E" $BT/apksigner sign --ks "$FIRMA" --ks-pass pass:"$FIRMA_CLAVE" --out "$r/build/android/duna-ejecutor.apk" \
    "$o/alineado.apk"
ls -la "$r/build/android/duna-ejecutor.apk"
