import socket, sys, time
puerto = int(sys.argv[1]) if len(sys.argv) > 1 else 47123
for i in range(50):  # espera a que el servidor abra el puerto
    try:
        a = socket.create_connection(("127.0.0.1", puerto))
        break
    except OSError:
        time.sleep(0.1)
time.sleep(0.2)
b = socket.create_connection(("127.0.0.1", puerto)); time.sleep(0.2)
a.sendall("hola desde a\n".encode()); time.sleep(0.2)
b.sendall("y b dice ñandú\n".encode()); time.sleep(0.2)
print("a recibió:", a.recv(4096).decode().splitlines())
print("b recibió:", b.recv(4096).decode().splitlines())
b.close(); time.sleep(0.2)
a.sendall(b"salir\n")
