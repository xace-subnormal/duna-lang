# Ordenar 10 millones de enteros y 1 millón de strings, con sorted (estable).
M = (1 << 64) - 1


def azar(i):
    z = (i * 0x9E3779B97F4A7C15 + 0x632BE59BD9B4E5B) & M
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & M
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & M
    z ^= z >> 31
    return z - (1 << 64) if z >> 63 else z


n = 10_000_000
xs = sorted(azar(i) for i in range(n))
print(xs[0], xs[n // 2], xs[n - 1])
m = 1_000_000
ss = sorted("k%d" % ((azar(i + n) & 0xFFFFFFFF) % 1000000000) for i in range(m))
print(ss[0], ss[m // 2], ss[m - 1])
