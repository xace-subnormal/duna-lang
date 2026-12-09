#include "fmt.h"

#include <cstring>
#include <vector>

namespace {

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

bool startsWord(const std::string& s, const std::string& w) {
    if (s.compare(0, w.size(), w) != 0) return false;
    if (s.size() == w.size()) return true;
    unsigned char c = s[w.size()];
    return !(isalnum(c) || c == '_' || c >= 0x80);
}

bool startsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }

// El código de la línea sin comentario ni contenido de strings (para contar corchetes).
// crudo dice si la línea empieza dentro de un texto `...` de varias líneas, y al
// volver, si termina dentro de uno.
std::string code(const std::string& s, bool& crudo) {
    std::string out;
    bool str = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (crudo) {
            if (c == '`') {
                crudo = false;
                out += "``";
            }
            continue;
        }
        if (c == '`') {
            crudo = true;
            continue;
        }
        if (str) {
            if (c == '\\') i++;
            else if (c == '"') str = false;
            continue;  // las llaves de la interpolación no cuentan como bloques
        }
        if (c == '"') {
            str = true;
            out += "\"\"";
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') break;
        out += c;
    }
    return trim(out);
}

// ¿La línea termina de forma que la siguiente la continúa? (como en el lexer)
bool endsOpen(const std::string& c) {
    static const char* ops[] = {"+", "-", "*", "/", "%", "==", "!=", "<", "<=", ">", ">=", "=", ",", "|>", "=>", ".", ":"};
    for (const char* o : ops) {
        std::string op = o;
        if (c.size() >= op.size() && c.compare(c.size() - op.size(), op.size(), op) == 0) return true;
    }
    for (const char* w : {" and", " or", " not", " else", " try"})
        if (c.size() >= strlen(w) && c.compare(c.size() - strlen(w), strlen(w), w) == 0) return true;
    return false;
}

// ¿La línea empieza continuando la anterior?
bool startsCont(const std::string& c) {
    for (const char* o : {"|>", "==", "!=", "<=", ">=", "+", "*", "/", "%", "=>", "."})
        if (startsWith(c, o)) return true;
    // else continúa un if de la línea anterior; "else =>" es el caso por defecto de match.
    if (startsWord(c, "else")) return trim(c.substr(4)).compare(0, 2, "=>") != 0;
    return startsWord(c, "and") || startsWord(c, "or");
}

// Los corchetes abiertos. De los que una línea deja abiertos, solo el último suma
// niveles: así en `map(x => {` el cuerpo va un nivel adentro (no dos) y el `})` del
// final vuelve a la columna de la línea que abrió. Si esa línea era la continuación
// de otra (iba un nivel más adentro), su contenido y su cierre también.
struct Corchetes {
    struct Abierto {
        int suma = 0;   // niveles que suma a las líneas de adentro
        int extra = 0;  // la sangría de continuación de la línea que lo abrió
    };
    std::vector<Abierto> pila;
    int nivel() const {
        int n = 0;
        for (auto& x : pila) n += x.suma;
        return n;
    }
    bool vacia() const { return pila.empty(); }
    // Cierra los n corchetes del principio de una línea; devuelve la sangría de
    // continuación de la línea que abrió el que sumaba (la del cierre).
    int cerrar(int n) {
        int extra = 0;
        for (int i = 0; i < n && !pila.empty(); i++) {
            if (pila.back().suma) extra = pila.back().extra;
            pila.pop_back();
        }
        return extra;
    }
    // Recorre el código de una línea desde la posición desde; extra es su sangría
    // de continuación.
    void linea(const std::string& c, size_t desde = 0, int extra = 0) {
        size_t base = pila.size();
        for (size_t i = desde; i < c.size(); i++) {
            char ch = c[i];
            if (ch == '{' || ch == '(' || ch == '[') pila.push_back({});
            if ((ch == '}' || ch == ')' || ch == ']') && !pila.empty()) {
                pila.pop_back();
                if (pila.size() < base) base = pila.size();
            }
        }
        if (pila.size() > base) pila.back() = {1 + extra, extra};
    }
};

}  // namespace

std::string formatSource(const std::string& src) {
    std::vector<std::string> lines;
    std::string cur;
    for (char c : src) {
        if (c == '\n') {
            lines.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) lines.push_back(cur);

    std::string out;
    Corchetes br;
    bool prevOpen = false, inHeader = false;  // la anterior pide continuación; cabecera de process
    int blank = 0;
    bool any = false, crudo = false;  // dentro de un texto `...` de varias líneas
    for (auto& raw : lines) {
        if (crudo) {
            // La línea empieza dentro del texto: es parte de su valor, va tal cual.
            out += raw + "\n";
            std::string c = code(raw, crudo);
            if (!crudo) {  // el texto se cerró en esta línea: lo que sigue es código
                br.linea(c);
                prevOpen = endsOpen(c) && c.back() != '(' && c.back() != '[' && c.back() != '{' && c.back() != ',';
            }
            continue;
        }
        std::string t = trim(raw);
        if (t.empty()) {
            blank++;
            continue;
        }
        if (any && blank > 0) out += "\n";
        blank = 0;
        any = true;
        std::string c = code(t, crudo);
        // Si la línea abre un texto que sigue en la próxima, sus espacios del final son
        // parte del texto: no se quitan.
        if (crudo) t = raw.substr(raw.find_first_not_of(" \t"));
        // Corchetes que cierran al principio: esta línea ya va un nivel afuera.
        int lead = 0;
        while (lead < (int)c.size() && (c[lead] == '}' || c[lead] == ')' || c[lead] == ']')) lead++;
        int cierre = br.cerrar(lead);
        int level = br.nivel();
        bool comment = c.empty();  // línea de solo comentario
        int extra = 0;
        if (!comment) {
            if (br.vacia() && (startsWord(c, "process") || startsWord(c, "unsafe") || startsWord(c, "private")))
                inHeader = startsWith(c, "process") || c.find("process") != std::string::npos;
            if (br.vacia() && inHeader && (startsWord(c, "on") || startsWord(c, "read") || startsWord(c, "write") || startsWord(c, "update") || startsWord(c, "background")))
                extra = 1;
            else if (br.vacia() && startsWith(c, "=") && !startsWith(c, "==") && !startsWith(c, "=>"))
                extra = 0, inHeader = false;
            else if (lead == 0 && (prevOpen || startsCont(c)))
                extra = 1;
        } else if (prevOpen) {
            extra = 1;
        }
        if (lead > 0 && !comment) extra = cierre;
        out += std::string(4 * (level + extra), ' ') + t + "\n";
        if (!comment) {
            br.linea(c, lead, extra);
            // Dentro de ( o [ las líneas ya van un nivel adentro: no se suma otro.
            char last = c.back();
            prevOpen = endsOpen(c) && last != '(' && last != '[' && last != '{' && last != ',';
            if (startsWord(c, "fn") || startsWord(c, "const") || startsWord(c, "data") || startsWord(c, "let") || startsWord(c, "var")) prevOpen = endsOpen(c) && last == '=';
        }
    }
    return out;
}
