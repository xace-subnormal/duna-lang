#include <cstdint>
#include <cstdlib>
#include "lexer.h"

#include <cerrno>
#include <cstring>
#include <set>

static const std::set<std::string> KEYWORDS = {
    "arena", "data",  "fn",   "process", "on",    "read", "write", "update",
    "init",  "load",  "unload", "start", "stop",  "let",  "if",    "else",
    "and",   "or",    "not",  "true",    "false", "unsafe", "type", "extern", "const", "var", "try", "with", "match", "use",
};

std::string describe(const Token& t) {
    switch (t.t) {
        case Tk::Ident: return "'" + t.s + "'";
        case Tk::Int:
        case Tk::Float: return M("el número ") + t.s;
        case Tk::Str: return M("un texto");
        case Tk::NL: return M("un salto de línea");
        case Tk::End: return M("el final del archivo");
        default: return "'" + t.s + "'";
    }
}

static int lexFile = 0;  // archivo que se está leyendo (para las posiciones)

[[noreturn]] static void lexFail(Loc l, const std::string& msg, const std::string& hint = "") {
    l.file = lexFile;
    diag.error(l, msg, hint);
    throw CompileError{};
}

static bool isPunct(const Token& t, std::initializer_list<const char*> set) {
    if (t.t != Tk::Punct && t.t != Tk::Kw) return false;
    for (auto s : set)
        if (t.s == s) return true;
    return false;
}

// La línea continúa si termina en uno de estos tokens...
static bool continuesAfter(const Token& t) {
    return isPunct(t, {"+", "-", "*", "/", "%", "==", "!=", "<", "<=", ">", ">=", "=", ",",
                       "|>", "=>", ".", ":", "(", "[", "{", "and", "or", "not", "else", "try"});
}
// ...o si la siguiente empieza con uno de estos.
static bool continuesBefore(const Token& t) {
    return isPunct(t, {"|>", "=", "==", "!=", "<=", ">=", "+", "*", "/", "%", "=>", ".", "and", "or"});
}

// Tokens sin filtrar los saltos de línea, terminados en End. line0/col0: posición
// del primer carácter (para lexear el código dentro de una interpolación).
static int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static std::vector<Token> lexRaw(const std::string& src, int line0, int col0) {
    std::vector<Token> raw;
    std::vector<char> stack;  // pila de ( [ { abiertos
    int line = line0, col = col0;
    size_t i = 0, n = src.size();

    auto adv = [&] {
        if (src[i] == '\n') {
            line++;
            col = 1;
        } else if (((unsigned char)src[i] & 0xC0) != 0x80) {
            col++;
        }
        i++;
    };
    auto push = [&](Tk t, std::string s, Loc l) {
        Token tok;
        tok.t = t;
        tok.s = std::move(s);
        tok.loc = l;
        raw.push_back(tok);
    };

    while (i < n) {
        char c = src[i];
        Loc loc{line, col};

        if (c == '\n') {
            if (stack.empty() || stack.back() == '{') push(Tk::NL, "\\n", loc);
            adv();
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') { adv(); continue; }
        if (c == '/' && i + 1 < n && src[i + 1] == '/') {
            while (i < n && src[i] != '\n') adv();
            continue;
        }

        // 0x... y 0b...: el patrón de 64 bits, así 0xFFFFFFFFFFFFFFFF es -1 (útil en
        // hashes). Admiten _ como separador, como los decimales.
        if (c == '0' && i + 1 < n && (src[i + 1] == 'x' || src[i + 1] == 'X' || src[i + 1] == 'b' || src[i + 1] == 'B')) {
            bool hex = src[i + 1] == 'x' || src[i + 1] == 'X';
            std::string text = src.substr(i, 2);
            adv();
            adv();
            uint64_t v = 0;
            int digitos = 0;
            bool grande = false;
            while (i < n) {
                char d = src[i];
                int h = hex ? hexDigit(d) : (d == '0' || d == '1') ? d - '0' : -1;
                if (d == '_') {
                    text += d;
                    adv();
                    continue;
                }
                if (h < 0) break;
                if (v > (hex ? UINT64_MAX >> 4 : UINT64_MAX >> 1)) grande = true;
                v = hex ? v * 16 + (uint64_t)h : v * 2 + (uint64_t)h;
                digitos++;
                text += d;
                adv();
            }
            if (i < n && (isalnum((unsigned char)src[i]) || (unsigned char)src[i] >= 0x80))
                lexFail({line, col}, std::string(hex ? M("dígito hexadecimal inválido '") : M("dígito binario inválido '")) + src[i] + "'",
                        hex ? M("los dígitos hexadecimales son 0-9 y a-f") : M("los dígitos binarios son 0 y 1"));
            if (digitos == 0)
                lexFail(loc, hex ? M("falta el número después de 0x") : M("falta el número después de 0b"),
                        hex ? M("por ejemplo: 0xff") : M("por ejemplo: 0b1010"));
            if (grande) lexFail(loc, M("el número ") + text + M(" no cabe en 64 bits"));
            Token t;
            t.loc = loc;
            t.s = text;
            t.t = Tk::Int;
            t.i = (int64_t)v;
            raw.push_back(t);
            continue;
        }

        if (isdigit((unsigned char)c)) {
            std::string num;
            bool isFloat = false;
            auto digits = [&] {
                while (i < n && (isdigit((unsigned char)src[i]) || src[i] == '_')) {
                    if (src[i] != '_') num += src[i];
                    adv();
                }
            };
            digits();
            // t.0.1 (campos de tuplas): después de un punto, solo dígitos.
            bool afterDot = !raw.empty() && raw.back().t == Tk::Punct && raw.back().s == ".";
            if (afterDot) {
            } else if (i + 1 < n && src[i] == '.' && isdigit((unsigned char)src[i + 1])) {
                isFloat = true;
                num += '.';
                adv();
                digits();
            }
            if (!afterDot && i < n && (src[i] == 'e' || src[i] == 'E')) {
                size_t j = i + 1;
                if (j < n && (src[j] == '+' || src[j] == '-')) j++;
                if (j < n && isdigit((unsigned char)src[j])) {
                    isFloat = true;
                    num += 'e';
                    adv();
                    if (src[i] == '+' || src[i] == '-') { num += src[i]; adv(); }
                    digits();
                }
            }
            Token t;
            t.loc = loc;
            t.s = num;
            errno = 0;
            if (isFloat) {
                t.t = Tk::Float;
                t.f = strtod(num.c_str(), nullptr);
            } else {
                t.t = Tk::Int;
                t.i = strtoll(num.c_str(), nullptr, 10);
                if (errno == ERANGE)
                    lexFail(loc, M("el número ") + num + M(" no cabe en un int de 64 bits"));
            }
            raw.push_back(t);
            continue;
        }

        if (isalpha((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80) {
            std::string id;
            while (i < n && (isalnum((unsigned char)src[i]) || src[i] == '_' ||
                             (unsigned char)src[i] >= 0x80)) {
                id += src[i];
                adv();
            }
            push(KEYWORDS.count(id) ? Tk::Kw : Tk::Ident, id, loc);
            continue;
        }

        // Texto crudo, como en Go: `...` puede ocupar varias líneas y se toma tal cual,
        // sin secuencias de escape ni interpolación (para sombreadores, por ejemplo).
        if (c == '`') {
            adv();
            std::string s;
            while (true) {
                if (i >= n) lexFail(loc, M("texto sin cerrar"), M("agrega '`' al final del texto"));
                if (src[i] == '`') { adv(); break; }
                if (src[i] != '\r') s += src[i];
                adv();
            }
            push(Tk::Str, s, loc);
            continue;
        }

        if (c == '"') {
            adv();
            std::string s;
            // Interpolación: "a {x} b" se convierte en ("a " + str(x) + " b").
            std::vector<Token> parts;  // tokens de la concatenación, si hay {...}
            auto tok = [&](Tk k, const std::string& txt, Loc l) {
                Token t;
                t.t = k;
                t.s = txt;
                t.loc = l;
                return t;
            };
            auto textPart = [&] {
                if (s.empty()) return;
                if (!parts.empty()) parts.push_back(tok(Tk::Punct, "+", loc));
                parts.push_back(tok(Tk::Str, s, loc));
                s.clear();
            };
            while (true) {
                if (i >= n || src[i] == '\n')
                    lexFail(loc, M("texto sin cerrar"), M("agrega '\"' al final del texto"));
                char d = src[i];
                if (d == '"') { adv(); break; }
                if ((d == '{' || d == '}') && i + 1 < n && src[i + 1] == d) {  // {{ y }} son llaves literales
                    s += d;
                    adv();
                    adv();
                    continue;
                }
                if (d == '}')
                    lexFail({line, col}, M("'}' sin '{' dentro del texto"), M("para escribir una llave usa }}"));
                if (d == '{') {
                    Loc open{line, col};
                    textPart();
                    adv();
                    size_t start = i;
                    Loc inner{line, col};
                    int depth = 0;
                    bool inStr = false;
                    while (i < n && src[i] != '\n' && (inStr || depth > 0 || src[i] != '}')) {
                        if (src[i] == '"' && (i == 0 || src[i - 1] != '\\')) inStr = !inStr;
                        else if (!inStr && src[i] == '{') depth++;
                        else if (!inStr && src[i] == '}') depth--;
                        adv();
                    }
                    if (i >= n || src[i] != '}')
                        lexFail(open, M("falta '}' para cerrar la interpolación"), M("para escribir una llave usa {{"));
                    std::string code = src.substr(start, i - start);
                    adv();
                    if (code.find_first_not_of(" \t") == std::string::npos)
                        lexFail(open, M("interpolación vacía"), M("escribe una expresión entre las llaves: {x}"));
                    std::vector<Token> sub = lexRaw(code, inner.line, inner.col);
                    sub.pop_back();  // End
                    if (!parts.empty()) parts.push_back(tok(Tk::Punct, "+", open));
                    parts.push_back(tok(Tk::Ident, "str", open));
                    parts.push_back(tok(Tk::Punct, "(", open));
                    parts.insert(parts.end(), sub.begin(), sub.end());
                    parts.push_back(tok(Tk::Punct, ")", open));
                    continue;
                }
                if (d == '\\') {
                    adv();
                    if (i >= n) lexFail(loc, M("texto sin cerrar"));
                    char e = src[i];
                    switch (e) {
                        case 'n': s += '\n'; break;
                        case 't': s += '\t'; break;
                        case '"': s += '"'; break;
                        case '\\': s += '\\'; break;
                        case 'e': s += '\x1b'; break;  // ESC, para los códigos de la terminal
                        case 'r': s += '\r'; break;
                        case 'x': {  // \xNN: un byte, con dos dígitos hexadecimales
                            Loc at{line, col - 1};
                            int v = 0;
                            for (int k = 0; k < 2; k++) {
                                int h = i + 1 < n ? hexDigit(src[i + 1]) : -1;
                                if (h < 0)
                                    lexFail(at, M("\\x necesita dos dígitos hexadecimales"), M("por ejemplo: \\x0d o \\xff"));
                                v = v * 16 + h;
                                adv();
                            }
                            s += (char)v;
                            break;
                        }
                        case 'u': {  // \u{XXXX}: un carácter Unicode, de 1 a 6 dígitos, en UTF-8
                            Loc at{line, col - 1};
                            const char* ayuda = M("por ejemplo: \\u{e9} o \\u{1F600}");
                            if (i + 1 >= n || src[i + 1] != '{') lexFail(at, M("\\u necesita el código entre llaves"), ayuda);
                            adv();
                            long v = 0;
                            int digitos = 0;
                            while (i + 1 < n && hexDigit(src[i + 1]) >= 0) {
                                v = v * 16 + hexDigit(src[i + 1]);
                                digitos++;
                                adv();
                                if (digitos > 6) lexFail(at, M("\\u{...} lleva de 1 a 6 dígitos hexadecimales"), ayuda);
                            }
                            if (i + 1 >= n || src[i + 1] != '}' || digitos == 0)
                                lexFail(at, M("\\u{...} lleva de 1 a 6 dígitos hexadecimales"), ayuda);
                            adv();
                            if (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF))
                                lexFail(at, M("\\u{...} no es un carácter Unicode válido"),
                                        M("van de 0 a 10FFFF, sin los sustitutos D800–DFFF"));
                            if (v < 0x80) {
                                s += (char)v;
                            } else if (v < 0x800) {
                                s += (char)(0xC0 | (v >> 6));
                                s += (char)(0x80 | (v & 0x3F));
                            } else if (v < 0x10000) {
                                s += (char)(0xE0 | (v >> 12));
                                s += (char)(0x80 | ((v >> 6) & 0x3F));
                                s += (char)(0x80 | (v & 0x3F));
                            } else {
                                s += (char)(0xF0 | (v >> 18));
                                s += (char)(0x80 | ((v >> 12) & 0x3F));
                                s += (char)(0x80 | ((v >> 6) & 0x3F));
                                s += (char)(0x80 | (v & 0x3F));
                            }
                            break;
                        }
                        default:
                            lexFail({line, col}, std::string(M("secuencia de escape desconocida '\\")) + e + "'",
                                    M("las secuencias válidas son \\n, \\t, \\r, \\e, \\\", \\\\, \\xNN y \\u{XXXX}"));
                    }
                    adv();
                    continue;
                }
                s += d;
                adv();
            }
            if (parts.empty()) {
                push(Tk::Str, s, loc);
            } else {
                textPart();
                push(Tk::Punct, "(", loc);
                raw.insert(raw.end(), parts.begin(), parts.end());
                push(Tk::Punct, ")", loc);
            }
            continue;
        }

        static const char* two[] = {"|>", "=>", "==", "!=", "<=", ">="};
        bool matched = false;
        for (auto t : two) {
            if (src.compare(i, 2, t) == 0) {
                push(Tk::Punct, t, loc);
                adv();
                adv();
                matched = true;
                break;
            }
        }
        if (matched) continue;

        if (strchr("(){}[],:.=<>+-*/%;!", c)) {
            if (c == '(' || c == '[' || c == '{') stack.push_back(c);
            if ((c == ')' || c == ']' || c == '}') && !stack.empty()) stack.pop_back();
            push(Tk::Punct, std::string(1, c), loc);
            adv();
            continue;
        }
        if (c == '&' || c == '|')
            lexFail(loc, std::string(M("carácter inesperado '")) + c + "'",
                    M("los operadores lógicos se escriben 'and' y 'or'"));
        lexFail(loc, std::string(M("carácter inesperado '")) + c + "'");
    }
    {
        Token end;
        end.t = Tk::End;
        end.loc = {line, col};
        raw.push_back(end);
    }
    return raw;
}

std::vector<Token> lex(const std::string& src, int file) {
    lexFile = file;
    std::vector<Token> raw = lexRaw(src, 1, 1);
    for (auto& t : raw) t.loc.file = file;

    // Filtra saltos de línea redundantes o que solo continúan la expresión.
    std::vector<Token> out;
    for (size_t k = 0; k < raw.size(); k++) {
        const Token& t = raw[k];
        if (t.t == Tk::NL) {
            if (out.empty() || out.back().t == Tk::NL || continuesAfter(out.back())) continue;
            size_t j = k + 1;
            while (raw[j].t == Tk::NL) j++;
            if (continuesBefore(raw[j])) continue;
        }
        out.push_back(t);
    }
    return out;
}
