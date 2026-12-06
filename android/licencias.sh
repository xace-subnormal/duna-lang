#!/bin/sh
# Arma el texto de licencias que lleva cada APK (assets/licencias.txt): las de Duna,
# dónde está el código fuente (la MPL lo pide) y las del código de terceros que va
# adentro.
#   android/licencias.sh ejecutor|ide <salida>
set -eu
d=$(cd "$(dirname "$0")" && pwd)
r=$(cd "$d/.." && pwd)
. "$d/config.sh"
app=$1
salida=$2
{
    echo "Duna $VERSION"
    echo "Código fuente: https://github.com/xace-subnormal/duna-lang"
    echo
    sed -n '1,/^---$/p' "$r/LICENSE" | sed '$d'
    echo
    if [ "$app" = ejecutor ]; then
        echo "Esta app lleva el runtime y la biblioteca estándar de Duna (Apache-2.0) y el"
        echo "compilador (MPL-2.0; el código de esos archivos está en el enlace de arriba)."
        echo
        echo "======================================================================"
        echo "LLVM y libc++ (https://llvm.org): Apache-2.0 WITH LLVM-exception"
        echo "======================================================================"
        cat "$ANDROID_TOOLCHAIN/fuentes/llvm-project/llvm/LICENSE.TXT"
        echo
        echo "======================================================================"
        echo "SDL3 $SDL_VERSION (https://libsdl.org): zlib"
        echo "======================================================================"
        cat "$SDL_SRC/LICENSE.txt"
    else
        echo "Esta app es el IDE de Duna (MPL-2.0); el tutorial va bajo CC-BY-4.0."
        npm="$r/build/android/ide-npm/node_modules"
        for p in "$npm"/@codemirror/* "$npm"/@lezer/* "$npm"/@marijn/* "$npm"/crelt "$npm"/style-mod \
                 "$npm"/w3c-keyname "$npm"/marked; do
            [ -d "$p" ] || continue
            nombre=$(sed -n 's/^ *"name": *"\(.*\)",*$/\1/p' "$p/package.json" | head -1)
            version=$(sed -n 's/^ *"version": *"\(.*\)",*$/\1/p' "$p/package.json" | head -1)
            echo
            echo "======================================================================"
            echo "$nombre $version"
            echo "======================================================================"
            cat "$p"/LICENSE* 2>/dev/null || echo "(sin archivo de licencia)"
        done
    fi
    echo
    echo "======================================================================"
    echo "Los textos de las licencias de Duna"
    echo "======================================================================"
    for l in MPL-2.0 Apache-2.0 CC-BY-4.0; do
        echo
        echo "----- $l -----"
        cat "$r/LICENSES/$l.txt"
    done
} > "$salida"
