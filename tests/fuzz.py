#!/usr/bin/env python3
# Fuzzing de dunac por mutaciones: toma los programas .duna del repositorio, los
# cambia al azar (borra, duplica, cambia o mezcla trozos) y busca lo que nunca debe
# pasar: que dunac se cuelgue, muera por una señal o dé un error interno (código 3,
# como un IR que LLVM no acepta), y que un programa que pasa la revisión no compile.
#
#   python3 tests/fuzz.py [segundos] [semilla]       (por omisión 300 s)
#
# Cada hallazgo queda en build/fuzz/ (el programa mutado y lo que dijo dunac).
import os, random, re, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor

raiz = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.chdir(raiz)
# DUNAC: otro dunac (por ejemplo una copia, para seguir compilando mientras corre).
dunac = os.environ.get("DUNAC") or os.path.join(raiz, "build", "dunac")
segundos = float(sys.argv[1]) if len(sys.argv) > 1 else 300
semilla = int(sys.argv[2]) if len(sys.argv) > 2 else int(time.time())
salida = os.path.join(raiz, "build", "fuzz")
os.makedirs(salida, exist_ok=True)

archivos = subprocess.run(["git", "ls-files", "*.duna"], capture_output=True, text=True).stdout.split()
# Los que usan paquetes o tienen errores a propósito sirven igual: dunac no debe caerse.
corpus = []
for f in archivos:
    try:
        corpus.append(open(f, encoding="utf-8").read())
    except (OSError, UnicodeDecodeError):
        pass

token = re.compile(r'"(?:[^"\\\n]|\\.)*"|`[^`]*`|[A-Za-z_][A-Za-z0-9_]*|\d[\d_.]*|\|>|=>|->|[=!<>]=|&&|\|\||\S')
vocab = sorted({t for s in corpus for t in token.findall(s)})


def mutar(r, texto):
    # Los cambios se hacen sobre el texto (por la posición de cada token), así se
    # conservan los saltos de línea, que en Duna separan instrucciones.
    toks = list(token.finditer(texto))
    if not toks:
        return texto

    def poner(i, j, nuevo):  # reemplaza los tokens i..j-1 por el texto nuevo
        a = toks[i].start() if i < len(toks) else len(texto)
        b = toks[j - 1].end() if j > i else a
        return texto[:a] + nuevo + texto[b:]

    lineas = texto.split("\n")
    # La mitad de las veces, un cambio chico que suele dejar un programa válido: así se
    # prueban también el codegen y el runtime, no solo los mensajes de error.
    if r.random() < 0.5:
        clases = [["+", "-", "*", "/", "%"], ["==", "!=", "<", ">", "<=", ">="], ["&&", "||"],
                  ["map", "filter"], ["sum", "count", "min", "max", "len"], ["true", "false"]]
        cand = [(i, c) for i, t in enumerate(toks) for c in clases if t.group() in c]
        nums = [i for i, t in enumerate(toks) if t.group()[0].isdigit() and "." not in t.group()]
        if cand and (not nums or r.random() < 0.5):
            i, c = r.choice(cand)
            return poner(i, i + 1, r.choice(c))
        if nums:
            i = r.choice(nums)
            return poner(i, i + 1, r.choice(["0", "1", "2", "3", "7", "100", "65536", "9223372036854775807"]))
        return texto
    m = r.randrange(8)
    i = r.randrange(len(toks))
    if m == 0:  # borrar un token
        return poner(i, i + 1, "")
    if m == 1:  # cambiar un token por otro del vocabulario
        return poner(i, i + 1, r.choice(vocab))
    if m == 2:  # insertar un token
        return poner(i, i, r.choice(vocab) + " ")
    if m == 3:  # duplicar un tramo
        j = min(len(toks), i + r.randint(1, 12))
        return poner(j, j, texto[toks[i].start():toks[j - 1].end()] + " ")
    if m == 4:  # cortar el final
        return texto[:toks[i].start()]
    if m == 5:  # borrar una línea
        if len(lineas) > 1:
            lineas.pop(r.randrange(len(lineas)))
        return "\n".join(lineas)
    if m == 6:  # mezclar con una línea de otro programa
        otro = r.choice(corpus).split("\n")
        lineas.insert(r.randrange(len(lineas) + 1), r.choice(otro))
        return "\n".join(lineas)
    # intercambiar dos tokens
    j = r.randrange(len(toks))
    if i > j:
        i, j = j, i
    if i == j:
        return texto
    a, b = toks[i], toks[j]
    return texto[:a.start()] + b.group() + texto[a.end():b.start()] + a.group() + texto[b.end():]


def correr(args, d):
    try:
        p = subprocess.run([dunac] + args, cwd=d, capture_output=True, text=True, timeout=20,
                           env=dict(os.environ, DUNA_LANG="en", DUNA_LIB=os.path.join(raiz, "lib")))
        return p.returncode, p.stdout + p.stderr
    except subprocess.TimeoutExpired:
        return "timeout", ""


def probar(n):
    r = random.Random(semilla * 1000003 + n)
    texto = r.choice(corpus)
    for _ in range(r.randint(1, 4)):
        texto = mutar(r, texto)
    with tempfile.TemporaryDirectory() as d:
        f = os.path.join(d, "f.duna")
        open(f, "w", encoding="utf-8").write(texto)
        rc, out = correr(["check", "f.duna"], d)
        problema = None
        if rc == "timeout" or rc not in (0, 1):
            problema = f"check: {rc}"
        elif rc == 0:
            aceptados.append(1)
            # Si pasa la revisión, tiene que generar IR que LLVM acepte.
            rc, out = correr(["build", "f.duna", "-o", "f"], d)
            if rc != 0:
                problema = f"build: {rc}"
            else:
                # Y el programa puede fallar con un error de Duna (101), pero no morir
                # por una señal. Si no termina en 5 s, se deja.
                try:
                    p = subprocess.run(["./f"], cwd=d, capture_output=True, timeout=5, stdin=subprocess.DEVNULL,
                                       env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIO_DRIVER="dummy", DUNA_FRAMES="30"))
                    if p.returncode < 0 or p.returncode >= 128:
                        problema, out = f"ejecutar: {p.returncode}", (p.stdout + p.stderr).decode("utf-8", "replace")
                except subprocess.TimeoutExpired:
                    pass
        if problema:
            nombre = os.path.join(salida, f"{semilla}-{n}")
            open(nombre + ".duna", "w", encoding="utf-8").write(texto)
            open(nombre + ".txt", "w", encoding="utf-8").write(problema + "\n" + out[-4000:])
            return problema + "  " + nombre + ".duna"
    return None


aceptados = []  # cuántos pasaron la revisión (y se compilaron hasta el IR optimizado)
fin = time.time() + segundos
n = hallados = 0
with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
    while time.time() < fin:
        lote = list(range(n, n + 64))
        n += len(lote)
        for res in ex.map(probar, lote):
            if res:
                hallados += 1
                print(res, flush=True)
print(f"{n} programas mutados (semilla {semilla}), {len(aceptados)} pasaron la revisión, {hallados} problemas")
sys.exit(1 if hallados else 0)
