# Servidor WebSocket escrito a mano para tests/websocket_cliente.duna: atiende cinco
# conexiones seguidas, cada una con un caso (normal, Accept equivocado, 404, cierre
# pedido por el cliente, frame enmascarado), y escribe lo que comprobó del cliente.
import base64, hashlib, os, socket, struct, sys

GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", 0))
s.listen(5)
print("listo", s.getsockname()[1], flush=True)
s.settimeout(30)
mascaras = set()


def leer(c, n):
    b = b""
    while len(b) < n:
        r = c.recv(n - len(b))
        if not r:
            raise EOFError
        b += r
    return b


def pedido(c):
    b = b""
    while not b.endswith(b"\r\n\r\n"):
        b += leer(c, 1)
    lineas = b.decode().split("\r\n")
    campos = {l.split(":", 1)[0].lower(): l.split(":", 1)[1].strip() for l in lineas[1:] if ":" in l}
    clave = campos.get("sec-websocket-key", "")
    bien = (lineas[0].startswith("GET /") and lineas[0].endswith(" HTTP/1.1") and campos.get("upgrade", "").lower() == "websocket"
            and "upgrade" in campos.get("connection", "").lower() and campos.get("sec-websocket-version") == "13"
            and len(base64.b64decode(clave)) == 16 and "host" in campos)
    print("pedido:", lineas[0], "| cabecera bien:", bien, flush=True)
    return base64.b64encode(hashlib.sha1(clave.encode() + GUID).digest()).decode()


def aceptar(c, accept, despues=b""):
    c.sendall(f"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {accept}\r\n\r\n".encode() + despues)


def frame(op, datos, fin=True, mask=False):
    n = len(datos)
    m = 0x80 if mask else 0
    h = struct.pack("!BB", (0x80 if fin else 0) | op, m | n) if n < 126 else (
        struct.pack("!BBH", (0x80 if fin else 0) | op, m | 126, n) if n < 65536 else struct.pack("!BBQ", (0x80 if fin else 0) | op, m | 127, n))
    if not mask:
        return h + datos
    return h + b"\1\2\3\4" + bytes(x ^ (i % 4 + 1) for i, x in enumerate(datos))


def recibir(c):
    """Un frame del cliente: tiene que venir enmascarado, con una máscara nueva."""
    b0, b1 = leer(c, 2)
    n = b1 & 0x7F
    if n == 126:
        n = struct.unpack("!H", leer(c, 2))[0]
    elif n == 127:
        n = struct.unpack("!Q", leer(c, 8))[0]
    assert b1 & 0x80, "el cliente no enmascaró"
    k = leer(c, 4)
    assert k not in mascaras, "el cliente repitió una máscara"
    mascaras.add(k)
    d = bytes(x ^ k[i % 4] for i, x in enumerate(leer(c, n)))
    return b0 & 0x0F, d


def mostrar(op, d):
    if op == 8:
        return f"close {struct.unpack('!H', d[:2])[0] if len(d) >= 2 else None} {d[2:].decode()!r}"
    if op == 1:
        t = d.decode()
        return f"texto {t!r}" if len(t) <= 40 else f"texto de {len(t)} caracteres"
    if op == 2:
        return f"binario de {len(d)} bytes"
    return f"op {op} {d!r}"


def cerrado(c):
    try:
        return c.recv(1) == b""
    except OSError:
        return True


# 1. Lo normal; al final el servidor pide cerrar
c, _ = s.accept()
aceptar(c, pedido(c))
c.sendall(frame(1, "bienvenida, ñandú".encode()))
print(mostrar(*recibir(c)))
c.sendall(frame(1, b"par", fin=False) + frame(9, b"hola?") + frame(0, b"ti", fin=False) + frame(0, b"do"))
print(mostrar(*recibir(c)))   # el pong, antes que la respuesta
print(mostrar(*recibir(c)))
datos = os.urandom(70000)
c.sendall(frame(2, datos))
op, d = recibir(c)
print(mostrar(op, d), "| iguales:", d == datos)
todo = frame(1, b"uno") + frame(1, b"dos")
for i in range(len(todo)):
    c.sendall(todo[i:i + 1])
print(mostrar(*recibir(c)))
print(mostrar(*recibir(c)))
# Dos mensajes y el close en un solo envío: el cliente los entrega antes de Closed
# (ya no los contesta: después del close no se manda nada)
c.sendall(frame(1, b"penultimo") + frame(1, b"ultimo") + frame(8, struct.pack("!H", 1001) + "me voy".encode()))
print(mostrar(*recibir(c)), "| cortó:", cerrado(c))
c.close()

# 2. Un Sec-WebSocket-Accept equivocado
c, _ = s.accept()
pedido(c)
aceptar(c, base64.b64encode(b"x" * 20).decode())
print("cortó:", cerrado(c))
c.close()

# 3. No es un servidor WebSocket
c, _ = s.accept()
pedido(c)
c.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n")
print("cortó:", cerrado(c))
c.close()

# 4. La respuesta 101 y el primer frame juntos; después el cliente pide cerrar
c, _ = s.accept()
aceptar(c, pedido(c), frame(1, b"junto con el saludo"))
print(mostrar(*recibir(c)))
c.sendall(frame(8, struct.pack("!H", 1000)))
print("cortó:", cerrado(c))
c.close()

# 5. Un frame del servidor con máscara: el cliente cierra con 1002
c, _ = s.accept()
aceptar(c, pedido(c))
c.sendall(frame(1, b"enmascarado", mask=True))
print(mostrar(*recibir(c)), "| cortó:", cerrado(c))
c.close()
