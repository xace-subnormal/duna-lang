# Genera los modelos de prueba de tests/engine/gltf.duna: caja.glb (todo en un archivo),
# escena.gltf + escena.bin (JSON con un buffer externo y otro como data URI) y
# brazo.glb (una malla con esqueleto de dos articulaciones que se dobla).
# Uso: python3 tests/engine/gltf/generar.py (desde la raíz del repositorio).
import base64, json, os, struct

aqui = os.path.dirname(os.path.abspath(__file__))

def pad4(b, fill=b"\0"):
    return b + fill * ((4 - len(b) % 4) % 4)

class Buf:
    def __init__(self):
        self.data = b""
        self.views = []
        self.accs = []
    def view(self, raw, stride=None):
        self.data = pad4(self.data)
        v = {"buffer": 0, "byteOffset": len(self.data), "byteLength": len(raw)}
        if stride: v["byteStride"] = stride
        self.data += raw
        self.views.append(v)
        return len(self.views) - 1
    def acc(self, view, ct, typ, count, **kw):
        a = {"bufferView": view, "componentType": ct, "type": typ, "count": count}
        a.update(kw)
        self.accs.append(a)
        return len(self.accs) - 1

# Un cuadrado con dos triángulos en el plano z = 0 (mira hacia +z en glTF).
b = Buf()
pos = [(-1, -1, 0), (1, -1, 0), (1, 1, 0), (-1, 1, 0)]
nor = [(0, 0, 1)] * 4
uv = [(0, 1), (1, 1), (1, 0), (0, 0)]
col = [(255, 0, 0, 255), (0, 255, 0, 255), (0, 0, 255, 255), (255, 255, 255, 128)]
# posición y normal intercaladas (byteStride 24)
inter = b"".join(struct.pack("<6f", *p, *n) for p, n in zip(pos, nor))
vi = b.view(inter, 24)
a_pos = b.acc(vi, 5126, "VEC3", 4, byteOffset=0, min=[-1, -1, 0], max=[1, 1, 0])
a_nor = b.acc(vi, 5126, "VEC3", 4, byteOffset=12)
a_uv = b.acc(b.view(b"".join(struct.pack("<2f", *t) for t in uv)), 5126, "VEC2", 4)
a_col = b.acc(b.view(b"".join(struct.pack("<4B", *c) for c in col)), 5121, "VEC4", 4, normalized=True)
a_idx = b.acc(b.view(struct.pack("<6H", 0, 1, 2, 0, 2, 3)), 5123, "SCALAR", 6)
# animación: rotación lineal alrededor de y (0 → 90° en 1 s), traslación por pasos
t = b.acc(b.view(struct.pack("<3f", 0, 0.5, 1)), 5126, "SCALAR", 3, min=[0], max=[1])
import math
def qy(a): return (0, math.sin(a / 2), 0, math.cos(a / 2))
rot = b.acc(b.view(b"".join(struct.pack("<4f", *qy(a)) for a in (0, math.pi / 4, math.pi / 2))), 5126, "VEC4", 3)
tra = b.acc(b.view(struct.pack("<9f", 1, 0, 0, 2, 0, 0, 3, 0, 0)), 5126, "VEC3", 3)
# cúbica: 2 claves, (in, valor, out) cada una; de 0 a 4 en x con tangentes 0
t2 = b.acc(b.view(struct.pack("<2f", 0, 2)), 5126, "SCALAR", 2)
cub = b.acc(b.view(struct.pack("<18f", 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 4, 1, 0, 0, 0, 0)), 5126, "VEC3", 6)
glb_json = {
    "asset": {"version": "2.0", "generator": "duna tests"},
    "scene": 0,
    "scenes": [{"nodes": [0]}],
    "nodes": [
        {"name": "raiz", "children": [1], "translation": [1, 2, 3], "rotation": list(qy(math.pi / 2)), "scale": [2, 2, 2]},
        {"name": "cuadrado", "mesh": 0, "translation": [0, 1, 0]},
    ],
    "meshes": [{"primitives": [{"attributes": {"POSITION": a_pos, "NORMAL": a_nor, "TEXCOORD_0": a_uv, "COLOR_0": a_col}, "indices": a_idx, "material": 0}]}],
    "materials": [{"name": "rojo", "pbrMetallicRoughness": {"baseColorFactor": [1, 0.5, 0.25, 1], "baseColorTexture": {"index": 0}, "metallicFactor": 0},
                   "emissiveFactor": [0.1, 0.2, 0.3], "alphaMode": "MASK", "alphaCutoff": 0.3, "doubleSided": True}],
    "textures": [{"source": 0, "sampler": 0}],
    "samplers": [{"magFilter": 9728}],
    "images": [{"name": "punto", "bufferView": None, "mimeType": "image/png"}],
    "animations": [
        {"name": "girar", "samplers": [{"input": t, "output": rot}, {"input": t, "output": tra, "interpolation": "STEP"}],
         "channels": [{"sampler": 0, "target": {"node": 1, "path": "rotation"}}, {"sampler": 1, "target": {"node": 0, "path": "translation"}}]},
        {"name": "suave", "samplers": [{"input": t2, "output": cub, "interpolation": "CUBICSPLINE"}],
         "channels": [{"sampler": 0, "target": {"node": 1, "path": "translation"}}]},
    ],
}
# una "imagen" falsa: solo la firma de PNG y unos bytes
png = b"\x89PNG\r\n\x1a\n" + b"duna"
glb_json["images"][0]["bufferView"] = b.view(png)
glb_json["bufferViews"] = b.views
glb_json["accessors"] = b.accs
bin_ = pad4(b.data)
glb_json["buffers"] = [{"byteLength": len(bin_)}]
js = pad4(json.dumps(glb_json).encode(), b" ")
glb = struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(js) + 8 + len(bin_))
glb += struct.pack("<I4s", len(js), b"JSON") + js + struct.pack("<I4s", len(bin_), b"BIN\0") + bin_
open(os.path.join(aqui, "caja.glb"), "wb").write(glb)

# escena.gltf: un triángulo sin índices ni normales (se dibuja plano), en una tira
# (mode 5, 4 vértices: 2 triángulos), con el buffer 0 externo y el 1 como data URI;
# un nodo con matriz y un accesor disperso que mueve el vértice 3.
e = Buf()
tri = [(0, 0, 0), (1, 0, 0), (0, 1, 0), (1, 1, 0)]
ep = e.acc(e.view(b"".join(struct.pack("<3f", *p) for p in tri)), 5126, "VEC3", 4)
datos0 = pad4(e.data)
sp_idx = struct.pack("<H", 3) + b"\0\0"
sp_val = struct.pack("<3f", 5, 5, 5)
datos1 = sp_idx + sp_val
views = e.views + [{"buffer": 1, "byteOffset": 0, "byteLength": 2}, {"buffer": 1, "byteOffset": 4, "byteLength": 12}]
accs = e.accs + [{"componentType": 5126, "type": "VEC3", "count": 4, "bufferView": 0,
                  "sparse": {"count": 1, "indices": {"bufferView": 1, "componentType": 5123}, "values": {"bufferView": 2}}}]
escena = {
    "asset": {"version": "2.0"},
    "nodes": [{"name": "tira", "mesh": 0, "matrix": [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 4, 5, 6, 1]}, {"name": "suelta"}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 1}, "mode": 5}]}],
    "accessors": accs,
    "bufferViews": views,
    "buffers": [{"uri": "escena%20datos.bin", "byteLength": len(datos0)},
                {"uri": "data:application/octet-stream;base64," + base64.b64encode(datos1).decode(), "byteLength": len(datos1)}],
}
open(os.path.join(aqui, "escena datos.bin"), "wb").write(datos0)
open(os.path.join(aqui, "escena.gltf"), "w").write(json.dumps(escena, indent=1))

# brazo.glb: una tira de 2 × 3 vértices a lo largo de y (filas en y = 0, 1, 2) con
# dos articulaciones: "hombro" en el origen y "codo" en y = 1, hijo del hombro. La
# fila de abajo sigue al hombro, la de arriba al codo y la del medio a los dos
# (pesos u8 normalizados 128 y 127, que no suman exactamente 1). Las articulaciones
# son u8. El nodo de la malla está movido a x = 5: con esqueleto, su transformación
# no cuenta. La animación dobla el codo 90° alrededor de z en 1 s.
b = Buf()
pos = [(x, y, 0) for y in (0, 1, 2) for x in (-0.5, 0.5)]
a_pos = b.acc(b.view(b"".join(struct.pack("<3f", *p) for p in pos)), 5126, "VEC3", 6, min=[-0.5, 0, 0], max=[0.5, 2, 0])
a_nor = b.acc(b.view(struct.pack("<3f", 0, 0, 1) * 6), 5126, "VEC3", 6)
joints = [(0, 0, 0, 0)] * 2 + [(0, 1, 0, 0)] * 2 + [(1, 0, 0, 0)] * 2
weights = [(255, 0, 0, 0)] * 2 + [(128, 127, 0, 0)] * 2 + [(255, 0, 0, 0)] * 2
a_j = b.acc(b.view(b"".join(struct.pack("<4B", *j) for j in joints)), 5121, "VEC4", 6)
a_w = b.acc(b.view(b"".join(struct.pack("<4B", *w) for w in weights)), 5121, "VEC4", 6, normalized=True)
a_idx = b.acc(b.view(struct.pack("<12H", 0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4)), 5123, "SCALAR", 12)
# matrices de bind inversas (por columnas): el hombro, la identidad; el codo, bajar 1
ibm = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1] + [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1]
a_ibm = b.acc(b.view(struct.pack("<32f", *ibm)), 5126, "MAT4", 2)
def qz(a): return (0, 0, math.sin(a / 2), math.cos(a / 2))
t = b.acc(b.view(struct.pack("<2f", 0, 1)), 5126, "SCALAR", 2, min=[0], max=[1])
rot = b.acc(b.view(b"".join(struct.pack("<4f", *qz(a)) for a in (0, math.pi / 2))), 5126, "VEC4", 2)
brazo = {
    "asset": {"version": "2.0", "generator": "duna tests"},
    "scene": 0,
    "scenes": [{"nodes": [0, 2]}],
    "nodes": [
        {"name": "hombro", "children": [1]},
        {"name": "codo", "translation": [0, 1, 0]},
        {"name": "brazo", "mesh": 0, "skin": 0, "translation": [5, 0, 0]},
    ],
    "skins": [{"name": "esqueleto", "joints": [0, 1], "inverseBindMatrices": a_ibm, "skeleton": 0}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": a_pos, "NORMAL": a_nor, "JOINTS_0": a_j, "WEIGHTS_0": a_w}, "indices": a_idx}]}],
    "animations": [{"name": "doblar", "samplers": [{"input": t, "output": rot}],
                    "channels": [{"sampler": 0, "target": {"node": 1, "path": "rotation"}}]}],
}
brazo["bufferViews"] = b.views
brazo["accessors"] = b.accs
bin_ = pad4(b.data)
brazo["buffers"] = [{"byteLength": len(bin_)}]
js = pad4(json.dumps(brazo).encode(), b" ")
glb = struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(js) + 8 + len(bin_))
glb += struct.pack("<I4s", len(js), b"JSON") + js + struct.pack("<I4s", len(bin_), b"BIN\0") + bin_
open(os.path.join(aqui, "brazo.glb"), "wb").write(glb)
