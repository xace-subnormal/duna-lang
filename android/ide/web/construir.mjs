// Empaqueta el editor en un solo archivo (sin internet en el teléfono):
//   node construir.mjs <carpeta de node_modules> <salida/editor.js>
// android/apk-ide.sh lo llama con las dependencias instaladas en build/.
import { createRequire } from "node:module";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const [modulos, salida] = process.argv.slice(2);
const { build } = createRequire(resolve(modulos) + "/")("esbuild");
await build({
    entryPoints: [resolve(dirname(fileURLToPath(import.meta.url)), "src/editor.js")],
    bundle: true,
    minify: true,
    format: "iife",
    target: "chrome90",
    nodePaths: [modulos],
    outfile: salida,
    logLevel: "warning",
});
