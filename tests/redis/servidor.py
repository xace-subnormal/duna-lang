# Un servidor Redis falso para tests/redis/cliente.duna (no hace falta redis-server):
# entiende RESP y unos pocos comandos, y manda cada tanda de respuestas en trozos de
# tamaño al azar (con semilla fija), así el cliente tiene que juntar respuestas
# partidas y separar varias que llegan juntas. La tanda que trae QUIT se contesta
# en un solo envío y se cierra la conexión. Atiende una conexión y termina.
import random, socket, sys, time

rnd = random.Random(7)
datos = {}


def bulk(b):
    return b"$-1\r\n" if b is None else b"$%d\r\n%s\r\n" % (len(b), b)


def arr(xs):
    return b"*%d\r\n" % len(xs) + b"".join(xs)


def atender(args):
    cmd = args[0].upper()
    a = args[1:]
    if cmd == b"PING":
        return b"+PONG\r\n" if not a else bulk(a[0])
    if cmd == b"ECHO":
        return bulk(a[0])
    if cmd == b"SET":
        datos[a[0]] = a[1]
        return b"+OK\r\n"
    if cmd == b"GET":
        v = datos.get(a[0])
        return bulk(v) if not isinstance(v, list) else b"-WRONGTYPE Operation against a key holding the wrong kind of value\r\n"
    if cmd == b"DEL":
        n = sum(1 for k in a if datos.pop(k, None) is not None)
        return b":%d\r\n" % n
    if cmd == b"INCR":
        try:
            n = int(datos.get(a[0], b"0")) + 1
        except ValueError:
            return b"-ERR value is not an integer or out of range\r\n"
        datos[a[0]] = b"%d" % n
        return b":%d\r\n" % n
    if cmd in (b"RPUSH", b"LPUSH"):
        l = datos.setdefault(a[0], [])
        for v in a[1:]:
            l.append(v) if cmd == b"RPUSH" else l.insert(0, v)
        return b":%d\r\n" % len(l)
    if cmd == b"LRANGE":
        l = datos.get(a[0], [])
        i, j = int(a[1]), int(a[2])
        j = len(l) - 1 if j == -1 else j
        return arr([bulk(x) for x in l[i:j + 1]])
    if cmd == b"MGET":
        return arr([bulk(datos.get(k) if not isinstance(datos.get(k), list) else None) for k in a])
    if cmd == b"NIVELES":   # un arreglo anidado, con nil y un entero negativo
        return arr([arr([bulk(b"a"), arr([])]), b"*-1\r\n", b":-7\r\n", arr([arr([arr([bulk(b"hondo")])])])])
    if cmd == b"RESP3":     # tipos de RESP3
        return b"%2\r\n+uno\r\n:1\r\n+dos\r\n,2.5\r\n" + b"#t\r\n" + b"_\r\n" + b">2\r\n+mensaje\r\n$4\r\nhola\r\n"
    if cmd == b"QUIT":
        return b"+OK\r\n"
    return b"-ERR unknown command '%s'\r\n" % args[0]


def comandos(buf):
    """Los comandos completos del principio de buf, y cuántos bytes usaron."""
    out, i = [], 0
    while True:
        try:
            j = buf.index(b"\r\n", i)
            n = int(buf[i + 1:j])
            k, args = j + 2, []
            for _ in range(n):
                e = buf.index(b"\r\n", k)
                m = int(buf[k + 1:e])
                if len(buf) < e + 2 + m + 2:
                    raise ValueError
                args.append(buf[e + 2:e + 2 + m])
                k = e + 4 + m
        except ValueError:
            return out, i
        out.append(args)
        i = k


s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", 0))
s.listen(1)
print("listo", s.getsockname()[1], flush=True)
s.settimeout(30)
c, _ = s.accept()
c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
buf = b""
fin = False
while not fin:
    r = c.recv(65536)
    if not r:
        break
    buf += r
    cs, usados = comandos(buf)
    buf = buf[usados:]
    # Los comandos que llegaron juntos (en tubería) se contestan juntos
    salida = b""
    for args in cs:
        salida += atender(args)
        if args[0].upper() == b"QUIT":
            fin = True
            break
    if fin:
        # La última tanda (varias respuestas y el +OK de QUIT) va en un solo paquete,
        # y enseguida se cierra: el cliente tiene que entregar todas antes de Closed
        c.sendall(salida)
        break
    k = 0
    while k < len(salida):
        n = rnd.choice([1, 2, 3, 7, 50, 4096])
        c.sendall(salida[k:k + n])
        k += n
        time.sleep(0.001)
c.close()
