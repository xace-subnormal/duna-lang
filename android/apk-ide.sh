#!/bin/sh
# Arma build/android/duna-ide.apk sin Gradle: el editor web (CodeMirror empaquetado
# con esbuild, ver ide/web), las clases Java (javac + d8), aapt2 y la firma de
# prueba. No tiene código nativo: los programas los corre el ejecutor.
set -eu
d=$(cd "$(dirname "$0")" && pwd)
r=$(cd "$d/.." && pwd)
. "$d/config.sh"
E="$d/entorno.sh"
BT=/opt/android-sdk/build-tools/$BUILD_TOOLS
JAR=/opt/android-sdk/platforms/android-36/android.jar
o="$r/build/android/ide"
npm="$r/build/android/ide-npm"

# Las dependencias del editor, con las versiones de package-lock.json.
if ! cmp -s "$d/ide/web/package-lock.json" "$npm/package-lock.json" 2>/dev/null; then
    mkdir -p "$npm"
    cp "$d/ide/web/package.json" "$d/ide/web/package-lock.json" "$npm/"
    "$E" sh -c "cd '$npm' && npm ci --no-audit --no-fund --loglevel=error"
fi

rm -rf "$o" && mkdir -p "$o/clases" "$o/assets/ide" "$o/assets/ejemplos" "$o/assets/tutorial" "$o/assets/tutorial-en"
"$E" node "$d/ide/web/construir.mjs" "$npm/node_modules" "$o/assets/ide/editor.js"
cp "$d/ide/web/index.html" "$d/ide/web/estilo.css" "$o/assets/ide/"

# Los ejemplos, para copiarlos como proyectos (los mismos que trae el ejecutor).
for f in "$r"/examples/*.duna "$r"/examples/sandstorm/*.duna; do cp "$f" "$o/assets/ejemplos/"; done
for ej in bastion bastion_gpu; do mkdir -p "$o/assets/ejemplos/$ej" && cp "$r"/examples/$ej/*.duna "$o/assets/ejemplos/$ej/"; done

# El tutorial (los capítulos; sus programas se prueban desde el IDE), en español y en
# inglés: el IDE muestra el del idioma del teléfono.
cp "$r"/tutorial/*.md "$o/assets/tutorial/"
cp "$r"/tutorial/en/*.md "$o/assets/tutorial-en/"
"$d/licencias.sh" ide "$o/assets/licencias.txt"

find "$d/ide/java" -name '*.java' > "$o/fuentes.txt"
"$E" javac -nowarn --release 11 -encoding UTF-8 -classpath "$JAR" -d "$o/clases" @"$o/fuentes.txt" \
    > "$o/javac.log" 2>&1 || { grep -v "^warning: \[options\]" "$o/javac.log"; exit 1; }
"$E" sh -c "cd '$o/clases' && $BT/d8 --release --min-api $ANDROID_API --lib $JAR --output '$o' \$(find . -name '*.class')"

# Los recursos (el ícono, en vectores).
"$E" $BT/aapt2 compile --dir "$d/ide/res" -o "$o/res.zip"
"$E" $BT/aapt2 link -o "$o/base.apk" --manifest "$d/ide/AndroidManifest.xml" -I "$JAR" -R "$o/res.zip" --auto-add-overlay \
    --min-sdk-version $ANDROID_API --target-sdk-version 36 \
    --version-name $VERSION --version-code $VERSION_CODIGO -A "$o/assets"
python3 - "$o" <<'PY'
import sys, zipfile
o = sys.argv[1]
with zipfile.ZipFile(o + "/base.apk", "a") as z:
    z.write(o + "/classes.dex", "classes.dex", zipfile.ZIP_DEFLATED)
PY
"$E" $BT/zipalign -P 16 -f 4 "$o/base.apk" "$o/alineado.apk"
firmar "$o/alineado.apk" "$r/build/android/duna-ide.apk"
ls -la "$r/build/android/duna-ide.apk"
