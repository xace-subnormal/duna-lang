ANCHO, ALTO, VUELTAS = 800, 600, 256

def vueltas(cr, ci):
    zr = zi = 0.0
    k = 0
    while k < VUELTAS and zr * zr + zi * zi <= 4.0:
        zr, zi = zr * zr - zi * zi + cr, 2.0 * zr * zi + ci
        k += 1
    return k

print(sum(vueltas(-2.0 + 3.0 * x / ANCHO, -1.0 + 2.0 * y / ALTO) for y in range(ALTO) for x in range(ANCHO)))
