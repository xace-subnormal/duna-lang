# Imprime n puertos TCP libres (por omisión, uno), separados por espacios: los pide
# al sistema con bind al puerto 0, todos a la vez para que no se repitan, y los
# cierra. Así las pruebas de red de varias copias del proyecto no chocan.
import socket, sys

n = int(sys.argv[1]) if len(sys.argv) > 1 else 1
ss = []
for _ in range(n):
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    ss.append(s)
print(" ".join(str(s.getsockname()[1]) for s in ss))
for s in ss:
    s.close()
