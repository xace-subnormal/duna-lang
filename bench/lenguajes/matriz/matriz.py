N = 300
a = [((p // N) * (p % N) % 7 + 1) / 7.0 for p in range(N * N)]
b = [((p // N + 2 * (p % N)) % 5) / 5.0 for p in range(N * N)]
c = []
for i in range(N):
    for j in range(N):
        s = 0.0
        for k in range(N):
            s += a[i * N + k] * b[k * N + j]
        c.append(s)
t = 0.0
for v in c:
    t += v
print(int(t * 1000.0))
