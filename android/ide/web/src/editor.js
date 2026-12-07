// El IDE de Duna: CodeMirror y la interfaz (proyectos, pestañas, símbolos, correr).
//
// Los archivos los guarda la app (Java) y se piden por window.Duna, el puente que
// pone Editor.java: proyectos(), archivos(p), leer(p, f), escribir(p, f, texto),
// principal(p), elegirPrincipal(p, f), crearProyecto(n), crearArchivo(p, f),
// renombrar(p, f, nuevo), borrar(p, f), borrarProyecto(p), carpetas(p),
// crearCarpeta(p, c), borrarCarpeta(p, c), ejemplos(),
// copiarEjemplo(n), correr(p, optimizar), compartir(p), idioma(), revisar(p, id),
// tutorial(), leerTutorial(capitulo), probar(archivo, codigo), licencias(),
// dependencias(p) y paquetes(p, acción, arg) (la respuesta llega a recibirPaquetes).
// Las listas llegan como JSON. revisar le pide al ejecutor los errores del proyecto,
// que vuelven a window.recibirErrores(id, lista).

import { EditorState, Compartment } from "@codemirror/state";
import {
    EditorView, keymap, lineNumbers, highlightActiveLine, highlightActiveLineGutter, drawSelection,
    highlightSpecialChars,
} from "@codemirror/view";
import { defaultKeymap, history, historyKeymap, indentWithTab, undo, redo } from "@codemirror/commands";
import {
    indentUnit, bracketMatching, indentOnInput, syntaxHighlighting, HighlightStyle,
} from "@codemirror/language";
import { closeBrackets, closeBracketsKeymap, autocompletion, completeFromList } from "@codemirror/autocomplete";
import { searchKeymap, openSearchPanel } from "@codemirror/search";
import { setDiagnostics, lintGutter } from "@codemirror/lint";
import { tags as t } from "@lezer/highlight";
import { duna, funciones, sistema, todas } from "./duna.js";
import { iniciarTutorial, abrirTutorial, cerrarTutorial, tutorialAbierto, mostrarTexto } from "./tutorial.js";

const D = window.Duna;
const es = D.idioma() !== "en";
const tr = (a, b) => (es ? a : b);
const $ = (id) => document.getElementById(id);
const json = (s) => JSON.parse(s);

// ------------------------------------------------------------------ colores

const resaltado = HighlightStyle.define([
    { tag: t.keyword, color: "#c792ea" },
    { tag: t.typeName, color: "#ffcb6b" },
    { tag: t.function(t.variableName), color: "#82aaff" },
    { tag: t.atom, color: "#f78c6c" },
    { tag: t.bool, color: "#f78c6c" },
    { tag: t.number, color: "#f78c6c" },
    { tag: t.string, color: "#c3e88d" },
    { tag: t.comment, color: "#697098", fontStyle: "italic" },
    { tag: t.operator, color: "#89ddff" },
    { tag: t.brace, color: "#89ddff" },
]);

const tema = EditorView.theme({
    "&": { color: "#e6e6dc", backgroundColor: "#12121a", height: "100%" },
    ".cm-content": { caretColor: "#ffcc00", fontFamily: "monospace" },
    ".cm-cursor": { borderLeftColor: "#ffcc00", borderLeftWidth: "2px" },
    ".cm-gutters": { backgroundColor: "#12121a", color: "#4b4f6b", border: "none" },
    ".cm-activeLine": { backgroundColor: "#1c1c28" },
    ".cm-activeLineGutter": { backgroundColor: "#1c1c28" },
    "&.cm-focused .cm-selectionBackground, ::selection": { backgroundColor: "#33406a" },
    ".cm-selectionBackground": { backgroundColor: "#2a3355" },
    ".cm-matchingBracket": { backgroundColor: "#3a3a55", outline: "none" },
    ".cm-tooltip": { backgroundColor: "#1e1e2a", border: "1px solid #333" },
    ".cm-panels": { backgroundColor: "#1e1e2a", color: "#ddd" },
    ".cm-lintRange-error": { backgroundImage: "none", textDecoration: "underline wavy #ff5370", textUnderlineOffset: "3px" },
    ".cm-lintRange-warning": { backgroundImage: "none", textDecoration: "underline wavy #ffcb6b", textUnderlineOffset: "3px" },
}, { dark: true });

const completar = completeFromList([
    ...todas.map((label) => ({ label, type: "keyword" })),
    ...[...funciones].map((label) => ({ label, type: "function" })),
    ...[...sistema].map((label) => ({ label, type: "constant" })),
]);

// ------------------------------------------------------------------ el editor

let proyecto = null;   // el abierto
let archivo = null;    // el archivo abierto dentro del proyecto
let guardarLuego = null;
const letra = new Compartment();

function guardar() {
    if (guardarLuego) clearTimeout(guardarLuego);
    guardarLuego = null;
    if (proyecto && archivo) D.escribir(proyecto, archivo, vista.state.doc.toString());
}

const vista = new EditorView({
    parent: $("editor"),
    state: EditorState.create({ doc: "", extensions: extensiones() }),
});

function extensiones() {
    return [
        lineNumbers(),
        highlightActiveLine(),
        highlightActiveLineGutter(),
        highlightSpecialChars(),
        drawSelection(),
        history(),
        bracketMatching(),
        closeBrackets(),
        indentOnInput(),
        indentUnit.of("    "),
        duna,
        syntaxHighlighting(resaltado),
        autocompletion({ override: [completar], activateOnTyping: true }),
        tema,
        letra.of(EditorView.theme({ ".cm-content, .cm-gutters": { fontSize: tamLetra() + "px" } })),
        EditorView.lineWrapping,
        lintGutter(),
        keymap.of([...closeBracketsKeymap, ...defaultKeymap, ...historyKeymap, ...searchKeymap, indentWithTab]),
        EditorView.updateListener.of((u) => {
            if (u.selectionSet || u.docChanged) pintarAviso();
            if (!u.docChanged) return;
            if (guardarLuego) clearTimeout(guardarLuego);
            guardarLuego = setTimeout(() => { guardar(); revisarAhora(); }, 800);
        }),
    ];
}

function tamLetra() { return Number(localStorage.getItem("letra") || 15); }

function cambiarLetra(d) {
    const n = Math.min(28, Math.max(10, tamLetra() + d));
    localStorage.setItem("letra", n);
    vista.dispatch({ effects: letra.reconfigure(EditorView.theme({ ".cm-content, .cm-gutters": { fontSize: n + "px" } })) });
}

// Lo que se puede abrir como texto. Lo demás (imágenes, sonidos...) se ve en el
// explorador pero no se abre: guardarlo como texto lo arruinaría.
const TEXTO = /\.(duna|txt|md|json|csv|tsv|glsl|vert|frag|ini|toml|cfg|xml|html|css|js)$/i;
function esTexto(f) { const b = f.slice(f.lastIndexOf("/") + 1); return TEXTO.test(b) || !b.includes("."); }
// Los de vendor/ (los paquetes) no van en las pestañas: se ven en el explorador.
const textos = () => json(D.archivos(proyecto)).filter((f) => esTexto(f) && !f.startsWith("vendor/"));

function abrirArchivo(f, linea) {
    if (f && !esTexto(f)) return alert(tr(`${f} no es un archivo de texto: no se puede editar aquí.`, `${f} is not a text file: it cannot be edited here.`));
    guardar();
    archivo = f;
    vista.setState(EditorState.create({ doc: D.leer(proyecto, f), extensions: extensiones() }));
    localStorage.setItem("archivo:" + proyecto, f);
    pintarPestanas();
    marcarErrores();
    if (linea !== undefined) irA(linea);
}

function irA(linea, col = 0) {
    const doc = vista.state.doc;
    const l = doc.line(Math.min(Math.max(1, linea + 1), doc.lines));
    vista.dispatch({ selection: { anchor: Math.min(l.from + col, l.to) }, scrollIntoView: true });
    vista.focus();
}

// ------------------------------------------------------------------ errores

// Los errores y avisos del proyecto, según la última revisión del ejecutor. Cada uno:
// { file, line, start, end, severity (1 error, 2 aviso), message }.
let errores = [];
let pedido = 0;      // id de la última revisión pedida
let revisando = false;
let conRevisor = false;

// "a/../b/c.duna" → "b/c.duna", para comparar con los archivos del proyecto.
function normal(ruta) {
    const partes = [];
    for (const p of ruta.split("/")) {
        if (p === "..") partes.pop();
        else if (p !== "." && p !== "") partes.push(p);
    }
    return partes.join("/");
}

function revisarAhora() {
    if (!proyecto) return;
    revisando = D.revisar(proyecto, ++pedido);
    conRevisor = conRevisor || revisando;
    pintarEstado();
}

window.revisarAhora = revisarAhora;
window.recibirErrores = (id, lista) => {
    if (id !== pedido) return;   // llegó tarde: hay una revisión más nueva en camino
    revisando = false;
    errores = lista.map((e) => ({ ...e, file: normal(e.file) }));
    marcarErrores();
    pintarEstado();
    pintarPestanas();
    if ($("explorador").classList.contains("abierto")) pintarExplorador();
};

function marcarErrores() {
    const doc = vista.state.doc;
    const ds = [];
    for (const e of errores) {
        if (e.file !== archivo || e.line >= doc.lines) continue;
        const l = doc.line(e.line + 1);
        const from = Math.min(l.from + e.start, l.to);
        ds.push({ from, to: Math.max(from, Math.min(l.from + e.end, l.to)), severity: e.severity === 1 ? "error" : "warning", message: e.message });
    }
    vista.dispatch(setDiagnostics(vista.state, ds));
    pintarAviso();
}

function cuenta(f) {
    const es = errores.filter((e) => e.file === f);
    return { errores: es.filter((e) => e.severity === 1).length, avisos: es.filter((e) => e.severity !== 1).length };
}

// Arriba: ✓, o cuántos errores hay en el proyecto; tocarlo los lista.
function pintarEstado() {
    const b = $("estado");
    const n = errores.filter((e) => e.severity === 1).length;
    const a = errores.length - n;
    b.className = n ? "mal" : a ? "aviso" : "bien";
    b.textContent = revisando && !errores.length ? "…" : n ? `✗ ${n}` : a ? `⚠ ${a}` : "✓";
    b.hidden = !conRevisor;   // sin ejecutor no hay con qué revisar
}

function listarErrores() {
    if (!errores.length) return alert(revisando ? tr("Revisando…", "Checking…") : tr("Sin errores.", "No errors."));
    menu(errores.map((e) => [`${e.severity === 1 ? "✗" : "⚠"} ${e.file}:${e.line + 1}  ${e.message.split("\n")[0]}`, () => {
        if (e.file === archivo) irA(e.line, e.start);
        else if (textos().includes(e.file)) abrirArchivo(e.file, e.line);
        else alert(`${e.file}:${e.line + 1}\n${e.message}`);
    }]));
}

// Abajo, sobre los símbolos: el mensaje del error de la línea del cursor (en un
// teléfono no hay ratón para ver el globo del error).
function pintarAviso() {
    const caja = $("aviso");
    if (!archivo) return (caja.hidden = true);
    const linea = vista.state.doc.lineAt(vista.state.selection.main.head).number - 1;
    const e = errores.find((x) => x.file === archivo && x.line === linea);
    caja.hidden = !e;
    if (e) {
        caja.className = e.severity === 1 ? "mal" : "aviso";
        caja.textContent = e.message;
    }
}

function abrirProyecto(p) {
    guardar();
    archivo = null;   // el archivo abierto es del proyecto anterior: no guardarlo en este
    proyecto = p;
    localStorage.setItem("proyecto", p);
    const fs = textos();
    const ultimo = localStorage.getItem("archivo:" + p);
    $("titulo").textContent = p;
    errores = [];
    cerrarPanel();
    abrirArchivo(fs.includes(ultimo) ? ultimo : D.principal(p) || fs[0]);
    revisarAhora();
}

// ------------------------------------------------------------------ pestañas

function pintarPestanas() {
    const cont = $("pestanas");
    cont.innerHTML = "";
    const principal = D.principal(proyecto);
    const fs = textos();
    const carpeta = document.createElement("button");
    carpeta.className = "pestana carpeta";
    carpeta.textContent = "📁";
    carpeta.title = tr("Archivos del proyecto", "Project files");
    carpeta.onclick = abrirExplorador;
    cont.appendChild(carpeta);
    // Solo el nombre del archivo; la carpeta, si hay otro con el mismo nombre.
    const base = (f) => f.slice(f.lastIndexOf("/") + 1);
    const nombre = (f) => (fs.filter((g) => base(g) === base(f)).length > 1 ? f : base(f));
    for (const f of fs) {
        const b = document.createElement("button");
        b.className = "pestana" + (f === archivo ? " activa" : "");
        const c = cuenta(f);
        b.textContent = (f === principal ? "★ " : "") + nombre(f) + (c.errores ? ` ✗${c.errores}` : c.avisos ? ` ⚠${c.avisos}` : "");
        if (f.includes("/")) b.title = f;
        if (c.errores) b.classList.add("con-error");
        b.onclick = () => (f === archivo ? menuArchivo(f) : abrirArchivo(f));
        cont.appendChild(b);
        if (f === archivo) setTimeout(() => b.scrollIntoView({ inline: "nearest" }), 0);
    }
    const mas = document.createElement("button");
    mas.className = "pestana mas";
    mas.textContent = "+";
    mas.onclick = nuevoArchivo;
    cont.appendChild(mas);
}

// carpeta: dónde crearlo ("" es la raíz del proyecto).
function nuevoArchivo(carpeta = "") {
    const pre = carpeta ? carpeta + "/" : "";
    let n = prompt(carpeta ? tr(`Archivo nuevo en ${carpeta}/:`, `New file in ${carpeta}/:`)
        : tr("Nombre del archivo nuevo (puede llevar carpeta: luz/sombras.duna):", "New file name (may include a folder: light/shadows.duna):"), "modulo.duna");
    if (!n) return;
    n = pre + n.trim();
    if (!n.slice(n.lastIndexOf("/") + 1).includes(".")) n += ".duna";
    const e = D.crearArchivo(proyecto, n);
    if (e) return alert(e);
    if (carpeta) abrirCarpeta(carpeta);
    cerrarExplorador();
    abrirArchivo(n);
}

function nuevaCarpeta(dentro = "") {
    const n = prompt(dentro ? tr(`Carpeta nueva en ${dentro}/:`, `New folder in ${dentro}/:`) : tr("Nombre de la carpeta nueva:", "New folder name:"), tr("niveles", "levels"));
    if (!n) return;
    const c = (dentro ? dentro + "/" : "") + n.trim().replace(/\/+$/, "");
    const e = D.crearCarpeta(proyecto, c);
    if (e) return alert(e);
    if (dentro) abrirCarpeta(dentro);
    abrirCarpeta(c);
    pintarExplorador();
}

// Un archivo o una carpeta: otro nombre, o con otra ruta para moverlo.
function renombrar(f) {
    const n = prompt(tr("Nuevo nombre (con la ruta, para moverlo de carpeta):", "New name (with the path, to move it):"), f);
    if (!n || n.trim() === f) return;
    const nuevo = n.trim().replace(/\/+$/, "");
    guardar();
    const e = D.renombrar(proyecto, f, nuevo);
    if (e) return alert(e);
    if (archivo === f) archivo = nuevo;
    else if (archivo && archivo.startsWith(f + "/")) archivo = nuevo + archivo.slice(f.length);
    if (archivo) localStorage.setItem("archivo:" + proyecto, archivo);
    const cs = carpetasAbiertas();
    for (const c of [...cs]) if (c === f || c.startsWith(f + "/")) { cs.delete(c); cs.add(nuevo + c.slice(f.length)); }
    guardarCarpetas(cs);
    pintarPestanas();
    pintarExplorador();
    revisarAhora();
}

function borrarArchivo(f) {
    if (!confirm(tr(`¿Borrar ${f}?`, `Delete ${f}?`))) return;
    if (f === archivo) {
        if (guardarLuego) clearTimeout(guardarLuego);
        guardarLuego = null;
    }
    const e = D.borrar(proyecto, f);
    if (e) return alert(e);
    if (f === archivo) { archivo = null; abrirProyecto(proyecto); }
    else { pintarPestanas(); revisarAhora(); }
    pintarExplorador();
}

function borrarCarpeta(c) {
    if (!confirm(tr(`¿Borrar la carpeta ${c}/ y todo lo que tiene?`, `Delete folder ${c}/ and everything in it?`))) return;
    const dentro = archivo && archivo.startsWith(c + "/");
    if (dentro) {
        if (guardarLuego) clearTimeout(guardarLuego);
        guardarLuego = null;
    }
    const e = D.borrarCarpeta(proyecto, c);
    if (e) return alert(e);
    if (dentro) { archivo = null; abrirProyecto(proyecto); }
    else { pintarPestanas(); revisarAhora(); }
    pintarExplorador();
}

function elegirPrincipal(f) { D.elegirPrincipal(proyecto, f); pintarPestanas(); pintarExplorador(); revisarAhora(); }

function menuArchivo(f) {
    menu([
        [tr("Correr desde este archivo (★)", "Run from this file (★)"), () => elegirPrincipal(f)],
        [tr("Renombrar o mover", "Rename or move"), () => renombrar(f)],
        [tr("Borrar", "Delete"), () => borrarArchivo(f)],
        [tr("Ver los archivos del proyecto", "Show the project files"), abrirExplorador],
        [tr("Buscar y reemplazar", "Find and replace"), () => openSearchPanel(vista)],
        [tr("Letra más grande", "Bigger text"), () => cambiarLetra(2)],
        [tr("Letra más chica", "Smaller text"), () => cambiarLetra(-2)],
    ]);
}

// ------------------------------------------------------------------ explorador

// Las carpetas abiertas en el árbol, por proyecto.
function carpetasAbiertas() { return new Set(json(localStorage.getItem("carpetas:" + proyecto) || "[]")); }
function guardarCarpetas(cs) { localStorage.setItem("carpetas:" + proyecto, JSON.stringify([...cs])); }
function abrirCarpeta(c) { const cs = carpetasAbiertas(); cs.add(c); guardarCarpetas(cs); }

function abrirExplorador() {
    guardar();
    pintarExplorador();
    $("explorador").classList.add("abierto");
}

function cerrarExplorador() { $("explorador").classList.remove("abierto"); }

function pintarExplorador() {
    if (!proyecto) return;
    $("titulo-explorador").textContent = proyecto;
    const fs = json(D.archivos(proyecto)), cs = json(D.carpetas(proyecto));
    const principal = D.principal(proyecto);
    const abiertas = carpetasAbiertas();
    const caja = $("arbol");
    caja.innerHTML = "";
    const base = (x) => x.slice(x.lastIndexOf("/") + 1);
    const directos = (lista, c) => {
        const pre = c ? c + "/" : "";
        return lista.filter((x) => x.startsWith(pre) && !x.slice(pre.length).includes("/"));
    };
    const fila = (nivel, icono, texto, clase, alTocar, alMenu) => {
        const f = document.createElement("div");
        f.className = "fila";
        const b = document.createElement("button");
        b.className = "nodo " + clase;
        b.style.paddingLeft = 12 + nivel * 18 + "px";
        const i = document.createElement("span");
        i.className = "icono";
        i.textContent = icono;
        b.append(i, document.createTextNode(texto));
        b.onclick = alTocar;
        const m = document.createElement("button");
        m.className = "mas-opciones";
        m.textContent = "⋯";
        m.onclick = alMenu;
        f.append(b, m);
        caja.appendChild(f);
    };
    const pintar = (c, nivel) => {
        for (const s of directos(cs, c)) {
            const abierta = abiertas.has(s);
            const n = errores.filter((e) => e.severity === 1 && e.file.startsWith(s + "/")).length;
            fila(nivel, abierta ? "▾" : "▸", base(s) + "/" + (n ? `  ✗${n}` : ""), "carpeta" + (n ? " con-error" : ""), () => {
                const a = carpetasAbiertas();
                if (a.has(s)) a.delete(s); else a.add(s);
                guardarCarpetas(a);
                pintarExplorador();
            }, () => menuCarpeta(s));
            if (abierta) pintar(s, nivel + 1);
        }
        for (const f of directos(fs, c)) {
            const k = cuenta(f);
            const clase = (f === archivo ? "activo " : "") + (esTexto(f) ? "" : "otro ") + (k.errores ? "con-error" : "");
            fila(nivel, f === principal ? "★" : esTexto(f) ? "·" : "◦", base(f) + (k.errores ? `  ✗${k.errores}` : k.avisos ? `  ⚠${k.avisos}` : ""), clase,
                () => { if (!esTexto(f)) return abrirArchivo(f); cerrarExplorador(); if (f !== archivo) abrirArchivo(f); }, () => menuNodo(f));
        }
    };
    pintar("", 0);
}

function menuNodo(f) {
    const ops = [];
    if (esTexto(f)) ops.push([tr("Abrir", "Open"), () => { cerrarExplorador(); abrirArchivo(f); }]);
    if (f.endsWith(".duna")) ops.push([tr("Correr desde este archivo (★)", "Run from this file (★)"), () => elegirPrincipal(f)]);
    ops.push([tr("Renombrar o mover", "Rename or move"), () => renombrar(f)], [tr("Borrar", "Delete"), () => borrarArchivo(f)]);
    menu(ops);
}

function menuCarpeta(c) {
    menu([
        [tr("Archivo nuevo aquí", "New file here"), () => nuevoArchivo(c)],
        [tr("Carpeta nueva aquí", "New folder here"), () => nuevaCarpeta(c)],
        [tr("Renombrar o mover", "Rename or move"), () => renombrar(c)],
        [tr("Borrar con todo lo que tiene", "Delete with everything in it"), () => borrarCarpeta(c)],
    ]);
}

// ------------------------------------------------------------------ menús y panel

function menu(opciones) {
    const fondo = $("fondo-menu");
    const caja = $("menu");
    caja.innerHTML = "";
    for (const [texto, accion] of opciones) {
        const b = document.createElement("button");
        b.textContent = texto;
        // La acción, después de que el menú se esconda: un confirm() o prompt() se abre
        // antes de que la pantalla se vuelva a dibujar, y dejaba el menú detrás.
        b.onclick = () => { fondo.hidden = true; setTimeout(accion, 30); };
        caja.appendChild(b);
    }
    fondo.hidden = false;
    fondo.onclick = (e) => { if (e.target === fondo) fondo.hidden = true; };
}

function abrirPanel() {
    guardar();
    const lista = $("proyectos");
    lista.innerHTML = "";
    for (const p of json(D.proyectos())) {
        const fila = document.createElement("div");
        fila.className = "fila";
        const b = document.createElement("button");
        b.className = "proyecto" + (p === proyecto ? " activo" : "");
        b.textContent = p;
        b.onclick = () => abrirProyecto(p);
        const m = document.createElement("button");
        m.className = "mas-opciones";
        m.textContent = "⋯";
        m.onclick = () => menuProyecto(p);
        fila.append(b, m);
        lista.appendChild(fila);
    }
    $("panel").classList.add("abierto");
}

function cerrarPanel() { $("panel").classList.remove("abierto"); }

function menuProyecto(p) {
    menu([
        [tr("Paquetes…", "Packages…"), () => menuPaquetes(p)],
        [tr("Compartir como .zip", "Share as .zip"), () => D.compartir(p)],
        [tr("Borrar el proyecto", "Delete the project"), () => {
            if (!confirm(tr(`¿Borrar el proyecto ${p} y todos sus archivos?`, `Delete project ${p} and all its files?`))) return;
            D.borrarProyecto(p);
            if (p === proyecto) {
                proyecto = archivo = null;
                const ps = json(D.proyectos());
                if (ps.length) abrirProyecto(ps[0]);
                else nuevoProyecto();
            }
            abrirPanel();
        }],
    ]);
}

// ------------------------------------------------------------------ paquetes

// Los paquetes (use "github.com/ana/json"): Java los baja a vendor/ y escribe
// duna.toml y duna.lock, como dunac pkg. Mientras tanto, el aviso de abajo lo dice.
let paquetesDe = null;   // el proyecto cuyos paquetes se están bajando

function menuPaquetes(p) {
    const deps = json(D.dependencias(p));
    const ops = [[tr("+ Agregar un paquete…", "+ Add a package…"), () => {
        const r = prompt(tr("Ruta del paquete (y @v1.2.3 para una versión; si no, la última):",
            "Package path (and @v1.2.3 for a version; otherwise, the latest):"), "github.com/");
        if (r && r.trim() !== "github.com/") pedirPaquetes(p, "add", r.trim());
    }]];
    if (deps.length) {
        ops.push([tr("Actualizar los paquetes", "Update the packages"), () => pedirPaquetes(p, "update", "")]);
        ops.push([tr("Descargar de nuevo", "Download again"), () => pedirPaquetes(p, "sync", "")]);
        for (const d of deps) ops.push([tr(`Quitar ${d}`, `Remove ${d}`), () => {
            if (confirm(tr(`¿Quitar ${d.split(" ")[0]}?`, `Remove ${d.split(" ")[0]}?`))) pedirPaquetes(p, "remove", d.split(" ")[0]);
        }]);
    }
    menu(ops);
}

function pedirPaquetes(p, accion, arg) {
    if (paquetesDe) return alert(tr("Ya se están bajando paquetes.", "Packages are already being downloaded."));
    guardar();
    paquetesDe = p;
    const caja = $("aviso");
    caja.hidden = false;
    caja.className = "aviso";
    caja.textContent = tr("Bajando paquetes…", "Downloading packages…");
    D.paquetes(p, accion, arg);
}

window.recibirPaquetes = ([estado, texto]) => {
    const p = paquetesDe;
    paquetesDe = null;
    if (p === proyecto) {
        // duna.toml (o un archivo de vendor/) abierto: se vuelve a leer sin guardarlo.
        if (archivo === "duna.toml" || (archivo || "").startsWith("vendor/")) {
            const f = archivo;
            archivo = null;
            abrirArchivo(json(D.archivos(p)).includes(f) ? f : D.principal(p));
        }
        pintarPestanas();
        if ($("explorador").classList.contains("abierto")) pintarExplorador();
        revisarAhora();
    }
    pintarAviso();
    alert((estado === "ok" ? "" : tr("No se pudo: ", "Failed: ")) + texto);
};

function nuevoProyecto() {
    const n = prompt(tr("Nombre del proyecto nuevo:", "New project name:"), tr("mi_juego", "my_game"));
    if (!n) return;
    const e = D.crearProyecto(n.trim());
    if (e) return alert(e);
    abrirProyecto(n.trim());
}

function elegirEjemplo() {
    menu(json(D.ejemplos()).map((n) => [n, () => {
        const p = D.copiarEjemplo(n);
        if (p.startsWith("!")) return alert(p.slice(1));
        abrirProyecto(p);
    }]));
}

// ------------------------------------------------------------------ símbolos y correr

// La barra de símbolos: lo que cuesta escribir en el teclado de un teléfono.
const simbolos = ["⇥", "{", "}", "(", ")", "[", "]", "|>", "=>", ":", "=", '"', ".", ",", "<", ">", "+", "-", "*", "/", "!", "_", "↶", "↷"];

function insertar(s) {
    if (s === "↶") return undo(vista);
    if (s === "↷") return redo(vista);
    if (s === "⇥") s = "    ";
    else if (s === "|>" || s === "=>") s = " " + s + " ";
    vista.dispatch(vista.state.replaceSelection(s));
    vista.focus();
}

for (const s of simbolos) {
    const b = document.createElement("button");
    b.textContent = s;
    // mousedown sin foco: el teclado del teléfono no se cierra al tocar un símbolo
    b.addEventListener("mousedown", (e) => e.preventDefault());
    b.addEventListener("touchstart", (e) => { e.preventDefault(); insertar(s); }, { passive: false });
    b.addEventListener("click", () => insertar(s));
    $("simbolos").appendChild(b);
}

function optimizar() { return localStorage.getItem("optimizar") === "si"; }

function pintarModo() {
    $("modo").textContent = optimizar() ? tr("optimizado", "optimized") : tr("rápido", "fast");
}

$("correr").onclick = () => {
    guardar();
    const e = D.correr(proyecto, optimizar());
    if (e) alert(e);
};
$("modo").onclick = () => {
    localStorage.setItem("optimizar", optimizar() ? "no" : "si");
    pintarModo();
};
$("abrir-panel").onclick = abrirPanel;
$("estado").onclick = listarErrores;
$("titulo").onclick = abrirPanel;
$("cerrar-panel").onclick = cerrarPanel;
$("cerrar-explorador").onclick = cerrarExplorador;
$("explorador-archivo").onclick = () => nuevoArchivo();
$("explorador-carpeta").onclick = () => nuevaCarpeta();
$("nuevo-proyecto").onclick = nuevoProyecto;
$("ejemplos").onclick = elegirEjemplo;
$("abrir-tutorial").onclick = () => { cerrarPanel(); abrirTutorial(); };
$("licencias").onclick = () => { cerrarPanel(); mostrarTexto(tr("Licencias y código fuente", "Licenses and source code"), D.licencias()); };
iniciarTutorial({
    D, tr, $, resaltado, duna,
    // ▶ Probar en el tutorial: el programa va al proyecto «tutorial».
    alProbar: (nombre, codigo) => {
        const e = D.probar(nombre + ".duna", codigo);
        if (e) return alert(e);
        localStorage.setItem("archivo:tutorial", nombre + ".duna");
        abrirProyecto("tutorial");
    },
});

// El botón atrás de Android: cierra lo que esté abierto encima (Editor.java).
window.atras = () => {
    if (!$("fondo-menu").hidden) return ($("fondo-menu").hidden = true), 1;
    if (tutorialAbierto()) return cerrarTutorial(), 1;
    if ($("panel").classList.contains("abierto")) return cerrarPanel(), 1;
    if ($("explorador").classList.contains("abierto")) return cerrarExplorador(), 1;
    return 0;
};
document.addEventListener("visibilitychange", () => { if (document.hidden) guardar(); });
window.guardarAhora = guardar;   // Editor.java lo llama en onPause

// Los textos de la página, en el idioma del teléfono.
$("nuevo-proyecto").textContent = tr("+ Proyecto nuevo", "+ New project");
$("ejemplos").textContent = tr("Copiar un ejemplo…", "Copy an example…");
$("titulo-panel").textContent = tr("Proyectos", "Projects");
$("explorador-archivo").textContent = tr("+ Archivo", "+ File");
$("explorador-carpeta").textContent = tr("+ Carpeta", "+ Folder");
$("abrir-tutorial").textContent = tr("📖 Tutorial: de cero a experto", "📖 Tutorial (in Spanish)");
$("licencias").textContent = tr("Licencias y código fuente", "Licenses and source code");
$("modo").title = tr("Tocar para cambiar: rápido arranca antes, optimizado corre más rápido", "Tap to switch: fast starts sooner, optimized runs faster");
pintarModo();

// Al abrir: el último proyecto, o uno nuevo con un ejemplo si no hay ninguno.
{
    const ps = json(D.proyectos());
    const ultimo = localStorage.getItem("proyecto");
    if (ps.includes(ultimo)) abrirProyecto(ultimo);
    else if (ps.length) abrirProyecto(ps[0]);
    else {
        D.crearProyecto(tr("hola", "hello"));
        abrirProyecto(tr("hola", "hello"));
    }
}
