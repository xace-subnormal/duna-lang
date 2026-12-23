// Paquetes: ver paquetes.h.
#include "paquetes.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <sstream>

#include "idioma.h"
#include "sistema.h"

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;

namespace pkg {
namespace {

// ---------------------------------------------------------------- SHA-256

struct Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char buf[64];
    size_t n = 0;
    uint64_t total = 0;

    static uint32_t rotr(uint32_t x, int k) { return (x >> k) | (x << (32 - k)); }

    void block(const unsigned char* p) {
        static const uint32_t K[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++)
            w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
            uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    void add(const void* data, size_t len) {
        auto* p = static_cast<const unsigned char*>(data);
        total += len;
        while (len > 0) {
            size_t k = std::min(len, 64 - n);
            memcpy(buf + n, p, k);
            n += k; p += k; len -= k;
            if (n == 64) {
                block(buf);
                n = 0;
            }
        }
    }

    std::string hex() {
        uint64_t bits = total * 8;
        unsigned char pad = 0x80, zero = 0;
        add(&pad, 1);
        while (n != 56) add(&zero, 1);
        unsigned char l[8];
        for (int i = 0; i < 8; i++) l[i] = (unsigned char)(bits >> (56 - 8 * i));
        add(l, 8);
        char out[65];
        for (int i = 0; i < 8; i++) snprintf(out + 8 * i, 9, "%08x", h[i]);
        return out;
    }
};

std::string sha256(const std::string& s) {
    Sha256 x;
    x.add(s.data(), s.size());
    return x.hex();
}

std::string readFile(const fs::path& p, bool* ok = nullptr) {
    std::ifstream in(p, std::ios::binary);
    if (ok) *ok = bool(in);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// ---------------------------------------------------------------- versiones

struct Ver {
    long a = -1, b = 0, c = 0;
    bool ok() const { return a >= 0; }
    std::string str() const { return "v" + std::to_string(a) + "." + std::to_string(b) + "." + std::to_string(c); }
    bool operator<(const Ver& o) const {
        if (a != o.a) return a < o.a;
        if (b != o.b) return b < o.b;
        return c < o.c;
    }
};

// v1.2.3 (o 1.2.3); sin sufijos (-beta): solo versiones publicadas.
Ver parseVer(std::string s) {
    Ver v;
    if (!s.empty() && s[0] == 'v') s = s.substr(1);
    long n[3];
    size_t i = 0;
    for (int k = 0; k < 3; k++) {
        if (i >= s.size() || !isdigit((unsigned char)s[i])) return Ver{};
        long x = 0;
        while (i < s.size() && isdigit((unsigned char)s[i])) {
            x = x * 10 + (s[i++] - '0');
            if (x > 1000000000) return Ver{};
        }
        n[k] = x;
        if (k < 2) {
            if (i >= s.size() || s[i] != '.') return Ver{};
            i++;
        }
    }
    if (i != s.size()) return Ver{};
    v.a = n[0]; v.b = n[1]; v.c = n[2];
    return v;
}

// ---------------------------------------------------------------- rutas

std::vector<std::string> segments(const std::string& p) {
    std::vector<std::string> r;
    size_t s = 0;
    for (;;) {
        size_t e = p.find('/', s);
        r.push_back(p.substr(s, e == std::string::npos ? std::string::npos : e - s));
        if (e == std::string::npos) return r;
        s = e + 1;
    }
}

// github.com/ana/json: partes de letras, números, '.', '_' y '-', sin '..' ni vacías,
// y la primera es un dominio. Así la ruta no puede salir de la caché.
bool validPath(const std::string& p) {
    auto seg = segments(p);
    if (seg.size() < 2 || seg[0].find('.') == std::string::npos) return false;
    for (auto& s : seg) {
        if (s.empty() || s == "." || s == ".." || s[0] == '.' || s[0] == '-') return false;
        for (char c : s)
            if (!isalnum((unsigned char)c) && c != '.' && c != '_' && c != '-') return false;
    }
    return true;
}

// Si 'mod' es 'p' o una carpeta que la contiene (github.com/ana/json de .../json/extra).
bool hasPrefix(const std::string& p, const std::string& mod) {
    return p == mod || (p.size() > mod.size() && p.compare(0, mod.size(), mod) == 0 && p[mod.size()] == '/');
}

std::string identOf(std::string s) {
    for (char& c : s)
        if (!isalnum((unsigned char)c) && c != '_') c = '_';
    if (s.empty() || isdigit((unsigned char)s[0])) s = "_" + s;
    return s;
}

std::string cacheDir() {
    if (const char* d = getenv("DUNA_CACHE"); d && *d) return d;
#ifdef _WIN32
    if (const char* d = getenv("LOCALAPPDATA"); d && *d) return std::string(d) + "/duna/pkg";
#endif
    if (const char* d = getenv("XDG_CACHE_HOME"); d && *d) return std::string(d) + "/duna/pkg";
    if (const char* d = getenv("HOME"); d && *d) return std::string(d) + "/.cache/duna/pkg";
    return ".duna-cache";
}

std::string modDir(const std::string& path, const std::string& ver) { return cacheDir() + "/" + path + "@" + ver; }

// La carpeta con duna.toml más cercana subiendo desde 'dir', o "".
std::string findRoot(fs::path dir) {
    std::error_code ec;
    dir = fs::absolute(dir, ec);
    for (;;) {
        if (fs::exists(dir / "duna.toml", ec)) return dir.string();
        if (!dir.has_parent_path() || dir.parent_path() == dir) return "";
        dir = dir.parent_path();
    }
}

// ---------------------------------------------------------------- duna.toml

using KV = std::vector<std::pair<std::string, std::string>>;

std::string get(const KV& kv, const std::string& k) {
    for (auto& [a, b] : kv)
        if (a == k) return b;
    return "";
}
bool has(const KV& kv, const std::string& k) {
    for (auto& e : kv)
        if (e.first == k) return true;
    return false;
}
void set(KV& kv, const std::string& k, const std::string& v) {
    for (auto& e : kv)
        if (e.first == k) {
            e.second = v;
            return;
        }
    kv.emplace_back(k, v);
}

struct Manifest {
    KV package, deps, replace, dist;
};

// Un subconjunto de TOML: secciones [package], [deps], [replace] y [dist], con líneas
// clave = "valor" (la clave, sola o entre comillas) y comentarios con #.
bool parseManifest(const std::string& src, const std::string& name, Manifest& m, std::string& err) {
    std::istringstream in(src);
    std::string line;
    KV* sec = nullptr;
    int num = 0;
    auto fail = [&](const char* why) {
        err = name + ":" + std::to_string(num) + ": " + M(why);
        return false;
    };
    auto str = [&](size_t& i, std::string& out) {  // "..." con \" y \\ (i en la comilla)
        out.clear();
        for (i++; i < line.size(); i++) {
            if (line[i] == '"') {
                i++;
                return true;
            }
            if (line[i] == '\\' && i + 1 < line.size()) i++;
            out += line[i];
        }
        return false;
    };
    auto ws = [&](size_t& i) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r')) i++;
    };
    while (std::getline(in, line)) {
        num++;
        size_t i = 0;
        ws(i);
        if (i == line.size() || line[i] == '#') continue;
        if (line[i] == '[') {
            size_t e = line.find(']', i);
            if (e == std::string::npos) return fail("falta ']'");
            std::string s = line.substr(i + 1, e - i - 1);
            if (s == "package") sec = &m.package;
            else if (s == "deps") sec = &m.deps;
            else if (s == "replace") sec = &m.replace;
            else if (s == "dist") sec = &m.dist;
            else return fail("sección desconocida (son [package], [deps], [replace] y [dist])");
            i = e + 1;
        } else {
            if (!sec) return fail("falta la sección ([package], [deps], [replace] o [dist])");
            std::string k, v;
            if (line[i] == '"') {
                if (!str(i, k)) return fail("falta cerrar las comillas");
            } else {
                while (i < line.size() && (isalnum((unsigned char)line[i]) || strchr("_-./", line[i]))) k += line[i++];
                if (k.empty()) return fail("se esperaba clave = \"valor\"");
            }
            ws(i);
            if (i == line.size() || line[i] != '=') return fail("se esperaba clave = \"valor\"");
            i++;
            ws(i);
            if (i == line.size() || line[i] != '"') return fail("el valor va entre comillas");
            if (!str(i, v)) return fail("falta cerrar las comillas");
            if (has(*sec, k)) return fail("clave repetida");
            sec->emplace_back(k, v);
        }
        ws(i);
        if (i < line.size() && line[i] != '#') return fail("sobra texto al final de la línea");
    }
    return true;
}

bool readManifest(const fs::path& path, Manifest& m, std::string& err) {
    bool ok;
    std::string src = readFile(path, &ok);
    if (!ok) {
        err = M("no pude leer ") + path.string();
        return false;
    }
    return parseManifest(src, path.string(), m, err);
}

std::string tomlStr(const std::string& s) {
    std::string r = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') r += '\\';
        r += c;
    }
    return r + "\"";
}

std::string formatManifest(const Manifest& m) {
    std::string o = "[package]\n";
    for (auto& [k, v] : m.package) o += k + " = " + tomlStr(v) + "\n";
    auto section = [&](const char* name, KV kv) {
        if (kv.empty()) return;
        std::sort(kv.begin(), kv.end());
        o += std::string("\n[") + name + "]\n";
        for (auto& [k, v] : kv) o += tomlStr(k) + " = " + tomlStr(v) + "\n";
    };
    section("deps", m.deps);
    section("replace", m.replace);
    if (!m.dist.empty()) {  // en su orden: no son rutas de paquetes
        o += "\n[dist]\n";
        for (auto& [k, v] : m.dist) o += k + " = " + tomlStr(v) + "\n";
    }
    return o;
}

bool writeText(const fs::path& p, const std::string& s) {
    std::ofstream o(p, std::ios::binary);
    o << s;
    return bool(o);
}

// ---------------------------------------------------------------- duna.lock

struct Lock {
    std::map<std::string, std::pair<std::string, std::string>> mods;  // ruta → (versión, hash)
};

bool readLock(const fs::path& p, Lock& l, std::string& err) {
    std::error_code ec;
    if (!fs::exists(p, ec)) return true;
    std::istringstream in(readFile(p));
    std::string line;
    int num = 0;
    while (std::getline(in, line)) {
        num++;
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string path, ver, hash, extra;
        if (!(ls >> path >> ver >> hash) || (ls >> extra) || !parseVer(ver).ok()) {
            err = p.string() + ":" + std::to_string(num) + ": " + M("línea no válida (ruta versión hash)");
            return false;
        }
        l.mods[path] = {ver, hash};
    }
    return true;
}

std::string formatLock(const Lock& l) {
    std::string o = "# dunac pkg\n";  // igual en todos los idiomas: no cambia según quién lo escribe
    for (auto& [p, vh] : l.mods) o += p + " " + vh.first + " " + vh.second + "\n";
    return o;
}

// ---------------------------------------------------------------- git

void quietGit() {
    // Que git no pregunte usuario y contraseña por un repositorio que no existe.
#ifdef _WIN32
    _putenv_s("GIT_TERMINAL_PROMPT", "0");
#else
    setenv("GIT_TERMINAL_PROMPT", "0", 1);
#endif
}

std::string gitURL(const std::string& path) {
    if (const char* b = getenv("DUNA_REPOS"); b && *b) return std::string(b) + "/" + path;
    return "https://" + path;
}

// Ejecuta y devuelve lo que escribe en stdout.
int capture(const std::vector<std::string>& argv, std::string& out) {
    std::string cmd;
    for (auto& a : argv) {
#ifdef _WIN32
        cmd += (cmd.empty() ? "\"" : " \"") + a + "\"";
#else
        std::string q = "'";
        for (char c : a) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
        cmd += (cmd.empty() ? "" : " ") + q + "'";
#endif
    }
    fflush(stdout);
#ifdef _WIN32
    FILE* f = _popen(cmd.c_str(), "rb");
#else
    FILE* f = popen(cmd.c_str(), "r");
#endif
    if (!f) return 127;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
#ifdef _WIN32
    return _pclose(f);
#else
    int st = pclose(f);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
#endif
}

// Las versiones publicadas: los tags vX.Y.Z del repositorio.
bool listVersions(const std::string& path, std::vector<Ver>& vs, std::string& err) {
    std::string out;
    if (capture({"git", "ls-remote", "--tags", "--refs", gitURL(path)}, out) != 0) {
        err = M("no pude leer las versiones de ") + path + " (git ls-remote " + gitURL(path) + ")";
        return false;
    }
    std::istringstream in(out);
    std::string sha, ref;
    while (in >> sha >> ref)
        if (ref.compare(0, 10, "refs/tags/") == 0 && ref.size() > 11 && ref[10] == 'v')
            if (Ver v = parseVer(ref.substr(10)); v.ok()) vs.push_back(v);
    std::sort(vs.begin(), vs.end());
    if (vs.empty()) {
        err = path + M(" no tiene versiones (tags como v1.0.0)");
        return false;
    }
    return true;
}

// Deja ruta@versión en la caché (si no está, con git clone) y devuelve el hash de
// sus archivos. Con 'expected', además lo compara con el de duna.lock.
bool fetch(const std::string& path, const std::string& ver, const std::string& expected, std::string& hash,
           std::string& err) {
    std::error_code ec;
    std::string dir = modDir(path, ver);
    if (!fs::exists(dir, ec)) {
        fs::create_directories(cacheDir(), ec);
        std::string tmp = cacheDir() + "/.descarga-" + std::to_string(std::random_device{}());
        printf(M("descargando %s %s\n"), path.c_str(), ver.c_str());
        int rc = sys::run({"git", "-c", "advice.detachedHead=false", "clone", "--quiet", "--depth", "1", "--branch", ver,
                           gitURL(path), tmp});
        if (rc != 0) {
            fs::remove_all(tmp, ec);
            err = M("no pude descargar ") + path + " " + ver + " (git clone " + gitURL(path) + ")";
            return false;
        }
        fs::remove_all(fs::path(tmp) / ".git", ec);
        hash = dirHash(tmp);
        if (!expected.empty() && hash != expected) {
            fs::remove_all(tmp, ec);
            err = M("los archivos de ") + path + " " + ver + M(" no coinciden con duna.lock: alguien cambió esa versión");
            return false;
        }
        fs::create_directories(fs::path(dir).parent_path(), ec);
        fs::rename(tmp, dir, ec);
        if (ec) {
            fs::remove_all(tmp, ec);
            if (!fs::exists(dir)) {  // si existe, otro dunac lo bajó a la vez
                err = M("no pude guardar en la caché: ") + dir;
                return false;
            }
        }
        return true;
    }
    hash = dirHash(dir);
    if (!expected.empty() && hash != expected) {
        err = M("los archivos de ") + path + " " + ver + M(" en la caché no coinciden con duna.lock (") + dir + ")";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- selección

struct Project {
    std::string root;
    Manifest man;
    Lock lock;
    bool vendored = false;    // si hay vendor/ (dunac pkg vendor)
    std::string vendorLock;   // el duna.lock con que se armó
};

bool loadProject(const std::string& root, Project& p, std::string& err) {
    p.root = root;
    std::error_code ec;
    fs::path vl = fs::path(root) / "vendor" / "duna.lock";
    p.vendored = fs::exists(vl, ec);
    if (p.vendored) p.vendorLock = readFile(vl);
    return readManifest(fs::path(root) / "duna.toml", p.man, err) && readLock(fs::path(root) / "duna.lock", p.lock, err);
}

// Copia una carpeta (sin .git).
bool copyDir(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::create_directories(to, ec);
    for (auto it = fs::recursive_directory_iterator(from, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        fs::path rel = fs::relative(it->path(), from, ec);
        if (rel == ".git") {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_directory(ec)) fs::create_directories(to / rel, ec);
        else if (it->is_regular_file(ec) && !it->is_symlink(ec)) fs::copy_file(it->path(), to / rel, ec);
        if (ec) return false;
    }
    return !ec;
}

std::string replaceDir(const Project& p, const std::string& path) {
    std::string d = get(p.man.replace, path);
    if (d.empty()) return "";
    return sys::isAbsolute(d) ? d : (fs::path(p.root) / d).lexically_normal().string();
}

// La selección de versión mínima de Go: recorre lo que piden el proyecto y cada
// versión alcanzada, y de cada paquete se queda con la mayor. Descarga lo que
// falte y arma el lock nuevo.
//
// Versiones mayores: v1 y v2 de un paquete no son compatibles, y en un programa
// hay una sola copia de cada paquete. Si se piden dos mayores distintas, solo se
// elige una cuando el proyecto la pide en su [deps] (con un aviso que nombra a quién
// le cambió); si no, es un error.
bool selectVersions(const Project& p, Lock& out, std::vector<std::string>& warnings, std::string& err) {
    std::map<std::string, std::string> hashes;  // ruta@versión → hash
    std::set<std::string> seen;
    struct Req {
        std::string path, ver, from;  // from: "duna.toml" o ruta@versión de quien la pide
    };
    std::vector<Req> todo;
    for (auto it = p.man.deps.rbegin(); it != p.man.deps.rend(); ++it) todo.push_back({it->first, it->second, "duna.toml"});
    std::map<std::string, std::vector<std::pair<Ver, std::string>>> reqs;  // ruta → (versión, quién)
    while (!todo.empty()) {
        Req r = todo.back();
        todo.pop_back();
        const std::string& path = r.path;
        Ver v = parseVer(r.ver);
        if (!validPath(path)) {
            err = M("ruta de paquete no válida: ") + path;
            return false;
        }
        if (!v.ok()) {
            err = M("versión no válida para ") + path + ": '" + r.ver + M("' (se escribe v1.2.3)");
            return false;
        }
        reqs[path].emplace_back(v, r.from);
        std::string key = path + "@" + v.str();
        if (!seen.insert(key).second) continue;
        std::string dir = replaceDir(p, path);
        if (!dir.empty()) {
            std::error_code ec;
            if (!fs::is_directory(dir, ec)) {
                err = M("no existe la carpeta de [replace] para ") + path + ": " + dir;
                return false;
            }
        } else {
            std::string want;
            if (auto it = p.lock.mods.find(path); it != p.lock.mods.end() && it->second.first == v.str())
                want = it->second.second;
            std::string hash;
            if (!fetch(path, v.str(), want, hash, err)) return false;
            hashes[key] = hash;
            dir = modDir(path, v.str());
        }
        std::error_code ec;
        if (fs::exists(fs::path(dir) / "duna.toml", ec)) {
            Manifest dm;
            if (!readManifest(fs::path(dir) / "duna.toml", dm, err)) return false;
            for (auto it = dm.deps.rbegin(); it != dm.deps.rend(); ++it) todo.push_back({it->first, it->second, key});
        }
    }
    std::map<std::string, Ver> sel;
    for (auto& [path, rs] : reqs) {
        std::set<long> majors;
        for (auto& [v, from] : rs) majors.insert(v.a);
        long major = rs[0].first.a;
        if (majors.size() > 1 && replaceDir(p, path).empty()) {  // con [replace] se usa la copia local
            // Quién pide qué, en orden de versión, sin repetir.
            std::set<std::pair<Ver, std::string>> who(rs.begin(), rs.end());
            std::string list;
            for (auto& [v, from] : who) list += "\n    " + v.str() + M(" la pide ") + from;
            Ver mine = parseVer(get(p.man.deps, path));
            if (!mine.ok()) {
                err = M("se piden versiones mayores distintas de ") + path + M(" (no son compatibles):") + list +
                      M("\n  elige una en tu [deps], por ejemplo: dunac pkg add ") + path + "@" + who.rbegin()->first.str();
                return false;
            }
            major = mine.a;
            std::string others;
            for (auto& [v, from] : who)
                if (v.a != major) others += "\n    " + v.str() + M(" la pide ") + from;
            warnings.push_back(M("aviso: ") + path + M(" queda en la versión mayor v") + std::to_string(major) +
                               M(" (la de duna.toml), pero otros paquetes piden otra; pueden no compilar:") + others);
        }
        for (auto& [v, from] : rs)
            if (v.a == major && (!sel.count(path) || sel[path] < v)) sel[path] = v;
    }
    out.mods.clear();
    for (auto& [path, v] : sel)
        if (replaceDir(p, path).empty()) out.mods[path] = {v.str(), hashes[path + "@" + v.str()]};
    return true;
}

}  // namespace

// ---------------------------------------------------------------- públicas

std::string dirHash(const std::string& dir) {
    std::vector<std::pair<std::string, std::string>> files;  // ruta relativa (con /) → sha256
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        std::string rel = fs::relative(it->path(), dir, ec).generic_string();
        if (rel == ".git") {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec) || it->is_symlink(ec)) continue;
        files.emplace_back(rel, sha256(readFile(it->path())));
    }
    std::sort(files.begin(), files.end());
    std::string sum;
    for (auto& [rel, h] : files) sum += h + "  " + rel + "\n";
    return "h1:" + sha256(sum);
}

bool isPackagePath(const std::string& p) {
    if (p.size() >= 5 && p.compare(p.size() - 5, 5, ".duna") == 0) return false;
    if (p.empty() || p[0] == '.' || p[0] == '/' || sys::isAbsolute(p)) return false;
    size_t sl = p.find('/');
    return sl != std::string::npos && p.substr(0, sl).find('.') != std::string::npos;
}

// Las bibliotecas de C de un [package] (libs = "sqlite3 z"): solo nombres simples (un
// paquete es código de otros: que no pueda pasarle opciones al enlazador).
static bool leerLibs(const std::string& texto, const std::string& mod, Resolved& R) {
    std::istringstream libs(texto);
    for (std::string l; libs >> l;) {
        bool ok = !l.empty() && l[0] != '-';
        for (char c : l) ok = ok && (isalnum((unsigned char)c) || strchr("_.+-", c));
        if (!ok) {
            R.error = M("el paquete '") + mod + M("' pide una biblioteca de C con un nombre no válido: '") + l + "'";
            R.hint = M("en libs van nombres como \"sqlite3\" o \"z\", separados por espacios");
            return false;
        }
        R.libs.push_back(l);
    }
    return true;
}

Resolved projectLibs(const std::string& file) {
    Resolved R;
    std::error_code ec;
    std::string root = findRoot(fs::absolute(file, ec).parent_path());
    if (root.empty()) return R;
    Manifest m;
    std::string err;
    if (!readManifest(fs::path(root) / "duna.toml", m, err)) return R;  // los errores del manifiesto, al resolver un use
    leerLibs(get(m.package, "libs"), get(m.package, "name"), R);
    return R;
}

Resolved resolve(const std::string& fromFile, const std::string& usePath) {
    Resolved R;
    if (!validPath(usePath)) {
        R.error = M("ruta de paquete no válida: '") + usePath + "'";
        R.hint = M("se escribe como github.com/usuario/repositorio");
        return R;
    }
    std::error_code ec;
    std::string root = findRoot(fs::absolute(fromFile, ec).parent_path());
    if (root.empty()) {
        R.error = M("no hay un duna.toml para usar el paquete '") + usePath + "'";
        R.hint = M("créalo en la carpeta del proyecto con: dunac pkg init");
        return R;
    }
    // Cada proyecto se lee de nuevo solo si cambió su duna.toml o su duna.lock
    // (el LSP y --live compilan muchas veces).
    struct Loaded {
        Project p;
        std::string err;
        fs::file_time_type man, lock, vendor;
    };
    static std::map<std::string, Loaded> cache;
    auto man = fs::last_write_time(fs::path(root) / "duna.toml", ec);
    auto lock = fs::last_write_time(fs::path(root) / "duna.lock", ec);
    auto vendor = fs::last_write_time(fs::path(root) / "vendor" / "duna.lock", ec);
    Loaded& L = cache[root];
    if (L.p.root.empty() || L.man != man || L.lock != lock || L.vendor != vendor) {
        L = Loaded{};
        loadProject(root, L.p, L.err);
        L.man = man;
        L.lock = lock;
        L.vendor = vendor;
    }
    const Project& P = L.p;
    if (!L.err.empty()) {
        R.error = L.err;
        return R;
    }
    // El paquete: la ruta más larga de [replace], duna.lock o [deps] que la contiene.
    std::string mod;
    auto consider = [&](const std::string& m) {
        if (hasPrefix(usePath, m) && m.size() > mod.size()) mod = m;
    };
    for (auto& e : P.man.replace) consider(e.first);
    for (auto& e : P.lock.mods) consider(e.first);
    for (auto& e : P.man.deps) consider(e.first);
    if (mod.empty()) {
        R.error = M("el paquete '") + usePath + M("' no está en las dependencias (") + root + "/duna.toml)";
        R.hint = M("agrégalo con: dunac pkg add ") + usePath;
        return R;
    }
    std::string dir = replaceDir(P, mod);
    if (dir.empty()) {
        auto l = P.lock.mods.find(mod);
        if (l == P.lock.mods.end()) {
            R.error = M("el paquete '") + mod + M("' no está en duna.lock");
            R.hint = M("actualízalo con: dunac pkg sync");
            return R;
        }
        if (P.vendored) {  // vendor/: los paquetes dentro del proyecto, sin la caché
            if (P.vendorLock != formatLock(P.lock)) {
                R.error = M("vendor/ no corresponde a duna.lock");
                R.hint = M("rehazlo con: dunac pkg vendor");
                return R;
            }
            dir = (fs::path(root) / "vendor" / mod).string();
        } else {
            dir = modDir(mod, l->second.first);
        }
        if (!fs::is_directory(dir, ec)) {
            R.error = M("el paquete '") + mod + "' " + l->second.first + M(" no está descargado");
            R.hint = M("descárgalo con: dunac pkg sync");
            return R;
        }
    }
    std::string rest = usePath.substr(mod.size());
    Manifest m;
    std::string err;
    bool conManifiesto = fs::exists(fs::path(dir) / "duna.toml", ec) && readManifest(fs::path(dir) / "duna.toml", m, err);
    if (!leerLibs(conManifiesto ? get(m.package, "libs") : "", mod, R)) return R;
    if (rest.empty()) {
        // La entrada del paquete: <name>.duna, con el name de su duna.toml.
        if (conManifiesto) R.name = get(m.package, "name");
        if (R.name.empty()) R.name = segments(mod).back();
        R.name = identOf(R.name);
        R.file = dir + "/" + R.name + ".duna";
    } else {
        R.name = identOf(segments(rest).back());
        R.file = dir + rest + ".duna";
    }
    return R;
}

static int usagePkg() {
    fputs(M("uso: dunac pkg <comando>\n"
            "\n"
            "  init [nombre]          crea duna.toml en esta carpeta\n"
            "  add <ruta>[@v1.2.3]    agrega un paquete (sin versión, la última)\n"
            "  remove <ruta>          lo quita\n"
            "  update [ruta...]       sube los paquetes a su última versión (de la misma mayor)\n"
            "  sync                   descarga lo que falte y rehace duna.lock\n"
            "  list                   muestra los paquetes elegidos y los [replace]\n"
            "  verify                 comprueba los archivos de la caché contra duna.lock\n"
            "  vendor                 copia los paquetes en vendor/, para compilar sin la caché\n"
            "\n"
            "un paquete es un repositorio git, nombrado por su ruta (github.com/ana/json);\n"
            "sus versiones son los tags v1.2.3. Se usa con: use \"github.com/ana/json\"\n"
            "caché: DUNA_CACHE (o ~/.cache/duna/pkg); DUNA_REPOS cambia https://<ruta>\n"),
          stderr);
    return 2;
}

static int fail(const std::string& msg, const std::string& hint = "") {
    fprintf(stderr, "dunac pkg: %s\n", msg.c_str());
    if (!hint.empty()) fprintf(stderr, "  %s\n", hint.c_str());
    return 1;
}

// Elige las versiones, descarga, y escribe duna.lock (y duna.toml si cambió).
static int save(Project& p, bool manifestChanged) {
    Lock nl;
    std::string err;
    std::vector<std::string> warnings;
    if (!selectVersions(p, nl, warnings, err)) return fail(err);
    for (auto& w : warnings) fprintf(stderr, "dunac pkg: %s\n", w.c_str());
    for (auto& [path, vh] : nl.mods) {
        auto o = p.lock.mods.find(path);
        if (o == p.lock.mods.end()) printf("  + %s %s\n", path.c_str(), vh.first.c_str());
        else if (o->second.first != vh.first)
            printf("  %s %s -> %s%s\n", path.c_str(), o->second.first.c_str(), vh.first.c_str(),
                   parseVer(o->second.first).a != parseVer(vh.first).a ? M(" (otra versión mayor: puede no ser compatible)") : "");
    }
    for (auto& [path, vh] : p.lock.mods)
        if (!nl.mods.count(path)) printf("  - %s %s\n", path.c_str(), vh.first.c_str());
    fs::path root(p.root);
    if (manifestChanged && !writeText(root / "duna.toml", formatManifest(p.man)))
        return fail(M("no pude escribir duna.toml"));
    std::error_code ec;
    if (nl.mods.empty() && !fs::exists(root / "duna.lock", ec)) return 0;
    if (formatLock(nl) != readFile(root / "duna.lock") && !writeText(root / "duna.lock", formatLock(nl)))
        return fail(M("no pude escribir duna.lock"));
    p.lock = nl;
    return 0;
}

int command(const std::vector<std::string>& args) {
    quietGit();
    if (args.empty()) return usagePkg();
    const std::string& sub = args[0];
    std::error_code ec;
    if (sub == "init") {
        if (args.size() > 2) return usagePkg();
        fs::path cwd = fs::current_path(ec);
        if (fs::exists(cwd / "duna.toml", ec)) return fail(M("ya existe duna.toml en esta carpeta"));
        Manifest m;
        m.package.emplace_back("name", identOf(args.size() > 1 ? args[1] : cwd.filename().string()));
        m.package.emplace_back("version", "v0.1.0");
        if (!writeText(cwd / "duna.toml", formatManifest(m))) return fail(M("no pude escribir duna.toml"));
        printf(M("creado duna.toml (%s)\n"), get(m.package, "name").c_str());
        return 0;
    }
    static const std::set<std::string> known = {"add", "remove", "update", "sync", "list", "verify", "vendor"};
    if (!known.count(sub)) return usagePkg();
    std::string root = findRoot(fs::current_path(ec));
    if (root.empty()) return fail(M("no hay duna.toml aquí ni en las carpetas de arriba"), M("créalo con: dunac pkg init"));
    Project p;
    std::string err;
    if (!loadProject(root, p, err)) return fail(err);

    if (sub == "add") {
        if (args.size() < 2) return usagePkg();
        for (size_t i = 1; i < args.size(); i++) {
            std::string path = args[i], ver;
            if (size_t at = path.find('@'); at != std::string::npos) {
                ver = path.substr(at + 1);
                path.resize(at);
            }
            if (!validPath(path)) return fail(M("ruta de paquete no válida: ") + path, M("se escribe como github.com/usuario/repositorio"));
            if (ver.empty()) {
                std::vector<Ver> vs;
                if (!listVersions(path, vs, err)) return fail(err);
                ver = vs.back().str();
            } else if (Ver v = parseVer(ver); v.ok()) {
                ver = v.str();
            } else {
                return fail(M("versión no válida: '") + ver + M("' (se escribe v1.2.3)"));
            }
            set(p.man.deps, path, ver);
        }
        return save(p, true);
    }
    if (sub == "remove") {
        if (args.size() < 2) return usagePkg();
        for (size_t i = 1; i < args.size(); i++) {
            auto& d = p.man.deps;
            auto it = std::find_if(d.begin(), d.end(), [&](auto& e) { return e.first == args[i]; });
            if (it == d.end()) return fail(args[i] + M(" no está en [deps]"));
            d.erase(it);
        }
        return save(p, true);
    }
    if (sub == "update") {
        bool changed = false;
        for (auto& [path, vs] : p.man.deps) {
            if (args.size() > 1 && std::find(args.begin() + 1, args.end(), path) == args.end()) continue;
            if (!replaceDir(p, path).empty()) continue;
            Ver cur = parseVer(vs);
            std::vector<Ver> all;
            if (!listVersions(path, all, err)) return fail(err);
            Ver best = cur;
            for (auto& v : all)
                if (v.a == cur.a && best < v) best = v;
            if (cur < best) {
                vs = best.str();
                changed = true;
            }
        }
        for (size_t i = 1; i < args.size(); i++)
            if (!has(p.man.deps, args[i])) return fail(args[i] + M(" no está en [deps]"));
        int rc = save(p, changed);
        if (rc == 0 && !changed) printf(M("todo al día\n"));
        return rc;
    }
    if (sub == "sync") {
        if (args.size() > 1) return usagePkg();
        return save(p, false);
    }
    if (sub == "list") {
        // Los de duna.lock y los de [replace], juntos y en orden: un reemplazado se
        // muestra con su carpeta (y la versión que reemplaza, si es directo).
        std::set<std::string> all;
        for (auto& e : p.lock.mods) all.insert(e.first);
        for (auto& e : p.man.replace) all.insert(e.first);
        // Quién pide cada paquete, según los duna.toml que hay en disco (sin red).
        std::set<std::string> wanted;
        auto wants = [&](const std::string& dir) {
            Manifest dm;
            std::string e;
            if (fs::exists(fs::path(dir) / "duna.toml", ec) && readManifest(fs::path(dir) / "duna.toml", dm, e))
                for (auto& d : dm.deps) wanted.insert(d.first);
        };
        for (auto& [path, vh] : p.lock.mods) {
            wants(modDir(path, vh.first));
            if (p.vendored) wants((fs::path(root) / "vendor" / path).string());
        }
        for (auto& e : p.man.replace) wants(replaceDir(p, e.first));
        for (auto& path : all) {
            const char* ind = has(p.man.deps, path) ? "" : wanted.count(path) ? M(" (indirecto)") : M(" (no se usa)");
            if (std::string d = get(p.man.replace, path); !d.empty()) {
                std::string ver = get(p.man.deps, path);
                printf("%s%s%s => %s%s%s\n", path.c_str(), ver.empty() ? "" : " ", ver.c_str(), d.c_str(), ind,
                       fs::is_directory(replaceDir(p, path), ec) ? "" : M(" (no existe la carpeta)"));
            } else {
                printf("%s %s%s\n", path.c_str(), p.lock.mods[path].first.c_str(), ind);
            }
        }
        return 0;
    }
    if (sub == "vendor") {
        // Los paquetes de duna.lock, copiados en vendor/ (sin versión en la ruta:
        // hay una por paquete), con una copia de duna.lock para saber si está al día.
        if (args.size() > 1) return usagePkg();
        if (int rc = save(p, false)) return rc;
        fs::path v = fs::path(root) / "vendor";
        fs::remove_all(v, ec);
        for (auto& [path, vh] : p.lock.mods)
            if (!copyDir(modDir(path, vh.first), v / path)) return fail(M("no pude copiar en vendor/: ") + path);
        if (!writeText(v / "duna.lock", formatLock(p.lock))) return fail(M("no pude escribir duna.lock"));
        printf(M("%d paquete(s) en vendor/\n"), (int)p.lock.mods.size());
        return 0;
    }
    // verify
    int bad = 0;
    for (auto& [path, vh] : p.lock.mods) {
        std::string dir = modDir(path, vh.first);
        const char* st;
        if (!fs::is_directory(dir, ec)) st = M("no descargado");
        else if (dirHash(dir) != vh.second) st = M("MODIFICADO"), bad++;
        else st = "ok";
        printf("%s %s: %s\n", path.c_str(), vh.first.c_str(), st);
        if (p.vendored) {
            fs::path vd = fs::path(root) / "vendor" / path;
            if (!fs::is_directory(vd, ec)) st = M("no está"), bad++;
            else if (dirHash(vd.string()) != vh.second) st = M("MODIFICADO"), bad++;
            else st = "ok";
            printf("vendor/%s: %s\n", path.c_str(), st);
        }
    }
    if (p.vendored && p.vendorLock != formatLock(p.lock)) {
        printf(M("vendor/ no corresponde a duna.lock\n"));
        bad++;
    }
    return bad ? 1 : 0;
}

// [package] name y [dist] files y exclude del duna.toml de una carpeta (para dunac dist).
bool distManifest(const std::string& dir, std::string& name, std::string& files, std::string& exclude, bool& found, std::string& err) {
    std::error_code ec;
    fs::path p = fs::path(dir) / "duna.toml";
    found = fs::exists(p, ec);
    if (!found) return true;
    Manifest m;
    if (!readManifest(p, m, err)) return false;
    name = get(m.package, "name");
    files = get(m.dist, "files");
    exclude = get(m.dist, "exclude");
    for (auto& [k, v] : m.dist)
        if (k != "files" && k != "exclude") {
            err = p.string() + M(": en [dist] solo van files = \"...\" (los archivos del juego) y exclude = \"...\" (los que no), y dice ") + k;
            return false;
        }
    return true;
}

}  // namespace pkg
