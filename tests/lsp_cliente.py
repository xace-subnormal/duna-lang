#!/usr/bin/env python3
"""Prueba dunac lsp: diagnósticos al abrir y al cambiar, formato, cierre ordenado."""
import json
import subprocess
import sys

dunac = sys.argv[1]
p = subprocess.Popen([dunac, "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)


def send(msg):
    b = json.dumps(msg).encode()
    p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(b) + b)
    p.stdin.flush()


def recv():
    n = 0
    while True:
        line = p.stdout.readline().decode().strip()
        if not line:
            break
        if line.startswith("Content-Length:"):
            n = int(line.split(":")[1])
    return json.loads(p.stdout.read(n))


def check(cond, what):
    if not cond:
        print("FALLA:", what)
        p.kill()
        sys.exit(1)


uri = "file:///tmp/pr%C3%BAeba.duna"
send({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
r = recv()
check(r["id"] == 1 and r["result"]["capabilities"]["textDocumentSync"] == 1, "initialize")
send({"jsonrpc": "2.0", "method": "initialized", "params": {}})

malo = 'fn f(x: int) int = x + "ñ"\nfn g() int = ( 1 +\ninit {\n    print(f(1), noexiste)\n}\n'
send({"jsonrpc": "2.0", "method": "textDocument/didOpen",
      "params": {"textDocument": {"uri": uri, "languageId": "duna", "version": 1, "text": malo}}})
r = recv()
check(r["method"] == "textDocument/publishDiagnostics" and r["params"]["uri"] == uri, "publishDiagnostics")
d = r["params"]["diagnostics"]
check(len(d) >= 1 and all(x["severity"] == 1 for x in d), "errores al abrir: %s" % d)
check(d[0]["range"]["start"] == {"line": 2, "character": 0} and "init" in d[0]["message"], "el paréntesis abierto sigue hasta init (línea 3): %s" % d[0])

bueno = 'fn f(x: int) int = x + 1\ninit {\nprint(f(1))   \n}\n'
send({"jsonrpc": "2.0", "method": "textDocument/didChange",
      "params": {"textDocument": {"uri": uri, "version": 2}, "contentChanges": [{"text": bueno}]}})
r = recv()
check(r["params"]["diagnostics"] == [], "sin errores después del cambio: %s" % r)

semantico = 'init {\n    print(nada)\n}\n'
send({"jsonrpc": "2.0", "method": "textDocument/didChange",
      "params": {"textDocument": {"uri": uri, "version": 3}, "contentChanges": [{"text": semantico}]}})
d = recv()["params"]["diagnostics"]
check(len(d) == 1 and d[0]["range"]["start"] == {"line": 1, "character": 10}
      and d[0]["range"]["end"]["character"] == 14 and "nada" in d[0]["message"], "error de sema: %s" % d)

send({"jsonrpc": "2.0", "method": "textDocument/didChange",
      "params": {"textDocument": {"uri": uri, "version": 4}, "contentChanges": [{"text": bueno}]}})
recv()
send({"jsonrpc": "2.0", "id": 2, "method": "textDocument/formatting",
      "params": {"textDocument": {"uri": uri}, "options": {"tabSize": 4, "insertSpaces": True}}})
r = recv()
check(r["id"] == 2 and r["result"][0]["newText"] == 'fn f(x: int) int = x + 1\ninit {\n    print(f(1))\n}\n', "formato: %s" % r)

send({"jsonrpc": "2.0", "id": 3, "method": "textDocument/hover", "params": {}})
r = recv()
check(r["id"] == 3 and r["error"]["code"] == -32601, "método desconocido")

send({"jsonrpc": "2.0", "id": 4, "method": "shutdown"})
check(recv()["id"] == 4, "shutdown")
send({"jsonrpc": "2.0", "method": "exit"})
check(p.wait(timeout=5) == 0, "exit")
print("lsp ok")
