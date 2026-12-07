// El tutorial «Duna: de cero a experto» dentro del IDE: los capítulos de tutorial/
// (markdown) con su código resaltado. Cada programa (```duna y ```duna-error) tiene
// un botón para probarlo: se copia al proyecto «tutorial» y se abre en el editor.

import { marked } from "marked";
import { highlightTree } from "@lezer/highlight";
import { StyleModule } from "style-mod";

let D, tr, $, resaltado, duna, alProbar;
let capitulos = [];
let actual = null;

export function iniciarTutorial(opciones) {
    ({ D, tr, $, resaltado, duna, alProbar } = opciones);
    // Las clases del resaltado, también fuera del editor.
    StyleModule.mount(document, resaltado.module);
    $("tutorial-volver").onclick = cerrarTutorial;
    $("tutorial-indice").onclick = () => mostrarIndice();
}

export function abrirTutorial() {
    capitulos = JSON.parse(D.tutorial());
    $("tutorial").hidden = false;
    const ultimo = localStorage.getItem("capitulo");
    if (ultimo && capitulos.includes(ultimo)) mostrarCapitulo(ultimo, Number(localStorage.getItem("capitulo-y") || 0));
    else mostrarIndice();
}

// Un texto cualquiera en la misma vista (las licencias).
export function mostrarTexto(tituloTexto, texto) {
    actual = null;
    $("tutorial").hidden = false;
    $("tutorial-titulo").textContent = tituloTexto;
    const caja = $("tutorial-texto");
    caja.innerHTML = "";
    const pre = document.createElement("pre");
    pre.className = "texto-plano";
    pre.textContent = texto;
    caja.appendChild(pre);
    caja.scrollTop = 0;
}

export function cerrarTutorial() {
    guardarPosicion();
    $("tutorial").hidden = true;
}

export function tutorialAbierto() { return !$("tutorial").hidden; }

function guardarPosicion() {
    if (actual) localStorage.setItem("capitulo-y", String($("tutorial-texto").scrollTop));
    else if (!localStorage.getItem("capitulo")) localStorage.removeItem("capitulo-y");
}

function titulo(md) {
    const m = md.match(/^#\s+(.*)$/m);
    return m ? m[1] : "";
}

function mostrarIndice() {
    guardarPosicion();
    actual = null;
    localStorage.removeItem("capitulo");
    $("tutorial-titulo").textContent = tr("Tutorial", "Tutorial");
    const caja = $("tutorial-texto");
    caja.innerHTML = "";
    const intro = document.createElement("div");
    intro.className = "md";
    intro.innerHTML = marked.parse(D.leerTutorial("README.md").replace(/^#.*\n/, ""));
    for (const a of intro.querySelectorAll("a")) a.removeAttribute("href");
    for (const c of capitulos.filter((c) => c !== "README.md")) {
        const b = document.createElement("button");
        b.className = "capitulo";
        b.textContent = titulo(D.leerTutorial(c)) || c;
        b.onclick = () => mostrarCapitulo(c, 0);
        caja.appendChild(b);
    }
    caja.appendChild(intro);
    caja.scrollTop = 0;
}

// El código de Duna resaltado con los mismos colores que el editor.
function resaltar(codigo) {
    const arbol = duna.parser.parse(codigo);
    let html = "", pos = 0;
    const esc = (s) => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
    highlightTree(arbol, resaltado, (desde, hasta, clases) => {
        html += esc(codigo.slice(pos, desde)) + `<span class="${clases}">${esc(codigo.slice(desde, hasta))}</span>`;
        pos = hasta;
    });
    return html + esc(codigo.slice(pos));
}

function mostrarCapitulo(c, y) {
    actual = c;
    localStorage.setItem("capitulo", c);
    const md = D.leerTutorial(c);
    $("tutorial-titulo").textContent = titulo(md) || c;
    const caja = $("tutorial-texto");
    const programas = [];
    const r = new marked.Renderer();
    r.code = ({ text, lang }) => {
        // El tutorial en inglés nombra los bloques en inglés.
        const nombres = { "output": "salida", "input": "entrada", "duna-fragment": "duna-fragmento" };
        const tipo = nombres[(lang || "").trim()] || (lang || "").trim();
        if (tipo === "duna" || tipo === "duna-error" || tipo === "duna-fragmento") {
            const n = programas.length;
            if (tipo !== "duna-fragmento") programas.push(text);
            const boton = tipo === "duna-fragmento" ? "" :
                `<button class="probar" data-n="${n}">▶ ${tr("Probar", "Try it")}</button>`;
            return `<div class="bloque ${tipo}"><pre><code>${resaltar(text)}</code></pre>${boton}</div>`;
        }
        const clase = tipo === "salida" ? "salida" : tipo === "entrada" ? "entrada" : "";
        const etiqueta = tipo === "salida" ? tr("salida", "output") : tipo === "entrada" ? tr("entrada", "input") : "";
        const esc = text.replace(/&/g, "&amp;").replace(/</g, "&lt;");
        return `<div class="bloque ${clase}">${etiqueta ? `<span class="etiqueta">${etiqueta}</span>` : ""}<pre><code>${esc}</code></pre></div>`;
    };
    caja.innerHTML = `<div class="md">${marked.parse(md, { renderer: r })}</div>`;
    // Entre capítulos, los enlaces se abren acá; los demás no van a ningún lado.
    for (const a of caja.querySelectorAll("a")) {
        const destino = (a.getAttribute("href") || "").split("#")[0];
        a.onclick = (e) => {
            e.preventDefault();
            if (capitulos.includes(destino)) mostrarCapitulo(destino, 0);
        };
    }
    for (const b of caja.querySelectorAll(".probar")) {
        b.onclick = () => {
            cerrarTutorial();
            alProbar(c.replace(/\.md$/, "") + "-" + (Number(b.dataset.n) + 1), programas[Number(b.dataset.n)]);
        };
    }
    caja.scrollTop = y;
}
