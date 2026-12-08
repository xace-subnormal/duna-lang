# Servidor de prueba para tests/binario_cliente.duna (red binaria: 4 bytes de largo,
# big-endian, y los datos). Manda mensajes juntos, partidos y vacíos; contesta cada
# mensaje que recibe; al final anuncia uno de más de 16 MB, que cierra la conexión.
import socket, struct, sys, time

def mensaje(b):
    return struct.pack(">I", len(b)) + b

def recibir(f):
    n = struct.unpack(">I", f.read(4))[0]
    return f.read(n)

s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 0))  # 0: uno libre
s.listen(1)
print("listo", s.getsockname()[1], flush=True)
s.settimeout(30)
c, _ = s.accept()
c.settimeout(30)
f = c.makefile("rb")
c.sendall(mensaje(b"uno") + mensaje(b"dos"))  # dos en un solo envio
for b in mensaje("partido ñ".encode()):        # uno partido byte por byte
    c.sendall(bytes([b]))
    time.sleep(0.002)
c.sendall(mensaje(b""))
for _ in range(3):
    d = recibir(f)
    c.sendall(mensaje(b"eco %d %d" % (len(d), sum(d))))
c.sendall(struct.pack(">I", 16 * 1024 * 1024 + 1) + b"x")
try:
    print("cerrado por el cliente:", c.recv(10) == b"", flush=True)
except OSError:
    print("cerrado por el cliente: True", flush=True)
