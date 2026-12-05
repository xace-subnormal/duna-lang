# Revisa el cuadro que guardó una prueba de tests/gpu (DUNA_CAPTURA, en formato
# PPM). Los colores esperados están en el .duna, en líneas como
#     // píxel: 0.5 0.5 255 0 0     (x e y de 0 a 1 desde arriba a la izquierda; r g b)
# Uso: python3 revisar.py prueba.duna cuadro.ppm
import sys

esperados = []
for linea in open(sys.argv[1], encoding="utf-8"):
    if linea.startswith("// píxel:"):
        v = linea.split(":", 1)[1].split()
        esperados.append(((float(v[0]), float(v[1])), tuple(int(x) for x in v[2:5])))

d = open(sys.argv[2], "rb").read()
cab = d.split(b"\n", 3)
w, h = map(int, cab[1].split())
px = cab[3]


def color(fx, fy):
    x, y = int(fx * (w - 1)), int(fy * (h - 1))
    return tuple(px[(y * w + x) * 3 : (y * w + x) * 3 + 3])


errores = []
for (fx, fy), esperado in esperados:
    c = color(fx, fy)
    if not all(abs(a - b) <= 8 for a, b in zip(c, esperado)):
        errores.append(f"píxel ({fx}, {fy}): {c}, se esperaba {esperado}")
if not esperados:
    errores.append("la prueba no dice qué colores esperar (// píxel: ...)")
print("\n".join(errores) if errores else "ok")
