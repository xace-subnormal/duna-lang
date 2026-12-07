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
    int depth = 0;
    bool prevOpen = false, inHeader = false;  // la anterior pide continuación; cabecera de process
    int blank = 0;
    bool any = false, crudo = false;  // dentro de un texto `...` de varias líneas
    for (auto& raw : lines) {
        if (crudo) {
            // La línea empieza dentro del texto: es parte de su valor, va tal cual.
            out += raw + "\n";
            std::string c = code(raw, crudo);
            if (!crudo) {  // el texto se cerró en esta línea: lo que sigue es código
                for (char ch : c) {
                    if (ch == '{' || ch == '(' || ch == '[') depth++;
                    if (ch == '}' || ch == ')' || ch == ']') depth--;
                }
                if (depth < 0) depth = 0;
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
        int level = depth - lead;
        if (level < 0) level = 0;
        bool comment = c.empty();  // línea de solo comentario
        int extra = 0;
        if (!comment) {
            if (depth == 0 && (startsWord(c, "process") || startsWord(c, "unsafe") || startsWord(c, "private")))
                inHeader = startsWith(c, "process") || c.find("process") != std::string::npos;
            if (depth == 0 && inHeader && (startsWord(c, "on") || startsWord(c, "read") || startsWord(c, "write") || startsWord(c, "update") || startsWord(c, "background")))
                extra = 1;
            else if (depth == 0 && startsWith(c, "=") && !startsWith(c, "==") && !startsWith(c, "=>"))
                extra = 0, inHeader = false;
            else if (lead == 0 && (prevOpen || startsCont(c)))
                extra = 1;
        } else if (prevOpen) {
            extra = 1;
        }
        out += std::string(4 * (level + extra), ' ') + t + "\n";
        if (!comment) {
            for (char ch : c) {
                if (ch == '{' || ch == '(' || ch == '[') depth++;
                if (ch == '}' || ch == ')' || ch == ']') depth--;
            }
            if (depth < 0) depth = 0;
            // Dentro de ( o [ las líneas ya van un nivel adentro: no se suma otro.
            char last = c.back();
            prevOpen = endsOpen(c) && last != '(' && last != '[' && last != '{' && last != ',';
            if (startsWord(c, "fn") || startsWord(c, "const") || startsWord(c, "data") || startsWord(c, "let") || startsWord(c, "var")) prevOpen = endsOpen(c) && last == '=';
        }
    }
    return out;
}
