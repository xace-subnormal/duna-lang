# Cliente WebSocket escrito a mano para tests/websocket/servidor.duna: cada caso abre
# una conexión, manda bytes exactos (buenos y malos) y escribe lo que contestó el
# servidor. Argumento: el puerto.
import base64, hashlib, os, socket, struct, sys, time

port = int(sys.argv[1])
GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


def conectar():
    for _ in range(100):
        try:
            s = socket.create_connection(("127.0.0.1", port), timeout=10)
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            return s
        except OSError:
            time.sleep(0.05)
    raise SystemExit("no se pudo conectar")


def leer(s, n):
    b = b""
    while len(b) < n:
        r = s.recv(n - len(b))
        if not r:
            raise EOFError
        b += r
    return b


def cabecera(s):
    b = b""
    while not b.endswith(b"\r\n\r\n"):
        r = s.recv(1)
        if not r:
            break
        b += r
    return b.decode()


def saludo(s, ruta="/eco", extra="", version="13", upgrade=True):
    key = base64.b64encode(os.urandom(16)).decode()
    pedido = f"GET {ruta} HTTP/1.1\r\nHost: 127.0.0.1\r\n"
    if upgrade:
        pedido += "Upgrade: WebSocket\r\nConnection: keep-alive, Upgrade\r\n"
    pedido += f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: {version}\r\n{extra}\r\n"
    s.sendall(pedido.encode())
    r = cabecera(s)
    esperado = base64.b64encode(hashlib.sha1(key.encode() + GUID).digest()).decode()
    return r, esperado


def frame(op, datos, fin=True, mask=True, rsv=0):
    b0 = (0x80 if fin else 0) | rsv | op
    n = len(datos)
    m = 0x80 if mask else 0
    if n < 126:
        h = struct.pack("!BB", b0, m | n)
    elif n < 65536:
        h = struct.pack("!BBH", b0, m | 126, n)
    else:
        h = struct.pack("!BBQ", b0, m | 127, n)
    if not mask:
        return h + datos
    k = os.urandom(4)
    return h + k + bytes(x ^ k[i % 4] for i, x in enumerate(datos))


def recibir(s):
    b0, b1 = leer(s, 2)
    assert b1 & 0x80 == 0, "el servidor enmascaró"
    n = b1 & 0x7F
    if n == 126:
        n = struct.unpack("!H", leer(s, 2))[0]
    elif n == 127:
        n = struct.unpack("!Q", leer(s, 8))[0]
    return b0 & 0x80 != 0, b0 & 0x0F, leer(s, n)


def mostrar(f):
    fin, op, d = f
    if op == 8:
        code = struct.unpack("!H", d[:2])[0] if len(d) >= 2 else None
        return f"close {code} {d[2:].decode()!r}"
    if op == 1:
        t = d.decode()
        return f"texto {t!r}" if len(t) <= 40 else f"texto de {len(t)} caracteres"
    if op == 2:
        return f"binario de {len(d)} bytes"
    return f"op {op} {d!r}"


def rechazo(s, r):
    """La primera línea de un error HTTP, su cuerpo, y si después se cortó."""
    n = int([l.split(":")[1] for l in r.split("\r\n") if l.lower().startswith("content-length")][0])
    return f"{r.split(chr(13))[0]} | {leer(s, n).decode().strip()!r} | cortó: {cerrado(s)}"


def cerrado(s):
    try:
        return s.recv(1) == b""
    except OSError:
        return True


def caso(nombre):
    print(f"== {nombre}", flush=True)


# 0. Una conexión que no pide WebSocket (no empieza con GET): se ignora
caso("no es GET")
s = conectar()
s.sendall(b"HELLO\r\n")
s.close()
time.sleep(0.1)

# 1. Lo normal
caso("normal")
s = conectar()
r, esperado = saludo(s, "/eco?sala=1")
print(r.split("\r\n")[0], "| accept bien:", f"Sec-WebSocket-Accept: {esperado}" in r)
s.sendall(frame(1, b"hola"))
print(mostrar(recibir(s)))
# Un texto partido en tres, con un ping en el medio: el pong llega primero
s.sendall(frame(1, b"frag", fin=False) + frame(0, "mén".encode(), fin=False) + frame(9, b"latido") + frame(0, b"tado"))
print(mostrar(recibir(s)))
print(mostrar(recibir(s)))
# Largos de 16 y de 64 bits; el binario vuelve igual
s.sendall(frame(1, ("ñ" * 100).encode()))
print(mostrar(recibir(s)))
datos = bytes(i % 256 for i in range(70000))
s.sendall(frame(2, datos))
f = recibir(s)
print(mostrar(f), "| iguales:", f[2] == datos)
# Mensajes vacíos y varios juntos en un solo envío, de a un byte
todo = frame(1, b"") + frame(2, b"") + frame(1, b"a") + frame(1, b"b")
for i in range(len(todo)):
    s.sendall(todo[i:i + 1])
for _ in range(4):
    print(mostrar(recibir(s)))
# El cliente cierra, con dos mensajes antes en el mismo envío: el servidor los
# entrega antes de Closed, contesta el close con el mismo código y corta
s.sendall(frame(1, b"penultimo") + frame(1, b"ultimo") + frame(8, struct.pack("!H", 1000) + "chau".encode()))
print(mostrar(recibir(s)), "| cortó:", cerrado(s))
s.close()

# 2. El servidor pide cerrar
caso("cierra el servidor")
s = conectar()
saludo(s)
s.sendall(frame(1, b"cerrar"))
print(mostrar(recibir(s)))
s.sendall(frame(1, b"ya no se lee"))   # después de su close se recibe, pero no se contesta
s.sendall(frame(8, struct.pack("!H", 1000)))
print("cortó:", cerrado(s))
s.close()

# 3. Errores de protocolo: close con el código y se corta
errores = [
    ("frame sin máscara", frame(1, b"x", mask=False)),
    ("texto que no es UTF-8", frame(1, b"\xff\xfe")),
    ("bits RSV", frame(1, b"x", rsv=0x40)),
    ("opcode desconocido", frame(3, b"x")),
    ("ping de más de 125 bytes", frame(9, b"x" * 126)),
    ("ping partido", frame(9, b"x", fin=False)),
    ("continuación sin mensaje", frame(0, b"x")),
    ("mensaje nuevo en medio de uno partido", frame(1, b"a", fin=False) + frame(1, b"b")),
    ("close de 1 byte", frame(8, b"\x03")),
    ("close con código 1005", frame(8, struct.pack("!H", 1005))),
    ("largo de más de 16 MB", struct.pack("!BBQ", 0x82, 0xFF, 1 << 25) + b"\0\0\0\0"),
]
for nombre, malo in errores:
    caso(nombre)
    s = conectar()
    saludo(s)
    s.sendall(malo)
    print(mostrar(recibir(s)), "| cortó:", cerrado(s))
    s.close()

# 4. Saludos malos: un error HTTP y se corta
caso("sin Upgrade")
s = conectar()
r, _ = saludo(s, upgrade=False)
print(rechazo(s, r))
s.close()
caso("versión 12")
s = conectar()
r, _ = saludo(s, version="12")
print([l for l in r.split("\r\n") if l.startswith("Sec-WebSocket-Version")], rechazo(s, r))
s.close()
caso("cabecera enorme")
s = conectar()
s.sendall(b"GET / HTTP/1.1\r\n" + b"X-Relleno: " + b"a" * 20000 + b"\r\n")
print(rechazo(s, cabecera(s)))
s.close()

# 5. Se corta sin close
caso("se corta")
s = conectar()
saludo(s)
s.sendall(frame(1, b"y me voy"))
print(mostrar(recibir(s)))
s.close()
time.sleep(0.1)

# 6. Tres mensajes y el corte, sin close y sin esperar respuesta
caso("tres y se corta")
s = conectar()
saludo(s)
s.sendall(frame(1, b"uno") + frame(1, b"dos") + frame(1, b"tres"))
s.shutdown(socket.SHUT_RDWR)
s.close()
time.sleep(0.2)

caso("salir")
s = conectar()
saludo(s)
s.sendall(frame(1, b"salir"))
time.sleep(0.2)
s.close()
