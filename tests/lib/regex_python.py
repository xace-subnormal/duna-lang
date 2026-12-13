#!/usr/bin/env python3
"""Calcula con el módulo re de Python lo que debe imprimir tests/lib/regex.duna para
cada línea de regex.entrada (patrón TAB texto; \\n en el texto es un salto de línea).

Uso: python3 -I tests/lib/regex_python.py < tests/lib/regex.entrada
La parte de los errores (al final de regex.txt) no viene de aquí: los mensajes son
propios de Duna.
"""
import re
import sys

# Patrones que al re de Python le toman tiempo exponencial (retrocede): se calculan
# con uno equivalente. Duna los resuelve en tiempo lineal.
EQUIVALENTES = {"(x+x+)+y": "xx+y", "(a*)*b": "(a*)b"}

for linea in sys.stdin.read().split("\n"):
    if not linea:
        continue
    pat, texto = linea.split("\t")
    texto = texto.replace("\\n", "\n")
    py = EQUIVALENTES.get(pat, pat).replace("\\u{F1}", "\\u00F1").replace("(?<", "(?P<")
    r = re.compile(py)
    m = r.search(texto)
    if m:
        grupos = [g if g is not None else "" for g in m.groups()]
        busca = f"{m.start()}-{m.end()} {grupos}"
    else:
        busca = "no"
    todas = [f"{x.start()}-{x.end()}" for x in r.finditer(texto)]
    cambio = r.sub(lambda x: "<" + x.group(0) + ">", texto)
    entero = r.fullmatch(texto) is not None
    def q(s):
        return '"' + s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'
    gs = "[" + ", ".join(q(g) for g in grupos) + "]" if m else ""
    busca = f"{m.start()}-{m.end()} {gs}" if m else "no"
    print(f"{pat} | matches {str(entero).lower()} | find {busca} | all {' '.join(todas)} | {q(cambio)}")
