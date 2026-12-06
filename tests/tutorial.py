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
                   tutorial/ejemplos/ o examples/sandstorm/: debe aparecer tal
                   cual en uno de ellos.

Una línea "// args: ..." en un bloque duna da los argumentos del programa.
Cada programa corre en una carpeta temporal propia, así que puede escribir archivos.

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


def correr(args, entrada="", cwd=None):
    # El tutorial está en español: sus mensajes, también.
    r = subprocess.run(args, input=entrada.encode(), stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, cwd=cwd, timeout=60,
                       env=dict(os.environ, DUNA_LANG="es"))
    return r.returncode, r.stdout.decode(errors="replace")


def main():
    dunac = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/dunac")
    carpeta = os.path.join(RAIZ, "tutorial")
    ok = mal = 0

    def falla(donde, msg):
        nonlocal mal
        mal += 1
        print(f"FALLA: {donde}")
        for l in msg.rstrip().splitlines()[:15]:
            print("    " + l)

    fuentes = []
    for sub in ("proyecto", "ejemplos", os.path.join("..", "examples", "sandstorm")):
        d = os.path.join(carpeta, sub)
        if os.path.isdir(d):
            fuentes += [open(os.path.join(d, f), encoding="utf-8").read()
                        for f in sorted(os.listdir(d)) if f.endswith(".duna")]

    for nombre in sorted(os.listdir(carpeta)):
        if not nombre.endswith(".md"):
            continue
        ruta = os.path.join(carpeta, nombre)
        bs = bloques(ruta)
        for i, (linea, tipo, texto) in enumerate(bs):
            donde = f"tutorial/{nombre}:{linea}"
            if tipo == "duna-fragmento":
                if any(texto in f for f in fuentes):
                    ok += 1
                else:
                    falla(donde, "el fragmento no aparece tal cual en tutorial/proyecto/, tutorial/ejemplos/ ni examples/sandstorm/")
                continue
            if tipo not in ("duna", "duna-error"):
                continue
            # entrada y salida: los bloques que siguen, hasta el próximo programa
            entrada, salida = "", None
            for _, t2, x2 in bs[i + 1:]:
                if t2 in ("duna", "duna-error", "duna-fragmento"):
                    break
                if t2 == "entrada":
                    entrada = x2
                elif t2 == "salida":
                    salida = x2
            with tempfile.TemporaryDirectory() as tmp:
                prog = os.path.join(tmp, "programa.duna")
                with open(prog, "w", encoding="utf-8") as f:
                    f.write(texto)
                if tipo == "duna-error":
                    m = re.match(r"// espera: (.*)", texto)
                    if not m:
                        falla(donde, "falta '// espera: ...' en la primera línea")
                        continue
                    rc, out = correr([dunac, "check", prog], cwd=tmp)
                    if rc != 0 and m.group(1) in out:
                        ok += 1
                    else:
                        falla(donde, out)
                    continue
                rc, out = correr([dunac, "fmt", prog], cwd=tmp)
                if rc != 0 or out != texto:
                    falla(donde + " (fmt)", out)
                    continue
                if salida is None:
                    rc, out = correr([dunac, "check", prog], cwd=tmp)
                    if rc == 0:
                        ok += 1
                    else:
                        falla(donde, out)
                    continue
                m = re.search(r"^// args: (.*)$", texto, re.M)
                args = shlex.split(m.group(1)) if m else []
                rc, out = correr([dunac, "run", prog, "--"] + args, entrada, cwd=tmp)
                if out.rstrip("\n") == salida.rstrip("\n"):
                    ok += 1
                else:
                    falla(donde, out)
    print(f"tutorial: {ok} bloques bien, {mal} mal")
    sys.exit(1 if mal else 0)


if __name__ == "__main__":
    main()
