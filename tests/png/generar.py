#!/usr/bin/env python3
"""Genera los PNG de prueba de lib/png y packages/png_c, y la salida esperada (png.txt).

Codifica cada imagen a mano (zlib y struct, sin bibliotecas de imágenes): todos los
tipos de color y profundidades, los cinco filtros, Adam7, paleta con tRNS, claves
de transparencia, varios IDAT, chunks auxiliares y archivos dañados. Los píxeles
esperados los calcula este mismo script desde las muestras que codificó, así que
la prueba no depende del decodificador que prueba.

Uso: python3 -I tests/png/generar.py   (reescribe tests/png/*.png y png.txt)
"""
import os
import random
import struct
import zlib

AQUI = os.path.dirname(os.path.abspath(__file__))
CANALES = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]


def chunk(tipo, datos):
    return struct.pack(">I", len(datos)) + tipo + datos + struct.pack(">I", zlib.crc32(tipo + datos) & 0xFFFFFFFF)


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def filas_crudas(muestras, w, h, prof, canales):
    """Las filas sin filtrar: muestras[y][x] es una tupla de canales."""
    filas = []
    for y in range(h):
        if prof >= 8:
            fila = bytearray()
            for x in range(w):
                for v in muestras[y][x]:
                    fila += bytes([v]) if prof == 8 else struct.pack(">H", v)
        else:
            bits = 0
            n = 0
            fila = bytearray()
            for x in range(w):
                bits = (bits << prof) | muestras[y][x][0]
                n += prof
                if n == 8:
                    fila.append(bits)
                    bits = n = 0
            if n:
                fila.append(bits << (8 - n))
        filas.append(bytes(fila))
    return filas


def filtrar(filas, bpp, primero):
    """Aplica un filtro por fila, rotando entre los cinco desde 'primero'."""
    out = bytearray()
    prev = bytes(len(filas[0])) if filas else b""
    for y, fila in enumerate(filas):
        f = (primero + y) % 5
        out.append(f)
        for i, x in enumerate(fila):
            a = fila[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            pred = [0, a, b, (a + b) // 2, paeth(a, b, c)][f]
            out.append((x - pred) & 255)
        prev = fila
    return bytes(out)


def a8(v, prof):
    return v >> 8 if prof == 16 else v if prof == 8 else v * 255 // ((1 << prof) - 1)


def color(r, g, b, a):
    return ((255 - a) << 24) | (r << 16) | (g << 8) | b


def esperado(muestras, w, h, tipo, prof, paleta, trns):
    px = []
    for y in range(h):
        for x in range(w):
            s = muestras[y][x]
            if tipo == 0:
                g = a8(s[0], prof)
                px.append(color(g, g, g, 0 if trns is not None and trns == s[0] else 255))
            elif tipo == 2:
                clave = trns is not None and tuple(trns) == tuple(s)
                px.append(color(a8(s[0], prof), a8(s[1], prof), a8(s[2], prof), 0 if clave else 255))
            elif tipo == 3:
                r, g, b = paleta[s[0]]
                a = trns[s[0]] if trns is not None and s[0] < len(trns) else 255
                px.append(color(r, g, b, a))
            elif tipo == 4:
                g = a8(s[0], prof)
                px.append(color(g, g, g, a8(s[1], prof)))
            else:
                px.append(color(*(a8(v, prof) for v in s)))
    return px


def png(w, h, tipo, prof, muestras, entrelazado=False, paleta=None, trns=None, idats=1, extra=True, primero=0):
    canales = CANALES[tipo]
    bpp = max(1, canales * prof // 8)
    if entrelazado:
        datos = b""
        for k, (x0, y0, dx, dy) in enumerate(ADAM7):
            xs = list(range(x0, w, dx))
            ys = list(range(y0, h, dy))
            if not xs or not ys:
                continue
            sub = [[muestras[y][x] for x in xs] for y in ys]
            datos += filtrar(filas_crudas(sub, len(xs), len(ys), prof, canales), bpp, primero + k)
    else:
        datos = filtrar(filas_crudas(muestras, w, h, prof, canales), bpp, primero)
    z = zlib.compress(datos, 9)
    out = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, prof, tipo, 0, 0, 1 if entrelazado else 0))
    if extra:
        out += chunk(b"tEXt", b"Comment\x00prueba de Duna")
    if paleta is not None:
        out += chunk(b"PLTE", b"".join(bytes(c) for c in paleta))
    if trns is not None:
        if tipo == 3:
            out += chunk(b"tRNS", bytes(trns))
        elif tipo == 0:
            out += chunk(b"tRNS", struct.pack(">H", trns))
        else:
            out += chunk(b"tRNS", struct.pack(">HHH", *trns))
    trozo = (len(z) + idats - 1) // idats
    for i in range(0, len(z), trozo):
        out += chunk(b"IDAT", z[i:i + trozo])
    return out + chunk(b"IEND", b"")


def aleatorias(rnd, w, h, canales, maximo):
    return [[tuple(rnd.randint(0, maximo) for _ in range(canales)) for _ in range(w)] for _ in range(h)]


def suma(px):
    return sum(p * (k + 1) % 1000000007 for k, p in enumerate(px))


def main():
    rnd = random.Random(2026)
    for f in os.listdir(AQUI):
        if f.endswith(".png"):
            os.remove(os.path.join(AQUI, f))
    casos = []   # (nombre, bytes, w, h, px) o (nombre, bytes, error)

    def bien(nombre, w, h, tipo, prof, muestras, **kw):
        datos = png(w, h, tipo, prof, muestras, **kw)
        casos.append((nombre, datos, w, h, esperado(muestras, w, h, tipo, prof, kw.get("paleta"), kw.get("trns"))))

    def mal(nombre, datos, error):
        casos.append((nombre, datos, error))

    # Una imagen chica, para ver los colores escritos
    m = [[(255, 0, 0, 255), (0, 255, 0, 128), (0, 0, 255, 0)], [(255, 255, 255, 255), (0, 0, 0, 255), (18, 52, 86, 200)]]
    bien("a_rgba_chica", 3, 2, 6, 8, m)
    # Todos los tipos y profundidades, sin y con Adam7, de tamaños impares
    for tipo, profs in ((0, (1, 2, 4, 8, 16)), (2, (8, 16)), (3, (1, 2, 4, 8)), (4, (8, 16)), (6, (8, 16))):
        for prof in profs:
            for entre in (False, True):
                w, h = 13, 11
                if tipo == 3:
                    n = rnd.randint(1, 1 << prof)
                    paleta = [(rnd.randint(0, 255), rnd.randint(0, 255), rnd.randint(0, 255)) for _ in range(n)]
                    muestras = aleatorias(rnd, w, h, 1, n - 1)
                    trns = [rnd.randint(0, 255) for _ in range(rnd.randint(0, n))] if prof == 8 else None
                    bien(f"c{tipo}_{prof}{'_i' if entre else ''}", w, h, tipo, prof, muestras, entrelazado=entre, paleta=paleta, trns=trns, primero=prof)
                else:
                    muestras = aleatorias(rnd, w, h, CANALES[tipo], (1 << prof) - 1)
                    bien(f"c{tipo}_{prof}{'_i' if entre else ''}", w, h, tipo, prof, muestras, entrelazado=entre, primero=prof + tipo)
    # Claves de transparencia en gris y RGB (también de 16 bits)
    g = aleatorias(rnd, 6, 5, 1, 3)
    bien("clave_gris", 6, 5, 0, 2, g, trns=2)
    c = aleatorias(rnd, 6, 5, 3, 1)
    bien("clave_rgb16", 6, 5, 2, 16, [[tuple(v * 65535 for v in p) for p in fila] for fila in c], trns=(65535, 0, 65535))
    # Bordes: un píxel; una columna y una fila con Adam7 (pasadas vacías); varios IDAT
    bien("borde_1x1", 1, 1, 6, 8, [[(1, 2, 3, 4)]], extra=False)
    bien("borde_1x9_i", 1, 9, 2, 8, aleatorias(rnd, 1, 9, 3, 255), entrelazado=True)
    bien("borde_9x1_i", 9, 1, 0, 1, aleatorias(rnd, 9, 1, 1, 1), entrelazado=True)
    bien("borde_idat_varios", 40, 30, 2, 8, aleatorias(rnd, 40, 30, 3, 255), idats=7)
    # Una grande, para medir (un degradado: se comprime bien)
    grande = [[((x * 255) // 511, (y * 255) // 511, (x ^ y) & 255, 255) for x in range(512)] for y in range(512)]
    bien("grande_512", 512, 512, 6, 8, grande)

    # Archivos dañados
    base = png(4, 4, 2, 8, aleatorias(rnd, 4, 4, 3, 255), extra=False)
    mal("x_no_png", b"GIF89a esto no es un png", "png: not a PNG (the signature does not match)")
    mal("x_vacio", b"", "png: not a PNG (the signature does not match)")
    mal("x_cortado", base[:len(base) // 2], "png: the IDAT chunk says it is {} bytes long and the file ends before that".format(struct.unpack(">I", base[33:37])[0]))
    roto = bytearray(base)
    roto[45] ^= 0xFF                              # un byte de IDAT: el CRC ya no coincide
    mal("x_crc", bytes(roto), "png: the CRC of the IDAT chunk does not match (damaged file)")

    def con_idat(w, h, tipo, prof, datos_crudos, extra_chunks=b""):
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, prof, tipo, 0, 0, 0)) + extra_chunks +
                chunk(b"IDAT", datos_crudos) + chunk(b"IEND", b""))

    mal("x_zlib", con_idat(4, 4, 2, 8, b"\x78\x9c no es deflate"), "png: the compressed data is damaged")
    mal("x_faltan", con_idat(4, 4, 2, 8, zlib.compress(bytes(20))), "png: image data is missing (expected 52 bytes)")
    mal("x_sobran", con_idat(4, 4, 2, 8, zlib.compress(bytes(60))), "png: extra data after the image")
    mal("x_filtro", con_idat(2, 1, 0, 8, zlib.compress(bytes([7, 1, 2]))), "png: there are rows with an unknown filter type")
    mal("x_paleta_fuera", con_idat(2, 1, 3, 8, zlib.compress(bytes([0, 0, 5])), chunk(b"PLTE", bytes(6))),
        "png: 1 pixel uses a color that is not in the palette")
    mal("x_sin_plte", con_idat(2, 1, 3, 8, zlib.compress(bytes([0, 0, 0]))), "png: the image uses a palette and has no PLTE")
    mal("x_profundidad", con_idat(2, 1, 2, 4, zlib.compress(bytes(3))), "png: 4 bits is not valid with color type 2")
    mal("x_critico", con_idat(1, 1, 0, 8, zlib.compress(bytes(2)), chunk(b"ABCD", b"")), "png: the ABCD chunk is required and unknown")
    mal("x_ancho_cero", con_idat(0, 1, 0, 8, zlib.compress(b"")), "png: the image measures 0×1")
    mal("x_enorme", con_idat(100000, 100000, 0, 8, zlib.compress(b"")), "png: the image is too big (100000×100000)")
    sin_idat = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 0, 0, 0, 0)) + chunk(b"IEND", b"")
    mal("x_sin_idat", sin_idat, "png: there is no image data (IDAT)")
    mal("x_trns_alfa", con_idat(1, 1, 6, 8, zlib.compress(bytes(5)), chunk(b"tRNS", bytes(2))), "png: tRNS is not valid with color type 6 (it already has alpha)")

    salida = []
    for caso in sorted(casos, key=lambda c: c[0]):
        nombre, datos = caso[0], caso[1]
        with open(os.path.join(AQUI, nombre + ".png"), "wb") as f:
            f.write(datos)
        if len(caso) == 5:
            _, _, w, h, px = caso
            linea = f"{nombre}: {w}×{h} {suma(px)}"
            if w * h <= 6:
                linea += " " + " ".join(f"{p:08x}" for p in px)
            salida.append(linea)
        else:
            salida.append(f"{nombre}: {caso[2]}")
    # Lo que png.duna imprime al final: la cabecera de c3_4_i y la opacidad de cada
    # píxel de a_rgba_chica
    salida.append("png_c.Info(width: 13, height: 11, depth: 4, color: 3, interlaced: true) palette")
    salida.append("[" + ", ".join(str(p[3]) for fila in m for p in fila) + "]")
    with open(os.path.join(AQUI, "png.txt"), "w") as f:
        f.write("\n".join(salida) + "\n")


main()
