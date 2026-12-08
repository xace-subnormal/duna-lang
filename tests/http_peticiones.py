# Cliente de prueba para tests/http_servidor.duna (urllib, http.client y sockets).
import http.client, socket, sys, time, urllib.request

HTTP = int(sys.argv[1]) if len(sys.argv) > 1 else 47133
LINEAS = int(sys.argv[2]) if len(sys.argv) > 2 else 47134
B = "http://127.0.0.1:%d" % HTTP
for i in range(50):  # espera a que el servidor abra el puerto
    try:
        socket.create_connection(("127.0.0.1", HTTP)).close()
        break
    except OSError:
        time.sleep(0.1)

def get(ruta, **kw):
    r = urllib.request.urlopen(urllib.request.Request(B + ruta, **kw))
    return r.status, r.read().decode()

print(get("/hola%20mundo?a=1&b=%C3%B1"))
print(get("/eco", data="cuerpo ñ".encode(), headers={"X-Prueba": "si"}))
r = urllib.request.urlopen(B + "/json")
print(r.status, r.headers["Content-Type"], r.headers["x-a"], r.headers["Content-Length"], r.read().decode())
print(get("/tarde"))
print(get("/dos"))

# keep-alive: varias peticiones por la misma conexión
c = http.client.HTTPConnection("127.0.0.1", HTTP)
for ruta in ["/uno", "/dos-veces", "/tres"]:
    c.request("GET", ruta)
    r = c.getresponse()
    print("misma conexión", r.status, r.read().decode())
c.request("HEAD", "/cabeza")
r = c.getresponse()
print("HEAD", r.status, r.headers["Content-Length"], repr(r.read()))
# cuerpo chunked
c.request("POST", "/trozos", body=iter([b"abc", b"defg"]), headers={"Transfer-Encoding": "chunked"}, encode_chunked=True)
r = c.getresponse()
print("chunked", r.status, r.read().decode())
c.close()

def crudo(datos, esperar=1.0):
    s = socket.create_connection(("127.0.0.1", HTTP))
    s.sendall(datos)
    s.settimeout(esperar)
    t = b""
    try:
        while True:
            k = s.recv(65536)
            if not k:
                break
            t += k
    except socket.timeout:
        pass
    s.close()
    lineas = [l for l in t.decode().split("\r\n") if not l.lower().startswith("date:")]
    return "|".join(lineas)

# dos peticiones seguidas en un solo envío (la segunda cierra)
print(crudo(b"GET /p1 HTTP/1.1\r\nHost: x\r\n\r\nGET /p2 HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n"))
# Expect: 100-continue
s = socket.create_connection(("127.0.0.1", HTTP))
s.sendall(b"POST /continuar HTTP/1.1\r\nHost: x\r\nContent-Length: 5\r\nExpect: 100-continue\r\n\r\n")
print(s.recv(100).decode().strip())
s.sendall(b"hola!")
print(s.recv(1000).decode().split("\r\n")[0])
s.close()
# mal formado y demasiado grande
print(crudo(b"ESTO NO ES HTTP\r\n\r\n"))
print(crudo(b"POST /grande HTTP/1.1\r\nContent-Length: 99999999999\r\n\r\n"))
# el otro puerto (listen) sigue funcionando junto al HTTP
s = socket.create_connection(("127.0.0.1", LINEAS))
s.sendall("por tcp\n".encode())
time.sleep(0.3)
s.close()
print(get("/fin"))
