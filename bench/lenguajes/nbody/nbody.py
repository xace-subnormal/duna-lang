import math

DT = 0.001
cs = [[0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 10.0], [1.0, 0.0, 0.0, 0.0, 3.0, 0.0, 0.1],
      [0.0, 2.0, 0.0, -2.2, 0.0, 0.1, 0.2], [-3.0, 0.0, 0.5, 0.0, -1.8, 0.0, 0.05]]

def mover(cs, i):
    x, y, z, vx, vy, vz, m = cs[i]
    ax = ay = az = 0.0
    for j, o in enumerate(cs):
        if j == i:
            continue
        dx, dy, dz = o[0] - x, o[1] - y, o[2] - z
        d2 = dx * dx + dy * dy + dz * dz + 0.01
        f = o[6] / (d2 * math.sqrt(d2))
        ax += dx * f
        ay += dy * f
        az += dz * f
    vx += ax * DT
    vy += ay * DT
    vz += az * DT
    return [x + vx * DT, y + vy * DT, z + vz * DT, vx, vy, vz, m]

for _ in range(500_000):
    cs = [mover(cs, i) for i in range(len(cs))]
s = 0.0
for c in cs:
    s += c[0] + c[1] + c[2]
print(int(s * 1_000_000.0))
