def pasos(n):
    k = 0
    while n != 1:
        n = n // 2 if n % 2 == 0 else 3 * n + 1
        k += 1
    return k

mejor = max(pasos(i) * 1_000_000 + i for i in range(1, 1_000_000))
print(mejor % 1_000_000, mejor // 1_000_000)
