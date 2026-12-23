// El resaltado de Duna para CodeMirror: las mismas palabras que editors/vim.
import { StreamLanguage } from "@codemirror/language";

const palabras = (s) => new Set(s.split(/\s+/).filter(Boolean));

const declaraciones = palabras("type arena data fn const extern process init use");
const claves = palabras("on read write update background load unload start stop let var unsafe with match try private as if else");
const operadores = palabras("and or not");
const booleanos = palabras("true false");
const tipos = palabras("int float bool string i32 u8 f32 i64 f64 soa");
const disparadores = palabras("changed each when tick after");
export const funciones = palabras(`print exit len abs sqrt min max range zip map filter sum count fold error str
  contains starts_with ends_with split join trim upper lower replace find program_path keys values remove
  listen send broadcast ptr as_slice is_null sin cos tan atan2 floor window capture_mouse fullscreen frame_size
  read_file read_bytes write_file write_bytes append_file file_exists list_dir make_dir play_sound stop_sounds load_sound rumble listen_public connect disconnect
  band bor bxor bnot shl shr ushr
  bytes from_bytes code char
  exp log log10 round ceil pow hypot sort sort_by sort_desc unique group_by min_by max_by sum_by
  chars lines parse_int fixed bytes from_bytes code char
  assert
  chunks`);
export const sistema = palabras(`Time Args Line InputEnd Key Message Connections
  Screen Frame Keys Mouse Gpu Drawing Touches Now Env Pads Sounds Mixer Playing Passes Window KeyNames`);
export const todas = [...declaraciones, ...claves, ...operadores, ...booleanos, ...tipos, ...disparadores];

// Estado: dentro de un texto "..." (con cuántas llaves de interpolación abiertas) o
// de un texto crudo `...` (que puede ocupar varias líneas), y cuántos {, ( y [
// siguen abiertos (para la sangría).
function token(stream, st) {
    if (st.crudo) {
        if (stream.skipTo("`")) {
            stream.next();
            st.crudo = false;
        } else stream.skipToEnd();
        return "string";
    }
    if (st.texto && st.llaves === 0) {
        while (!stream.eol()) {
            const c = stream.next();
            if (c === "\\") stream.next();
            else if (c === "{" && stream.peek() === "{") stream.next();
            else if (c === "{") {
                st.llaves = 1;
                return "string";
            } else if (c === '"') {
                st.texto = false;
                return "string";
            }
        }
        return "string";
    }
    if (stream.eatSpace()) return null;
    if (stream.match("//")) {
        stream.skipToEnd();
        return "comment";
    }
    const c = stream.peek();
    if (c === '"') {
        stream.next();
        st.texto = true;
        st.llaves = 0;
        return token(stream, st);
    }
    if (c === "`") {
        stream.next();
        st.crudo = true;
        return token(stream, st);
    }
    if (st.texto && c === "}") {     // cierra una interpolación: sigue el texto
        stream.next();
        if (--st.llaves === 0) return "string";
        return "brace";
    }
    if (st.texto && c === "{") st.llaves++;
    if (!st.texto && "{([".includes(c)) st.prof++;
    if (!st.texto && "})]".includes(c)) st.prof = Math.max(0, st.prof - 1);
    if (stream.match(/^0[xX][0-9a-fA-F_]+|^0[bB][01_]+/)) return "number";
    if (stream.match(/^\d[0-9_]*(\.\d[0-9_]*)?([eE][+-]?\d+)?(ms|s)?/)) return "number";
    if (stream.match(/^(\|>|=>|!)/)) return "operator";
    if (stream.match(/^[A-Za-z_][A-Za-z0-9_]*/)) {
        const w = stream.current();
        if (declaraciones.has(w)) return "keyword";
        if (claves.has(w) || operadores.has(w)) return "keyword";
        if (booleanos.has(w)) return "bool";
        if (tipos.has(w)) return "typeName";
        if (disparadores.has(w) || funciones.has(w)) return "function";
        if (sistema.has(w)) return "atom";
        if (/^[A-Z]/.test(w)) return "typeName";
        return "variableName";
    }
    stream.next();
    return null;
}

export const duna = StreamLanguage.define({
    name: "duna",
    startState: () => ({ texto: false, llaves: 0, crudo: false, prof: 0 }),
    copyState: (s) => ({ ...s }),
    token,
    // Cada llave, corchete o paréntesis abierto es un nivel de sangría.
    indent: (st, despues, cx) => (st.crudo ? null : Math.max(0, st.prof - (/^\s*[})\]]/.test(despues) ? 1 : 0)) * cx.unit),
    languageData: {
        commentTokens: { line: "//" },
        closeBrackets: { brackets: ["(", "[", "{", '"', "`"] },
        indentOnInput: /^\s*[}\]]$/,
    },
});
