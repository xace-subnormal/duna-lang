# Genera los datos de prueba de tests/lib/zlib.duna con el zlib de Python: cada
# caso es un .z (formato zlib), .gz o .deflate (crudo), y su original va en
# esperado.txt como "nombre largo crc32".
# Uso: python3 tests/lib/zlib/generar.py (desde la raíz del repositorio).
import gzip, os, random, zlib

aqui = os.path.dirname(os.path.abspath(__file__))
rnd = random.Random(7)
texto = (" ".join(rnd.choice(["duna", "arena", "viento", "ñandú", "sol", "camello", "oasis"]) for _ in range(3000))).encode()
casos = {
    "vacio": b"",
    "uno": b"a",
    "texto": texto,
    "azar": bytes(rnd.randrange(256) for _ in range(5000)),
    "repetido": b"x" * 4000 + b"yz" * 700,
    "mezcla": bytes(rnd.randrange(4) for _ in range(20000)) + texto[:3000],
}
lineas = []
def guardar(nombre, datos, original):
    open(os.path.join(aqui, nombre), "wb").write(datos)
    lineas.append(f"{nombre} {len(original)} {zlib.crc32(original)}")
for n, d in casos.items():
    for nivel in (0, 1, 9):
        guardar(f"{n}_{nivel}.z", zlib.compress(d, nivel), d)
    c = zlib.compressobj(6, zlib.DEFLATED, -15)
    guardar(f"{n}.deflate", c.compress(d) + c.flush(), d)
# bloques fijos a la fuerza (Z_FIXED) y varios bloques con Z_FULL_FLUSH en medio
c = zlib.compressobj(6, zlib.DEFLATED, 15, 8, zlib.Z_FIXED)
guardar("fijo.z", c.compress(texto) + c.flush(), texto)
c = zlib.compressobj(6, zlib.DEFLATED, 15)
partes = c.compress(texto[:4000]) + c.flush(zlib.Z_FULL_FLUSH) + c.compress(casos["azar"]) + c.flush(zlib.Z_SYNC_FLUSH) + c.compress(texto[4000:]) + c.flush()
guardar("partes.z", partes, texto[:4000] + casos["azar"] + texto[4000:])
gz = gzip.compress(texto, mtime=0)
guardar("texto.gz", gz, texto)
open(os.path.join(aqui, "esperado.txt"), "w").write("\n".join(lineas) + "\n")
