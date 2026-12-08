# Servidor de prueba para tests/http_cliente.duna: rutas con Content-Length,
# chunked, redirecciones, fin por cierre, eco de POST y de cabeceras. Atiende hasta
# que le piden /fin. Con un certificado (argumentos: puerto cert clave), en https.
# Con el puerto 0, elige uno libre y lo anuncia: "listo <puerto>".
import http.server, socketserver, ssl, sys

class Manejador(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def responder(self, estado, cuerpo, cabeceras=()):
        self.send_response(estado)
        for k, v in cabeceras:
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(cuerpo)))
        self.end_headers()
        self.wfile.write(cuerpo)

    def do_GET(self):
        p = self.path
        if p == "/texto":
            self.responder(200, "hola ñ".encode(), [("Content-Type", "text/plain; charset=utf-8"),
                                                    ("Set-Cookie", "a=1"), ("Set-Cookie", "b=2")])
        elif p == "/trozos":
            self.send_response(200)
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            for t in [b"uno ", b"dos ", b"tres" * 1000]:
                self.wfile.write(b"%x\r\n%s\r\n" % (len(t), t))
            self.wfile.write(b"0\r\nX-Final: si\r\n\r\n")
        elif p == "/redir":
            self.responder(302, b"", [("Location", "/texto")])
        elif p == "/redir/relativa":
            self.responder(301, b"", [("Location", "../texto")])
        elif p == "/bucle":
            self.responder(302, b"", [("Location", "/bucle")])
        elif p == "/cierre":
            self.send_response(200)
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(b"hasta el cierre")
            self.close_connection = True
        elif p == "/cabeceras":
            ks = sorted(k.lower() + "=" + v for k, v in self.headers.items() if k.lower() not in ("host",))
            self.responder(200, "\n".join(ks).encode())
        elif p == "/fin":
            self.responder(200, b"fin")
            self.server.terminar = True
        elif p.startswith("/consulta"):
            self.responder(200, p.encode())
        else:
            self.responder(404, b"no existe")

    def do_HEAD(self):
        self.send_response(200)
        self.send_header("Content-Length", "1234")
        self.end_headers()

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        cuerpo = self.rfile.read(n)
        tipo = self.headers.get("Content-Type", "")
        if self.path == "/ver":
            self.responder(303, b"", [("Location", "/texto")])
        else:
            self.responder(201, b"recibi " + tipo.encode() + b": " + cuerpo)

    do_PUT = do_POST

class Servidor(socketserver.ThreadingMixIn, http.server.HTTPServer):
    allow_reuse_address = True
    daemon_threads = True
    terminar = False

puerto = int(sys.argv[1]) if len(sys.argv) > 1 else 0  # 0: uno libre
s = Servidor(("127.0.0.1", puerto), Manejador)
if len(sys.argv) > 3:
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(sys.argv[2], sys.argv[3])
    s.socket = ctx.wrap_socket(s.socket, server_side=True)
s.timeout = 30
print("listo", s.server_address[1], flush=True)
while not s.terminar:
    s.handle_request()
