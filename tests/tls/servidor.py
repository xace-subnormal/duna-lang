# Servidor TLS de prueba para tests/tls/cliente.duna: acepta una conexión, contesta
# cada línea al revés y al final manda una línea larga (varios registros TLS).
# Certificado propio de prueba (tests/tls/cert.pem, para localhost): no sirve para
# otra cosa.
import os, socket, ssl, sys

aqui = os.path.dirname(os.path.abspath(__file__))
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(os.path.join(aqui, "cert.pem"), os.path.join(aqui, "clave.pem"))
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 0))  # 0: uno libre
s.listen(1)
s.settimeout(10)
print("listo", s.getsockname()[1], flush=True)
for _ in range(2):  # la primera confía en el certificado; la segunda lo rechaza
    try:
        c, _ = s.accept()
        c = ctx.wrap_socket(c, server_side=True)
    except (ssl.SSLError, OSError, socket.timeout):
        continue  # el cliente rechazó el certificado
    f = c.makefile("rwb")
    for linea in f:
        linea = linea.rstrip(b"\n")
        if linea == b"fin":
            f.write(b"x" * 50000 + b"\n")
            f.flush()
            break
        f.write(linea.decode()[::-1].encode() + b"\n")
        f.flush()
    f.close()
    c.close()
