from collections import Counter

def palabras():
    x = 42
    for _ in range(2_000_000):
        x = x * 48271 % 2147483647
        yield f"w{x % 50000}"

cuenta = Counter(palabras())
print(len(cuenta), max(cuenta.values()), cuenta["w777"])
