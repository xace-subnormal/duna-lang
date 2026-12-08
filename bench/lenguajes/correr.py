#!/usr/bin/env python3
"""Compara Duna con otros lenguajes en las mismas pruebas.

Cada prueba (una carpeta) tiene el mismo algoritmo en cada lenguaje, escrito como
se escribiría normalmente en él, y todos tienen que imprimir exactamente lo mismo.
El script compila lo que hay que compilar, comprueba las salidas y mide el tiempo
(el mejor de varias corridas) y la memoria máxima de cada programa.

    bench/lenguajes/correr.py                  todas las pruebas y lenguajes
    bench/lenguajes/correr.py fib nbody        solo esas pruebas
    bench/lenguajes/correr.py --sin-lentos     sin Python ni Lua 5.4
    bench/lenguajes/correr.py --veces 5        el mejor de 5 (por omisión, 3)

Duna corre dos veces: con un hilo (DUNA_THREADS=1) y con todos. Los demás
programas son de un solo hilo. DUNAC elige el compilador de Duna (por omisión,
build/dunac del proyecto, o dunac del PATH).
"""

import os
import shutil
import subprocess
import sys
import tempfile
import time

AQUI = os.path.dirname(os.path.abspath(__file__))
RAIZ = os.path.dirname(os.path.dirname(AQUI))
PRUEBAS = ["fib", "primos", "collatz", "mandelbrot", "nbody", "palabras", "matriz", "texto", "reduccion", "ordenar"]
LIMITE = 300  # segundos por corrida


def dunac():
    if os.environ.get("DUNAC"):
        return os.environ["DUNAC"]
    propio = os.path.join(RAIZ, "build", "dunac")
    return propio if os.path.exists(propio) else "dunac"


# nombre, extensión, cómo compilar (o None), cómo correr, variables de entorno, ¿lento?
def lenguajes(tmp):
    def bin_(p, l):
        return os.path.join(tmp, f"{p}.{l}")

    return [
        ("Duna (8 hilos)" if os.cpu_count() == 8 else f"Duna ({os.cpu_count()} hilos)", "duna",
         lambda p, f: [dunac(), "build", f, "-o", bin_(p, "duna")], lambda p, f: [bin_(p, "duna")], {}, False),
        ("Duna (1 hilo)", "duna", None, lambda p, f: [bin_(p, "duna")], {"DUNA_THREADS": "1"}, False),
        ("C (clang -O2)", "c", lambda p, f: ["clang", "-O2", "-w", f, "-o", bin_(p, "c"), "-lm"],
         lambda p, f: [bin_(p, "c")], {}, False),
        ("Rust", "rs", lambda p, f: ["rustc", "-C", "opt-level=3", "-o", bin_(p, "rs"), f],
         lambda p, f: [bin_(p, "rs")], {}, False),
        ("Go", "go", lambda p, f: ["go", "build", "-o", bin_(p, "go"), f], lambda p, f: [bin_(p, "go")], {}, False),
        ("LuaJIT", "lua", None, lambda p, f: ["luajit", f], {}, False),
        ("Lua 5.4", "lua", None, lambda p, f: ["lua", f], {}, True),
        ("Python 3", "py", None, lambda p, f: [sys.executable, "-I", f], {}, True),
    ]


def correr(cmd, env, medir, tmp):
    """Corre cmd y devuelve (salida, segundos, memoria máxima en MB) o lanza un error."""
    e = dict(os.environ, **env)
    datos = os.path.join(tmp, "medida")
    r = subprocess.run([medir, datos, str(LIMITE)] + cmd, capture_output=True, env=e, stdin=subprocess.DEVNULL)
    with open(datos) as f:
        t, kb, codigo = f.read().split()
    if int(codigo) != 0:
        raise RuntimeError(f"más de {LIMITE} s" if float(t) >= LIMITE else f"terminó con {codigo}")
    return r.stdout.decode(), float(t), int(kb) / 1024


def main():
    args = sys.argv[1:]
    veces, sin_lentos = 3, False
    if "--veces" in args:
        i = args.index("--veces")
        veces = int(args[i + 1])
        del args[i:i + 2]
    if "--sin-lentos" in args:
        sin_lentos = True
        args.remove("--sin-lentos")
    pruebas = args or PRUEBAS
    tmp = tempfile.mkdtemp(prefix="duna-bench-")
    try:
        medir = os.path.join(tmp, "medir")
        subprocess.run(["cc", "-O2", "-o", medir, os.path.join(AQUI, "medir.c")], check=True)
        herramienta = {"duna": dunac(), "c": "clang", "rs": "rustc", "go": "go", "py": sys.executable}
        langs = []
        for l in lenguajes(tmp):
            h = herramienta.get(l[1]) or l[3]("x", "x")[0]  # Lua y LuaJIT: el intérprete
            if sin_lentos and l[5]:
                continue
            if shutil.which(h) or os.path.exists(h):
                langs.append(l)
            else:
                print(f"  sin {h}: no se mide {l[0]}", file=sys.stderr)
        tiempos, memoria, compilar = {}, {}, {}
        for p in pruebas:
            esperado = None
            for nombre, ext, comp, cmd, env, _ in langs:
                f = os.path.join(AQUI, p, f"{p}.{ext}")
                if not os.path.exists(f):
                    continue
                if comp:
                    t0 = time.perf_counter()
                    r = subprocess.run(comp(p, f), capture_output=True, text=True, cwd=os.path.join(AQUI, p))
                    compilar[(p, nombre)] = time.perf_counter() - t0
                    if r.returncode != 0:
                        print(f"  {p}: {nombre} no compila:\n{r.stderr}", file=sys.stderr)
                        tiempos[(p, nombre)] = "no compila"
                        continue
                mejor, mem = None, 0.0
                try:
                    for _ in range(veces):
                        salida, t, m = correr(cmd(p, f), env, medir, tmp)
                        mejor = t if mejor is None else min(mejor, t)
                        mem = max(mem, m)
                        if t > 20:  # las lentas, una sola vez
                            break
                except RuntimeError as err:
                    tiempos[(p, nombre)] = str(err)
                    print(f"  {p}: {nombre}: {err}", file=sys.stderr)
                    continue
                if esperado is None:
                    esperado = salida
                if salida != esperado:
                    tiempos[(p, nombre)] = "salida distinta"
                    print(f"  {p}: {nombre} imprime {salida.strip()!r}, se esperaba {esperado.strip()!r}", file=sys.stderr)
                    continue
                tiempos[(p, nombre)] = mejor
                memoria[(p, nombre)] = mem
                print(f"  {p:<11} {nombre:<16} {mejor:8.3f} s {mem:8.1f} MB", file=sys.stderr)

        nombres = [l[0] for l in langs]

        def tabla(titulo, datos, fmt):
            print(f"\n### {titulo}\n")
            print("| prueba | " + " | ".join(nombres) + " |")
            print("|---|" + "---:|" * len(nombres))
            for p in pruebas:
                celdas = []
                for n in nombres:
                    v = datos.get((p, n), "")
                    celdas.append(fmt(v) if isinstance(v, float) else v)
                print(f"| {p} | " + " | ".join(celdas) + " |")

        print(f"\n{os.cpu_count()} hilos; el mejor de {veces} corridas. "
              f"Las salidas de todos los programas se comprobaron iguales.")
        tabla("Tiempo (segundos)", tiempos, lambda v: f"{v:.3f}")
        tabla("Memoria máxima (MB)", memoria, lambda v: f"{v:.1f}")
        tabla("Tiempo de compilación (segundos)", compilar, lambda v: f"{v:.2f}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
