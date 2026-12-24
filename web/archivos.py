# Junta en archivos.json lo que el playground necesita leer: la biblioteca estándar, los
# paquetes, los ejemplos y los del tutorial. Los binarios van aparte, en datos/, y se
# descargan solo si el programa que se abre los usa (ver PROGRAMAS en web/sitio/programas.js).
import json
import pathlib
import shutil
import sys

raiz = pathlib.Path(__file__).resolve().parent.parent
sitio = pathlib.Path(sys.argv[1])
textos, binarios = {}, {}


def agregar(origen, destino):
    for p in sorted((raiz / origen).rglob("*")):
        # El bosque es demasiado exigente para una página: no se ofrece.
        if not p.is_file() or "forest" in p.relative_to(raiz).parts:
            continue
        ruta = f"{destino}/{p.relative_to(raiz / origen).as_posix()}"
        if p.suffix in (".duna", ".toml", ".lock", ".csv", ".json", ".txt"):
            textos[ruta] = p.read_text(encoding="utf-8")
        elif p.suffix in (".glb", ".qoa", ".wav", ".png"):
            n = f"{len(binarios)}{p.suffix}"
            binarios[ruta] = {"archivo": n, "bytes": p.stat().st_size}
            (sitio / "datos").mkdir(exist_ok=True)
            shutil.copyfile(p, sitio / "datos" / n)


shutil.rmtree(sitio / "datos", ignore_errors=True)
agregar("lib", "/duna/lib/duna/std")
agregar("packages", "/duna/packages")
agregar("examples", "/duna/examples")
agregar("web/programas", "/duna/web")
(sitio / "archivos.json").write_text(json.dumps({"textos": textos, "binarios": binarios}, ensure_ascii=False), encoding="utf-8")
print(f"archivos.json: {len(textos)} textos, {len(binarios)} binarios")
