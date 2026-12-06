// El IDE de Duna: CodeMirror y la interfaz (proyectos, pestañas, símbolos, correr).
//
// Los archivos los guarda la app (Java) y se piden por window.Duna, el puente que
// pone Editor.java: proyectos(), archivos(p), leer(p, f), escribir(p, f, texto),
// principal(p), elegirPrincipal(p, f), crearProyecto(n), crearArchivo(p, f),
// renombrar(p, f, nuevo), borrar(p, f), borrarProyecto(p), ejemplos(),
// copiarEjemplo(n), correr(p, optimizar), compartir(p), idioma().
// Las listas llegan como JSON.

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
import { tags as t } from "@lezer/highlight";
import { duna, funciones, sistema, todas } from "./duna.js";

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
        keymap.of([...closeBracketsKeymap, ...defaultKeymap, ...historyKeymap, ...searchKeymap, indentWithTab]),
        EditorView.updateListener.of((u) => {
            if (!u.docChanged) return;
            if (guardarLuego) clearTimeout(guardarLuego);
            guardarLuego = setTimeout(guardar, 800);
        }),
    ];
}

function tamLetra() { return Number(localStorage.getItem("letra") || 15); }

function cambiarLetra(d) {
    const n = Math.min(28, Math.max(10, tamLetra() + d));
    localStorage.setItem("letra", n);
    vista.dispatch({ effects: letra.reconfigure(EditorView.theme({ ".cm-content, .cm-gutters": { fontSize: n + "px" } })) });
}

function abrirArchivo(f) {
    guardar();
    archivo = f;
    vista.setState(EditorState.create({ doc: D.leer(proyecto, f), extensions: extensiones() }));
    localStorage.setItem("archivo:" + proyecto, f);
    pintarPestanas();
}

function abrirProyecto(p) {
    guardar();
    proyecto = p;
    localStorage.setItem("proyecto", p);
    const fs = json(D.archivos(p));
    const ultimo = localStorage.getItem("archivo:" + p);
    $("titulo").textContent = p;
    cerrarPanel();
    abrirArchivo(fs.includes(ultimo) ? ultimo : D.principal(p) || fs[0]);
}

// ------------------------------------------------------------------ pestañas

function pintarPestanas() {
    const cont = $("pestanas");
    cont.innerHTML = "";
    const principal = D.principal(proyecto);
    for (const f of json(D.archivos(proyecto))) {
        const b = document.createElement("button");
        b.className = "pestana" + (f === archivo ? " activa" : "");
        b.textContent = (f === principal ? "★ " : "") + f;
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

function nuevoArchivo() {
    let n = prompt(tr("Nombre del archivo nuevo (puede llevar carpeta: luz/sombras.duna):", "New file name (may include a folder: light/shadows.duna):"), "modulo.duna");
    if (!n) return;
    n = n.trim();
    if (!n.includes(".")) n += ".duna";
    const e = D.crearArchivo(proyecto, n);
    if (e) return alert(e);
    abrirArchivo(n);
}

function menuArchivo(f) {
    menu([
        [tr("Correr desde este archivo (★)", "Run from this file (★)"), () => { D.elegirPrincipal(proyecto, f); pintarPestanas(); }],
        [tr("Renombrar", "Rename"), () => {
            const n = prompt(tr("Nuevo nombre:", "New name:"), f);
            if (!n || n === f) return;
            guardar();
            const e = D.renombrar(proyecto, f, n.trim());
            if (e) return alert(e);
            archivo = n.trim();
            pintarPestanas();
        }],
        [tr("Borrar", "Delete"), () => {
            if (!confirm(tr(`¿Borrar ${f}?`, `Delete ${f}?`))) return;
            if (guardarLuego) clearTimeout(guardarLuego);
            guardarLuego = null;
            const e = D.borrar(proyecto, f);
            if (e) return alert(e);
            archivo = null;
            abrirProyecto(proyecto);
        }],
        [tr("Buscar y reemplazar", "Find and replace"), () => openSearchPanel(vista)],
        [tr("Letra más grande", "Bigger text"), () => cambiarLetra(2)],
        [tr("Letra más chica", "Smaller text"), () => cambiarLetra(-2)],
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
        b.onclick = () => { fondo.hidden = true; accion(); };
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
$("titulo").onclick = abrirPanel;
$("cerrar-panel").onclick = cerrarPanel;
$("nuevo-proyecto").onclick = nuevoProyecto;
$("ejemplos").onclick = elegirEjemplo;
document.addEventListener("visibilitychange", () => { if (document.hidden) guardar(); });
window.guardarAhora = guardar;   // Editor.java lo llama en onPause

// Los textos de la página, en el idioma del teléfono.
$("nuevo-proyecto").textContent = tr("+ Proyecto nuevo", "+ New project");
$("ejemplos").textContent = tr("Copiar un ejemplo…", "Copy an example…");
$("titulo-panel").textContent = tr("Proyectos", "Projects");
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
