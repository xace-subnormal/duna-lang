#include "lsp.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <vector>

#include "common.h"
#include "fmt.h"

namespace {

// JSON lo justo para el protocolo.
struct Json {
    enum K { Null, Bool, Num, Str, Arr, Obj } k = Null;
    bool b = false;
    double n = 0;
    std::string s, raw;  // raw: el texto original (para devolver el id tal cual)
    std::vector<Json> a;
    std::map<std::string, Json> o;
    const Json& operator[](const std::string& key) const {
        static const Json none;
        auto it = o.find(key);
        return it == o.end() ? none : it->second;
    }
};

struct Reader {
    const std::string& t;
    size_t i = 0;
    void ws() {
        while (i < t.size() && isspace((unsigned char)t[i])) i++;
    }
    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) out += (char)(0xC0 | cp >> 6), out += (char)(0x80 | (cp & 63));
        else if (cp < 0x10000)
            out += (char)(0xE0 | cp >> 12), out += (char)(0x80 | (cp >> 6 & 63)), out += (char)(0x80 | (cp & 63));
        else
            out += (char)(0xF0 | cp >> 18), out += (char)(0x80 | (cp >> 12 & 63)), out += (char)(0x80 | (cp >> 6 & 63)),
                out += (char)(0x80 | (cp & 63));
    }
    std::string str() {
        std::string r;
        i++;  // "
        while (i < t.size() && t[i] != '"') {
            char c = t[i++];
            if (c != '\\') {
                r += c;
                continue;
            }
            char e = t[i++];
            switch (e) {
                case 'n': r += '\n'; break;
                case 't': r += '\t'; break;
                case 'r': r += '\r'; break;
                case 'b': r += '\b'; break;
                case 'f': r += '\f'; break;
                case 'u': {
                    unsigned cp = std::stoul(t.substr(i, 4), nullptr, 16);
                    i += 4;
                    if (cp >= 0xD800 && cp < 0xDC00 && t.compare(i, 2, "\\u") == 0) {
                        unsigned lo = std::stoul(t.substr(i + 2, 4), nullptr, 16);
                        i += 6;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    utf8(r, cp);
                    break;
                }
                default: r += e;
            }
        }
        i++;
        return r;
    }
    Json value() {
        ws();
        Json j;
        size_t start = i;
        if (i >= t.size()) return j;
        char c = t[i];
        if (c == '{') {
            j.k = Json::Obj;
            i++;
            ws();
            while (i < t.size() && t[i] != '}') {
                ws();
                std::string key = str();
                ws();
                i++;  // :
                j.o[key] = value();
                ws();
                if (t[i] == ',') i++;
                ws();
            }
            i++;
        } else if (c == '[') {
            j.k = Json::Arr;
            i++;
            ws();
            while (i < t.size() && t[i] != ']') {
                j.a.push_back(value());
                ws();
                if (t[i] == ',') i++;
                ws();
            }
            i++;
        } else if (c == '"') {
            j.k = Json::Str;
            j.s = str();
        } else if (t.compare(i, 4, "true") == 0) {
            j.k = Json::Bool, j.b = true, i += 4;
        } else if (t.compare(i, 5, "false") == 0) {
            j.k = Json::Bool, i += 5;
        } else if (t.compare(i, 4, "null") == 0) {
            i += 4;
        } else {
            j.k = Json::Num;
            size_t e = i;
            while (e < t.size() && (isdigit((unsigned char)t[e]) || strchr("+-.eE", t[e]))) e++;
            j.n = std::stod(t.substr(i, e - i));
            i = e;
        }
        j.raw = t.substr(start, i - start);
        return j;
    }
};

std::string esc(const std::string& s) {
    std::string r = "\"";
    for (unsigned char c : s) {
        if (c == '"') r += "\\\"";
        else if (c == '\\') r += "\\\\";
        else if (c == '\n') r += "\\n";
        else if (c == '\t') r += "\\t";
        else if (c < 32) {
            char b[8];
            snprintf(b, sizeof b, "\\u%04x", c);
            r += b;
        } else r += (char)c;
    }
    return r + "\"";
}

void send(const std::string& body) {
    std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body << std::flush;
}

std::string uriToPath(const std::string& uri) {
    std::string p = uri.compare(0, 7, "file://") == 0 ? uri.substr(7) : uri;
    std::string r;
    for (size_t i = 0; i < p.size(); i++) {
        if (p[i] == '%' && i + 2 < p.size()) {
            r += (char)std::stoi(p.substr(i + 1, 2), nullptr, 16);
            i += 2;
        } else {
            r += p[i];
        }
    }
    return r;
}

// Posición LSP (línea desde 0, columna en unidades UTF-16) de la columna `col`
// (desde 1, en caracteres) de una línea; y el fin de la palabra que empieza ahí.
std::pair<int, int> span(const std::string& text, int col) {
    int units = 0, ch = 1;
    size_t i = 0;
    auto step = [&](size_t& k) {
        unsigned char c = text[k];
        int len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        k += len;
        return len == 4 ? 2 : 1;
    };
    while (i < text.size() && ch < col) {
        units += step(i);
        ch++;
    }
    int start = units;
    size_t k = i;
    auto word = [&](size_t q) {
        unsigned char c = text[q];
        return isalnum(c) || c == '_' || c >= 0x80;
    };
    if (k < text.size() && word(k)) {
        while (k < text.size() && word(k)) units += step(k);
    } else if (k < text.size()) {
        units += step(k);
    }
    return {start, units > start ? units : start + 1};
}

}  // namespace

std::string diagnosticsJson(const std::function<void(const std::string&, const std::string&)>& check,
                            const std::string& path, const std::string& src) {
    std::vector<Diagnostics::Record> records;
    auto* antes = diag.sink;
    diag.sink = &records;
    check(path, src);
    diag.sink = antes;
    std::string body = "[";
    for (auto& r : records) {
        int line = r.loc.line > 0 ? r.loc.line - 1 : 0, c0 = 0, c1 = 1;
        bool conocido = r.loc.file >= 0 && r.loc.file < (int)diag.files.size();
        std::string file = conocido ? diag.files[r.loc.file] : path;
        const std::vector<std::string>& ls = conocido && r.loc.file < (int)diag.fileLines.size() ? diag.fileLines[r.loc.file] : diag.lines;
        if (r.loc.line > 0) {
            auto sp = span(line < (int)ls.size() ? ls[line] : "", r.loc.col);
            c0 = sp.first, c1 = sp.second;
        }
        std::string msg = r.msg;
        if (!r.hint.empty()) msg += "\n" + r.hint;
        if (body.size() > 1) body += ",";
        body += "{\"file\":" + esc(file) + ",\"line\":" + std::to_string(line) + ",\"start\":" + std::to_string(c0) +
                ",\"end\":" + std::to_string(c1) + ",\"severity\":" + (r.isErr ? "1" : "2") + ",\"message\":" + esc(msg) + "}";
    }
    return body + "]";
}

int lspMain(const std::function<void(const std::string&, const std::string&)>& check) {
    std::map<std::string, std::string> docs;  // uri → texto
    std::vector<Diagnostics::Record> records;
    diag.sink = &records;

    auto publish = [&](const std::string& uri) {
        std::string body = "[";
        auto it = docs.find(uri);
        if (it != docs.end()) {
            records.clear();
            check(uriToPath(uri), it->second);
            bool first = true;
            for (auto& r : records) {
                int line = 0, c0 = 0, c1 = 1;
                std::string msg = r.msg;
                if (r.loc.file == 0 && r.loc.line > 0) {
                    line = r.loc.line - 1;
                    const std::string& text = line < (int)diag.lines.size() ? diag.lines[line] : "";
                    auto sp = span(text, r.loc.col);
                    c0 = sp.first, c1 = sp.second;
                } else if (r.loc.line > 0 && r.loc.file < (int)diag.files.size()) {
                    msg = diag.files[r.loc.file] + ":" + std::to_string(r.loc.line) + ": " + msg;
                }
                if (!r.hint.empty()) msg += "\n" + r.hint;
                if (!first) body += ",";
                first = false;
                std::string pos = "{\"start\":{\"line\":" + std::to_string(line) + ",\"character\":" + std::to_string(c0) +
                                  "},\"end\":{\"line\":" + std::to_string(line) + ",\"character\":" + std::to_string(c1) + "}}";
                body += "{\"range\":" + pos + ",\"severity\":" + (r.isErr ? "1" : "2") + ",\"source\":\"dunac\",\"message\":" +
                        esc(msg) + "}";
            }
        }
        body += "]";
        send("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":" + esc(uri) +
             ",\"diagnostics\":" + body + "}}");
    };

    bool shutdown = false;
    while (true) {
        // Encabezados hasta una línea vacía; solo importa Content-Length.
        size_t len = 0;
        std::string line;
        bool any = false;
        while (std::getline(std::cin, line)) {
            any = true;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) break;
            if (line.compare(0, 15, "Content-Length:") == 0) len = std::stoul(line.substr(15));
        }
        if (!any || !std::cin) return shutdown ? 0 : 1;
        std::string body(len, '\0');
        std::cin.read(&body[0], len);
        Reader rd{body};
        Json m = rd.value();
        const std::string& method = m["method"].s;
        const Json& id = m["id"];
        const Json& params = m["params"];
        auto reply = [&](const std::string& result) {
            send("{\"jsonrpc\":\"2.0\",\"id\":" + id.raw + ",\"result\":" + result + "}");
        };
        if (method == "initialize") {
            reply("{\"capabilities\":{\"textDocumentSync\":1,\"documentFormattingProvider\":true},"
                  "\"serverInfo\":{\"name\":\"dunac\"}}");
        } else if (method == "shutdown") {
            shutdown = true;
            reply("null");
        } else if (method == "exit") {
            return shutdown ? 0 : 1;
        } else if (method == "textDocument/didOpen") {
            std::string uri = params["textDocument"]["uri"].s;
            docs[uri] = params["textDocument"]["text"].s;
            publish(uri);
        } else if (method == "textDocument/didChange") {
            std::string uri = params["textDocument"]["uri"].s;
            const Json& ch = params["contentChanges"];
            if (!ch.a.empty()) docs[uri] = ch.a.back()["text"].s;  // sincronización completa
            publish(uri);
        } else if (method == "textDocument/didClose") {
            std::string uri = params["textDocument"]["uri"].s;
            docs.erase(uri);
            publish(uri);  // vacía los diagnósticos
        } else if (method == "textDocument/formatting") {
            auto it = docs.find(params["textDocument"]["uri"].s);
            if (it == docs.end()) {
                reply("[]");
                continue;
            }
            std::string f = formatSource(it->second);
            if (f == it->second) {
                reply("[]");
                continue;
            }
            int lines = 0;
            for (char c : it->second) lines += c == '\n';
            reply("[{\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":" + std::to_string(lines + 1) +
                  ",\"character\":0}},\"newText\":" + esc(f) + "}]");
        } else if (id.k != Json::Null) {
            send("{\"jsonrpc\":\"2.0\",\"id\":" + id.raw + ",\"error\":{\"code\":-32601,\"message\":\"not implemented\"}}");
        }
    }
}
