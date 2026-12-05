# Revisa el cuadro que guardó tests/gpu/cubo.duna (DUNA_CAPTURA, en formato PPM):
# arriba a la izquierda, el blanco de Pantalla; en el centro, el cubo rojo; abajo a
# la derecha, el fondo. Uso: python3 revisar.py cuadro.ppm
import sys

d = open(sys.argv[1], "rb").read()
cab = d.split(b"\n", 3)
w, h = map(int, cab[1].split())
px = cab[3]


def color(fx, fy):
    x, y = int(fx * (w - 1)), int(fy * (h - 1))
    return tuple(px[(y * w + x) * 3 : (y * w + x) * 3 + 3])


def cerca(c, esperado, tol=8):
    return all(abs(a - b) <= tol for a, b in zip(c, esperado))


errores = []
for nombre, (fx, fy), esperado in [
    ("Pantalla", (0.02, 0.02), (255, 255, 255)),
    ("cubo", (0.5, 0.5), (255, 0, 0)),
    ("fondo", (0.98, 0.98), (10, 20, 30)),
]:
    c = color(fx, fy)
    if not cerca(c, esperado):
        errores.append(f"{nombre}: {c}, se esperaba {esperado}")
print("\n".join(errores) if errores else "ok")
