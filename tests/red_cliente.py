import socket, sys, time
a = socket.create_connection(("127.0.0.1", 47123)); time.sleep(0.2)
b = socket.create_connection(("127.0.0.1", 47123)); time.sleep(0.2)
a.sendall("hola desde a\n".encode()); time.sleep(0.2)
b.sendall("y b dice ñandú\n".encode()); time.sleep(0.2)
print("a recibió:", a.recv(4096).decode().splitlines())
print("b recibió:", b.recv(4096).decode().splitlines())
b.close(); time.sleep(0.2)
a.sendall(b"salir\n")
