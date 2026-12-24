#!/bin/sh
# Instala Duna (o la actualiza) desde el último release, sin sudo y sin compilar nada:
#
#   curl -fsSL https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.sh | sh
#
# Deja el paquete completo en ~/.local/share/duna y un enlace en ~/.local/bin/dunac.
# Comprueba la suma SHA-256 y que dunac ande antes de reemplazar lo que hubiera.
#
#   ... | sh -s -- --uninstall      la quita
#   DUNA_VERSION=0.14.3             instala esa versión en vez de la última
#   DUNA_HOME=carpeta               dónde va el paquete
#   DUNA_BIN=carpeta                dónde va el enlace a dunac
set -eu

REPO=https://github.com/xace-subnormal/duna-lang
API=https://api.github.com/repos/xace-subnormal/duna-lang

# di "español" "inglés"
di() {
    case "${DUNA_LANG:-${LC_ALL:-${LC_MESSAGES:-${LANG:-en}}}}" in
        es*) printf '%s\n' "$1" ;;
        *) printf '%s\n' "$2" ;;
    esac
}

falla() {
    di "error: $1" "error: $2" >&2
    exit 1
}

hay() { command -v "$1" > /dev/null 2>&1; }

# baja <url> <archivo>
baja() {
    if hay curl; then curl -fsSL --retry 3 -o "$2" "$1"; else wget -q -O "$2" "$1"; fi
}

# La versión del último release. Con curl, por la redirección de /releases/latest, que
# no tiene el límite de consultas de la API.
ultima() {
    if hay curl; then
        curl -fsSL --retry 3 -o /dev/null -w '%{url_effective}' "$REPO/releases/latest" | sed -n 's|.*/tag/v||p'
    else
        wget -q -O - "$API/releases/latest" | sed -n 's/.*"tag_name": *"v\([^"]*\)".*/\1/p' | head -n 1
    fi
}

suma() {
    if hay sha256sum; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d ' ' -f 1
}

es_musl() {
    # ldd de musl escribe su nombre en stderr y termina con error.
    case "$(ldd --version 2>&1 || true)" in
        *musl*) return 0 ;;
        *) return 1 ;;
    esac
}

# Solo se reemplaza o borra lo que puso este instalador.
revisa_destino() {
    if [ -e "$casa" ] && [ ! -x "$casa/bin/dunac" ]; then
        falla "$casa existe y no es una instalación de Duna; elige otra carpeta con DUNA_HOME" \
              "$casa exists and is not a Duna installation; choose another folder with DUNA_HOME"
    fi
    if [ -e "$enlace" ] || [ -L "$enlace" ]; then
        if [ ! -L "$enlace" ] || [ "$(readlink "$enlace")" != "$casa/bin/dunac" ]; then
            falla "$enlace ya existe y no lo puso este instalador (¿make install?); quítalo o elige otra carpeta con DUNA_BIN" \
                  "$enlace already exists and was not put there by this installer (make install?); remove it or choose another folder with DUNA_BIN"
        fi
    fi
}

desinstala() {
    revisa_destino
    if [ ! -e "$casa" ] && [ ! -L "$enlace" ]; then
        di "Duna no está instalada en $casa." "Duna is not installed in $casa."
        return
    fi
    rm -f "$enlace"
    rm -rf "$casa"
    di "Duna desinstalada." "Duna uninstalled."
}

instala() {
    so=$(uname -s)
    maq=$(uname -m)
    if [ "$so" != Linux ] || [ "$(uname -o 2> /dev/null || true)" = Android ]; then
        falla "no hay binarios para $so; ver $REPO#readme" "there are no binaries for $so; see $REPO#readme"
    fi
    case "$maq" in
        x86_64 | amd64) ;;
        *) falla "no hay binarios para $maq; hay que compilarla: $REPO#readme" \
                 "there are no binaries for $maq; build it from source: $REPO#readme" ;;
    esac
    hay curl || hay wget || falla "hace falta curl o wget" "curl or wget is needed"
    hay tar || falla "hace falta tar" "tar is needed"
    hay gzip || falla "hace falta gzip" "gzip is needed"
    hay sha256sum || hay shasum || falla "hace falta sha256sum" "sha256sum is needed"
    revisa_destino

    if es_musl; then libc=musl; else libc=glibc; fi
    ver=${DUNA_VERSION:-$(ultima || true)}
    ver=${ver#v}
    [ -n "$ver" ] || falla "no se pudo consultar la última versión en $REPO/releases" \
                           "could not find the latest version at $REPO/releases"
    n="duna-jit-$ver-linux-x86_64-$libc"
    url="$REPO/releases/download/v$ver"

    # Al lado del destino, para que el cambio final sea un mv en el mismo disco.
    mkdir -p "$(dirname "$casa")" "$bin"
    tmp=$(mktemp -d "$casa.XXXXXX")
    trap 'rm -rf "$tmp"' EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM

    di "Descargando Duna $ver (linux-x86_64-$libc)..." "Downloading Duna $ver (linux-x86_64-$libc)..."
    baja "$url/$n.tar.gz" "$tmp/duna.tar.gz" || falla "no se pudo descargar $url/$n.tar.gz" "could not download $url/$n.tar.gz"
    baja "$url/SHA256SUMS-jit-$ver.txt" "$tmp/sumas" || falla "no se pudieron descargar las sumas SHA-256" "could not download the SHA-256 sums"
    esperada=$(awk -v f="$n.tar.gz" '$2 == f { print $1 }' "$tmp/sumas")
    if [ -z "$esperada" ] || [ "$(suma "$tmp/duna.tar.gz")" != "$esperada" ]; then
        falla "la suma SHA-256 de la descarga no coincide" "the download's SHA-256 sum does not match"
    fi

    tar -xzf "$tmp/duna.tar.gz" -C "$tmp"
    "$tmp/$n/bin/dunac" --version > /dev/null 2> "$tmp/log" || {
        cat "$tmp/log" >&2
        falla "este dunac no corre en tu sistema (¿una glibc anterior a la 2.35?); hay que compilarla: $REPO#readme" \
              "this dunac does not run on your system (glibc older than 2.35?); build it from source: $REPO#readme"
    }

    if [ -e "$casa" ]; then mv "$casa" "$tmp/anterior"; fi
    mv "$tmp/$n" "$casa" || {
        if [ -e "$tmp/anterior" ]; then mv "$tmp/anterior" "$casa"; fi
        falla "no se pudo escribir en $casa" "could not write to $casa"
    }
    ln -sf "$casa/bin/dunac" "$enlace"

    di "Listo: $("$enlace" --version), en $casa" "Done: $("$enlace" --version), in $casa"
    echo
    case ":$PATH:" in
        *":$bin:"*) dunac=dunac ;;
        *)
            dunac=$enlace
            di "$bin no está en el PATH. Para usar dunac por su nombre, corre esto y abre otra terminal:" \
               "$bin is not on your PATH. To use dunac by name, run this and open a new terminal:"
            case "${SHELL:-}" in
                */fish) echo "  fish_add_path \"$bin\"" ;;
                */zsh) echo "  echo 'export PATH=\"$bin:\$PATH\"' >> ~/.zshrc" ;;
                */bash) echo "  echo 'export PATH=\"$bin:\$PATH\"' >> ~/.bashrc" ;;
                *) echo "  echo 'export PATH=\"$bin:\$PATH\"' >> ~/.profile" ;;
            esac
            echo
            ;;
    esac
    di "Prueba un ejemplo:" "Try an example:"
    echo "  $dunac jit $casa/examples/hola.duna"
    if ! hay cc && ! hay gcc && ! hay clang; then
        echo
        di "dunac run y dunac build necesitan además un compilador de C (gcc o clang); dunac jit no." \
           "dunac run and dunac build also need a C compiler (gcc or clang); dunac jit does not."
    fi
}

# Todo va en funciones y se llama al final: si la descarga del script se corta, no corre nada.
principal() {
    if [ -z "${HOME:-}" ]; then falla "falta la variable HOME" "HOME is not set"; fi
    casa=${DUNA_HOME:-$HOME/.local/share/duna}
    casa=${casa%/}
    bin=${DUNA_BIN:-$HOME/.local/bin}
    bin=${bin%/}
    case "$casa" in /*) ;; *) casa=$PWD/$casa ;; esac
    case "$bin" in /*) ;; *) bin=$PWD/$bin ;; esac
    enlace=$bin/dunac
    case "${1:-}" in
        "") instala ;;
        --uninstall) desinstala ;;
        *) falla "opción desconocida: $1 (solo hay --uninstall)" "unknown option: $1 (there is only --uninstall)" ;;
    esac
}

principal "$@"
