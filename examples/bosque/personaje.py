# Arma examples/bosque/personaje.glb: un leñador hecho de cajas, con esqueleto de
# 11 huesos y tres animaciones ("quieto", "caminar" y "hachazo"). Cada caja sigue a
# un hueso; las rodillas y los codos mezclan dos para que no se abran al doblarse.
# Uso: python3 examples/bosque/personaje.py (solo usa la biblioteca estándar).
import json, math, os, struct

aqui = os.path.dirname(os.path.abspath(__file__))

# Los huesos: nombre, padre y posición relativa al padre (glTF: y arriba, el
# personaje mira hacia +z y su izquierda es +x).
huesos = [
    ("cadera", -1, (0, 0.95, 0)),
    ("pecho", 0, (0, 0.22, 0)),
    ("cabeza", 1, (0, 0.38, 0)),
    ("brazo.i", 1, (0.25, 0.32, 0)),
    ("antebrazo.i", 3, (0, -0.3, 0)),
    ("brazo.d", 1, (-0.25, 0.32, 0)),
    ("antebrazo.d", 5, (0, -0.3, 0)),
    ("muslo.i", 0, (0.11, -0.04, 0)),
    ("pierna.i", 7, (0, -0.44, 0)),
    ("muslo.d", 0, (-0.11, -0.04, 0)),
    ("pierna.d", 9, (0, -0.44, 0)),
]
nombre = {h[0]: i for i, h in enumerate(huesos)}


def en_mundo(i):
    p = (0.0, 0.0, 0.0)
    while i >= 0:
        _, padre, t = huesos[i]
        p = (p[0] + t[0], p[1] + t[1], p[2] + t[2])
        i = padre
    return p


# Colores (lineales, como pide glTF)
def lin(r, g, b):
    return tuple((c / 255.0) ** 2.2 for c in (r, g, b)) + (1.0,)


piel = lin(232, 180, 140)
camisa = lin(190, 50, 45)
cuadros = lin(120, 30, 30)
pantalon = lin(60, 75, 120)
bota = lin(70, 45, 30)
pelo = lin(80, 50, 30)
ojo = lin(30, 30, 30)
mango = lin(150, 105, 60)
filo = lin(200, 205, 210)

# Las cajas: centro y medio tamaño (en mundo, en la pose de reposo), color y huesos:
# uno, o dos con una mezcla vertical (abajo el segundo, arriba el primero).
cajas = [
    ((0, 0.95, 0), (0.17, 0.1, 0.11), pantalon, ["cadera"]),
    ((0, 1.3, 0), (0.2, 0.26, 0.12), camisa, ["pecho"]),
    ((0, 1.3, 0.121), (0.06, 0.2, 0.002), cuadros, ["pecho"]),
    ((0, 1.62, 0), (0.06, 0.05, 0.06), piel, ["cabeza"]),
    ((0, 1.78, 0), (0.13, 0.14, 0.13), piel, ["cabeza"]),
    ((0, 1.9, -0.015), (0.14, 0.05, 0.14), pelo, ["cabeza"]),
    ((0, 1.76, -0.135), (0.14, 0.11, 0.02), pelo, ["cabeza"]),  # la nuca
    ((0.135, 1.8, -0.06), (0.01, 0.07, 0.07), pelo, ["cabeza"]),  # sobre las orejas
    ((-0.135, 1.8, -0.06), (0.01, 0.07, 0.07), pelo, ["cabeza"]),
    ((0.05, 1.8, 0.131), (0.02, 0.025, 0.002), ojo, ["cabeza"]),
    ((-0.05, 1.8, 0.131), (0.02, 0.025, 0.002), ojo, ["cabeza"]),
]
for lado, s in (("i", 1), ("d", -1)):
    x = 0.25 * s
    cajas += [
        ((x, 1.4, 0), (0.06, 0.16, 0.06), camisa, ["brazo." + lado]),
        ((x, 1.12, 0), (0.055, 0.15, 0.055), piel, ["antebrazo." + lado, "brazo." + lado]),
        ((x, 0.93, 0.0), (0.05, 0.05, 0.05), piel, ["antebrazo." + lado]),
    ]
    x = 0.11 * s
    cajas += [
        ((x, 0.7, 0), (0.08, 0.22, 0.085), pantalon, ["muslo." + lado]),
        ((x, 0.27, 0), (0.07, 0.21, 0.075), pantalon, ["pierna." + lado, "muslo." + lado]),
        ((x, 0.04, 0.04), (0.075, 0.04, 0.12), bota, ["pierna." + lado]),
    ]
# el hacha, en la mano derecha, apuntando hacia adelante
cajas += [
    ((-0.25, 0.93, 0.28), (0.02, 0.02, 0.34), mango, ["antebrazo.d"]),
    ((-0.25, 0.85, 0.58), (0.015, 0.09, 0.05), filo, ["antebrazo.d"]),
]

caras = [  # normal, y los ejes de la cara (u × v = normal)
    ((1, 0, 0), (0, 0, -1), (0, 1, 0)),
    ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
    ((0, 1, 0), (1, 0, 0), (0, 0, -1)),
    ((0, -1, 0), (1, 0, 0), (0, 0, 1)),
    ((0, 0, 1), (1, 0, 0), (0, 1, 0)),
    ((0, 0, -1), (-1, 0, 0), (0, 1, 0)),
]

pos, nor, col, art, peso, idx = [], [], [], [], [], []
for c, h, color, hs in cajas:
    lo, hi = c[1] - h[1], c[1] + h[1]
    for n, u, v in caras:
        base = len(pos)
        for su, sv in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            p = tuple(c[k] + n[k] * h[k] + u[k] * su * h[k] + v[k] * sv * h[k] for k in range(3))
            pos.append(p)
            nor.append(n)
            col.append(color)
            if len(hs) == 1:
                art.append((nombre[hs[0]], 0, 0, 0))
                peso.append((1.0, 0, 0, 0))
            else:
                # arriba de la caja, el hueso de arriba; abajo, el de la caja
                k = (p[1] - lo) / (hi - lo) if hi > lo else 0.5
                k = min(max((k - 0.6) / 0.4, 0.0), 1.0)
                art.append((nombre[hs[0]], nombre[hs[1]], 0, 0))
                peso.append((1.0 - k, k, 0, 0))
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]

# ------------------------------------------------------------------ animaciones


def q(eje, grados):
    a = math.radians(grados) / 2
    s = math.sin(a)
    return (eje[0] * s, eje[1] * s, eje[2] * s, math.cos(a))


X, Y, Z = (1, 0, 0), (0, 1, 0), (0, 0, 1)


def qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


# Cada animación: duración y, por hueso, una función del tiempo que da la rotación;
# "cadera.t" da la traslación de la cadera. Se muestrea cada 1/30 s (lineal).
def caminar(t):
    f = 2 * math.pi * t / 0.9
    s = math.sin(f)
    return {
        "muslo.i": q(X, -32 * s), "muslo.d": q(X, 32 * s),
        "pierna.i": q(X, 40 * max(0.0, math.sin(f + 1.6))), "pierna.d": q(X, 40 * max(0.0, math.sin(f + 1.6 + math.pi))),
        "brazo.i": q(X, 28 * s), "brazo.d": qmul(q(X, -28 * s), q(X, -20)),
        "antebrazo.i": q(X, -15), "antebrazo.d": q(X, -35),
        "pecho": q(Y, 6 * s), "cabeza": q(Y, -5 * s),
        "cadera.t": (0, 0.95 + 0.035 * abs(math.cos(f)), 0),
    }


def quieto(t):
    f = 2 * math.pi * t / 3.0
    return {
        "pecho": q(X, 2 * math.sin(f)), "cabeza": q(X, -2 * math.sin(f)),
        "brazo.i": q(Z, 4 + math.sin(f)), "brazo.d": qmul(q(Z, -4 - math.sin(f)), q(X, -20)),
        "antebrazo.d": q(X, -35), "antebrazo.i": q(X, -10),
        "cadera.t": (0, 0.95 - 0.005 * math.sin(f), 0),
    }


# El golpe: levantar el hacha por detrás de la cabeza (hasta 0,35 s), bajarla
# rápido (golpe a los 0,5 s) y volver. Los dos brazos la sostienen.
def hachazo(t):
    claves = [(0, -20, -35, 0), (0.35, -165, -40, 15), (0.5, -55, -5, -20), (0.8, -20, -35, 0)]
    for (t0, a0, c0, p0), (t1, a1, c1, p1) in zip(claves, claves[1:]):
        if t <= t1 or t1 == claves[-1][0]:
            k = (t - t0) / (t1 - t0)
            k = k * k * (3 - 2 * k)
            a, c, p = a0 + (a1 - a0) * k, c0 + (c1 - c0) * k, p0 + (p1 - p0) * k
            break
    return {
        "brazo.d": qmul(q(Z, -8), q(X, a)), "antebrazo.d": q(X, c),
        "brazo.i": qmul(q(Z, -25), q(X, a * 0.8)), "antebrazo.i": q(X, c),
        "pecho": q(X, p * 0.6), "cadera.t": (0, 0.95 - 0.04 * max(0.0, -p) / 20, 0),
        "muslo.i": q(X, -10), "muslo.d": q(X, 12), "pierna.d": q(X, 10),
    }


animaciones = [("quieto", 3.0, quieto), ("caminar", 0.9, caminar), ("hachazo", 0.8, hachazo)]

# ------------------------------------------------------------------ el archivo


class Buf:
    def __init__(self):
        self.data = b""
        self.views = []
        self.accs = []

    def acc(self, raw, ct, typ, count, **kw):
        self.data += b"\0" * ((4 - len(self.data) % 4) % 4)
        self.views.append({"buffer": 0, "byteOffset": len(self.data), "byteLength": len(raw)})
        self.data += raw
        a = {"bufferView": len(self.views) - 1, "componentType": ct, "type": typ, "count": count}
        a.update(kw)
        self.accs.append(a)
        return len(self.accs) - 1


def floats(vs):
    return b"".join(struct.pack("<%df" % len(v), *v) for v in vs)


b = Buf()
n = len(pos)
a_pos = b.acc(floats(pos), 5126, "VEC3", n,
              min=[min(p[k] for p in pos) for k in range(3)], max=[max(p[k] for p in pos) for k in range(3)])
a_nor = b.acc(floats(nor), 5126, "VEC3", n)
a_col = b.acc(floats(col), 5126, "VEC4", n)
a_art = b.acc(b"".join(struct.pack("<4B", *j) for j in art), 5121, "VEC4", n)
a_peso = b.acc(floats(peso), 5126, "VEC4", n)
a_idx = b.acc(struct.pack("<%dH" % len(idx), *idx), 5123, "SCALAR", len(idx))
# las inversas de bind: los huesos no rotan en reposo, así que es bajar a su lugar
ibm = []
for i in range(len(huesos)):
    p = en_mundo(i)
    ibm += [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -p[0], -p[1], -p[2], 1]
a_ibm = b.acc(struct.pack("<%df" % len(ibm), *ibm), 5126, "MAT4", len(huesos))

anims = []
for nom, dur, f in animaciones:
    cuadros = int(round(dur * 30))
    ts = [dur * k / cuadros for k in range(cuadros + 1)]
    muestras = [f(t) for t in ts]
    a_t = b.acc(struct.pack("<%df" % len(ts), *ts), 5126, "SCALAR", len(ts), min=[0], max=[dur])
    samplers, canales = [], []
    for clave in sorted(muestras[0]):
        if clave == "cadera.t":
            out = b.acc(floats([m[clave] for m in muestras]), 5126, "VEC3", len(ts))
            destino = {"node": nombre["cadera"], "path": "translation"}
        else:
            out = b.acc(floats([m[clave] for m in muestras]), 5126, "VEC4", len(ts))
            destino = {"node": nombre[clave], "path": "rotation"}
        samplers.append({"input": a_t, "output": out})
        canales.append({"sampler": len(samplers) - 1, "target": destino})
    anims.append({"name": nom, "samplers": samplers, "channels": canales})

nodos = []
for i, (nom, padre, t) in enumerate(huesos):
    nodo = {"name": nom, "translation": list(t)}
    hijos = [k for k, h in enumerate(huesos) if h[1] == i]
    if hijos:
        nodo["children"] = hijos
    nodos.append(nodo)
nodos.append({"name": "leñador", "mesh": 0, "skin": 0})
gltf = {
    "asset": {"version": "2.0", "generator": "examples/bosque/personaje.py"},
    "scene": 0,
    "scenes": [{"nodes": [0, len(nodos) - 1]}],
    "nodes": nodos,
    "skins": [{"name": "esqueleto", "joints": list(range(len(huesos))), "inverseBindMatrices": a_ibm, "skeleton": 0}],
    "meshes": [{"name": "leñador", "primitives": [{"attributes": {"POSITION": a_pos, "NORMAL": a_nor, "COLOR_0": a_col,
                                                                   "JOINTS_0": a_art, "WEIGHTS_0": a_peso}, "indices": a_idx}]}],
    "animations": anims,
    "bufferViews": b.views,
    "accessors": b.accs,
}
bin_ = b.data + b"\0" * ((4 - len(b.data) % 4) % 4)
gltf["buffers"] = [{"byteLength": len(bin_)}]
js = json.dumps(gltf, ensure_ascii=False).encode()
js += b" " * ((4 - len(js) % 4) % 4)
glb = struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(js) + 8 + len(bin_))
glb += struct.pack("<I4s", len(js), b"JSON") + js + struct.pack("<I4s", len(bin_), b"BIN\0") + bin_
open(os.path.join(aqui, "personaje.glb"), "wb").write(glb)
print("personaje.glb:", len(glb), "bytes,", n, "vértices,", len(huesos), "huesos")
