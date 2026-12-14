#!/usr/bin/env python3
"""Comprueba los bloques de código del tutorial (tutorial/*.md).

- ```duna          un programa completo: debe compilar y estar formateado
                   (dunac fmt no lo cambia).
- ```entrada       la entrada estándar del bloque duna anterior.
- ```salida        lo que imprime el bloque duna anterior (stdout y stderr).
                   Si lo hay, el programa se ejecuta y la salida debe coincidir.
- ```duna-error    un programa que no compila; su primera línea es
                   "// espera: <texto>" y el error debe contener ese texto.
- ```duna-fragmento un trozo de un programa de tutorial/proyecto/,
                   tutorial/ejemplos/, tutorial/juego3d/ o examples/sandstorm/:
                   debe aparecer tal cual en uno de ellos.

Una línea "// args: ..." en un bloque duna da los argumentos del programa. Un
bloque con tests (test "...") y sin init se corre con dunac test; los tiempos del
informe se comparan como "(0 ms)".
Cada programa corre en una carpeta temporal propia, así que puede escribir archivos.

El tutorial en inglés (tutorial/en/) usa los mismos bloques con nombres en inglés:
```input, ```output, ```duna-fragment (de tutorial/en/project/, tutorial/en/examples/,
tutorial/en/game3d/ o examples/sandstorm/) y "// expect: <texto>"; sus mensajes, en inglés.

Uso: tests/tutorial.py ./build/dunac
"""
import os
import re
import shlex
import subprocess
import sys
import tempfile

RAIZ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def bloques(ruta):
    """Devuelve (línea, tipo, texto) de cada bloque con cerca ```."""
    out, tipo, inicio, texto = [], None, 0, []
    with open(ruta, encoding="utf-8") as f:
        for n, linea in enumerate(f, 1):
            linea = linea.rstrip("\n")
            if tipo is None:
                m = re.match(r"^```([\w-]*)\s*$", linea)
                if m:
                    tipo, inicio, texto = m.group(1), n, []
            elif linea.startswith("```"):
                out.append((inicio, tipo, "\n".join(texto) + "\n"))
                tipo = None
            else:
                texto.append(linea)
    return out


def correr(args, entrada="", cwd=None, idioma="es"):
    # Los mensajes, en el idioma del tutorial.
    r = subprocess.run(args, input=entrada.encode(), stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, cwd=cwd, timeout=60,
                       env=dict(os.environ, DUNA_LANG=idioma))
    return r.returncode, r.stdout.decode(errors="replace")


# Los nombres de los bloques en cada idioma.
NOMBRES = {
    "es": {"entrada": "entrada", "salida": "salida", "fragmento": "duna-fragmento", "espera": "espera",
           "fuentes": ("proyecto", "ejemplos", "juego3d")},
    "en": {"entrada": "input", "salida": "output", "fragmento": "duna-fragment", "espera": "expect",
           "fuentes": ("project", "examples", "game3d")},
}


def main():
    dunac = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/dunac")
    ok = mal = 0
    for idioma, carpeta in (("es", os.path.join(RAIZ, "tutorial")), ("en", os.path.join(RAIZ, "tutorial", "en"))):
        if os.path.isdir(carpeta):
            b, m = revisar(dunac, idioma, carpeta)
            ok += b
            mal += m
    print(f"tutorial: {ok} bloques bien, {mal} mal")
    sys.exit(1 if mal else 0)


def revisar(dunac, idioma, carpeta):
    N = NOMBRES[idioma]
    ok = mal = 0
    rel = os.path.relpath(carpeta, RAIZ)

    def falla(donde, msg):
        nonlocal mal
        mal += 1
        print(f"FALLA: {donde}")
        for l in msg.rstrip().splitlines()[:15]:
            print("    " + l)

    fuentes = []
    for sub in N["fuentes"] + ("examples/sandstorm",):
        d = os.path.join(carpeta, sub) if "/" not in sub else os.path.join(RAIZ, sub)
        if os.path.isdir(d):
            fuentes += [open(os.path.join(d, f), encoding="utf-8").read()
                        for f in sorted(os.listdir(d)) if f.endswith(".duna")]

    for nombre in sorted(os.listdir(carpeta)):
        if not nombre.endswith(".md"):
            continue
        ruta = os.path.join(carpeta, nombre)
        bs = bloques(ruta)
        for i, (linea, tipo, texto) in enumerate(bs):
            donde = f"{rel}/{nombre}:{linea}"
            if tipo == N["fragmento"]:
                if texto.strip() and any(texto in f for f in fuentes):
                    ok += 1
                else:
                    falla(donde, "el fragmento no aparece tal cual en " + ", ".join(N["fuentes"]) + " ni examples/sandstorm/")
                continue
            if tipo not in ("duna", "duna-error"):
                continue
            # entrada y salida: los bloques que siguen, hasta el próximo programa
            entrada, salida = "", None
            for _, t2, x2 in bs[i + 1:]:
                if t2 in ("duna", "duna-error", N["fragmento"]):
                    break
                if t2 == N["entrada"]:
                    entrada = x2
                elif t2 == N["salida"]:
                    salida = x2
            with tempfile.TemporaryDirectory() as tmp:
                prog = os.path.join(tmp, "programa.duna")
                with open(prog, "w", encoding="utf-8") as f:
                    f.write(texto)
                if tipo == "duna-error":
                    m = re.match(r"// " + N["espera"] + r": (.*)", texto)
                    if not m:
                        falla(donde, f"falta '// {N['espera']}: ...' en la primera línea")
                        continue
                    rc, out = correr([dunac, "check", prog], cwd=tmp, idioma=idioma)
                    if rc != 0 and m.group(1) in out:
                        ok += 1
                    else:
                        falla(donde, out)
                    continue
                rc, out = correr([dunac, "fmt", prog], cwd=tmp, idioma=idioma)
                if rc != 0 or out != texto:
                    falla(donde + " (fmt)", out)
                    continue
                if salida is None:
                    rc, out = correr([dunac, "check", prog], cwd=tmp, idioma=idioma)
                    if rc == 0:
                        ok += 1
                    else:
                        falla(donde, out)
                    continue
                m = re.search(r"^// args: (.*)$", texto, re.M)
                args = shlex.split(m.group(1)) if m else []
                if re.search(r'^test "', texto, re.M) and not re.search(r"^init\b", texto, re.M):
                    # Un archivo de tests: lo corre dunac test, con un hilo (el orden del
                    # informe no depende de eso) y los tiempos como "(0 ms)".
                    rc, out = correr([dunac, "test", prog, "-j", "1"], cwd=tmp, idioma=idioma)
                    out = re.sub(r"\(\d+ ms\)", "(0 ms)", out)
                else:
                    rc, out = correr([dunac, "run", prog, "--"] + args, entrada, cwd=tmp, idioma=idioma)
                if out.rstrip("\n") == salida.rstrip("\n"):
                    ok += 1
                else:
                    falla(donde, out)
    return ok, mal


if __name__ == "__main__":
    main()
