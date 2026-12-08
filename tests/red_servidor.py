# Servidor de prueba para tests/red_saliente.duna: espera una línea, la contesta
# con dos (la última sin salto de línea) y cierra la conexión.
import socket, sys
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 0))  # 0: uno libre
s.listen(1)
print("listo", s.getsockname()[1], flush=True)
s.settimeout(30)
c, _ = s.accept()
f = c.makefile("rwb")
line = f.readline()
f.write(b"eco: " + line)
f.write(b"fin sin salto de linea")
f.flush()
c.close()
