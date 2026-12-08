// Ver sistema.h. Las partes de Windows están aquí y no en main.cpp porque
// windows.h define macros (min, max, ERROR...) que chocan con LLVM y con el resto.
#include "sistema.h"

#include "idioma.h"

#include <pthread.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#include <clocale>
#else
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#elif defined(__FreeBSD__) || defined(__DragonFly__)
#include <sys/sysctl.h>
#include <sys/types.h>
#endif
#endif

namespace sys {

static std::string argv0 = "dunac";

#ifdef _WIN32

static std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

static std::string utf8(const wchar_t* w, int len = -1) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, len, s.data(), n, nullptr, nullptr);
    if (len == -1 && !s.empty()) s.pop_back();  // el 0 final
    return s;
}

static std::string slashes(std::string s) {
    for (char& c : s)
        if (c == '\\') c = '/';
    return s;
}

std::vector<std::string> setup(int argc, char** argv) {
    // Archivos con nombres en UTF-8 (fopen y los streams de C++) y mensajes en UTF-8.
    setlocale(LC_CTYPE, ".UTF8");
    SetConsoleOutputCP(CP_UTF8);
    _setmode(0, _O_BINARY);  // el LSP cuenta bytes (Content-Length)
    _setmode(1, _O_BINARY);  // dunac fmt escribe \n, no \r\n
    _setmode(2, _O_BINARY);  // y los mensajes, igual que en Linux
    for (DWORD h : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) {
        DWORD m;
        HANDLE hh = GetStdHandle(h);
        if (GetConsoleMode(hh, &m)) SetConsoleMode(hh, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);  // colores
    }
    std::vector<std::string> a;
    int n = 0;
    if (wchar_t** w = CommandLineToArgvW(GetCommandLineW(), &n)) {
        for (int i = 0; i < n; i++) a.push_back(utf8(w[i]));
        LocalFree(w);
    } else {
        a.assign(argv, argv + argc);
    }
    if (!a.empty()) argv0 = a[0];
    return a;
}

std::string exePath() {
    wchar_t buf[32768];
    DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
    return n == 0 || n == 32768 ? "" : slashes(utf8(buf, (int)n));
}

std::string fullPath(const std::string& p) {
    std::wstring w = wide(p);
    DWORD attr = GetFileAttributesW(w.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return "";
    wchar_t buf[32768];
    DWORD n = GetFullPathNameW(w.c_str(), 32768, buf, nullptr);
    if (n == 0 || n >= 32768) return "";
    // Windows no distingue mayúsculas en las rutas: para reconocer un módulo ya
    // cargado se comparan en minúsculas.
    CharLowerBuffW(buf, n);
    return slashes(utf8(buf, (int)n));
}

bool readable(const std::string& p) { return GetFileAttributesW(wide(p).c_str()) != INVALID_FILE_ATTRIBUTES; }

bool isAbsolute(const std::string& p) {
    if (p.size() >= 2 && (p[0] == '/' || p[0] == '\\') && (p[1] == '/' || p[1] == '\\')) return true;
    return p.size() >= 3 && isalpha((unsigned char)p[0]) && p[1] == ':' && (p[2] == '/' || p[2] == '\\');
}

size_t lastSlash(const std::string& p) { return p.find_last_of("/\\"); }

std::string tempFile(const char* suffix) {
    wchar_t dir[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, dir);
    std::string base = n ? slashes(utf8(dir, (int)n)) : "./";
    if (base.back() != '/') base += '/';
    static unsigned counter;
    for (int tries = 0; tries < 1000; tries++) {
        char name[64];
        snprintf(name, sizeof name, "duna-%lu-%u%s", GetCurrentProcessId(), counter++, suffix);
        HANDLE h = CreateFileW(wide(base + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            return base + name;
        }
        if (GetLastError() != ERROR_FILE_EXISTS) break;
    }
    fprintf(stderr, M("dunac: no pude crear un archivo temporal en %s\n"), base.c_str());
    exit(1);
}

// Comillas para un argumento según las reglas de CommandLineToArgvW.
static std::wstring quote(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
    std::wstring q = L"\"";
    for (size_t i = 0;; i++) {
        size_t bs = 0;
        while (i < a.size() && a[i] == L'\\') {
            i++;
            bs++;
        }
        if (i == a.size()) {
            q.append(bs * 2, L'\\');
            break;
        }
        if (a[i] == L'"') q.append(bs * 2 + 1, L'\\');
        else q.append(bs, L'\\');
        q += a[i];
    }
    return q + L"\"";
}

int run(const std::vector<std::string>& argv) {
    std::wstring cmd;
    for (auto& a : argv) cmd += (cmd.empty() ? L"" : L" ") + quote(wide(a));
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    fflush(stdout);
    fflush(stderr);
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        fprintf(stderr, M("dunac: no pude ejecutar '%s' (error %lu)\n"), argv[0].c_str(), GetLastError());
        return 127;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

int runCapture(const std::vector<std::string>& argv, std::string& out) {
    std::wstring cmd;
    for (auto& a : argv) cmd += (cmd.empty() ? L"" : L" ") + quote(wide(a));
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return 127;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(rd);
        CloseHandle(wr);
        out = "no pude ejecutar " + argv[0];
        return 127;
    }
    CloseHandle(wr);
    char b[4096];
    DWORD n;
    while (ReadFile(rd, b, sizeof b, &n, nullptr) && n > 0) out.append(b, n);
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

#else  // POSIX

std::vector<std::string> setup(int argc, char** argv) {
    if (argc > 0) argv0 = argv[0];
    return std::vector<std::string>(argv, argv + argc);
}

std::string exePath() {
    char buf[4096];
    std::string s;
#if defined(__APPLE__)
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) == 0) s = buf;
#elif defined(__FreeBSD__) || defined(__DragonFly__)
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    size_t size = sizeof buf;
    if (sysctl(mib, 4, buf, &size, nullptr, 0) == 0) s = buf;
#else
    // Linux (/proc/self/exe), NetBSD (/proc/curproc/exe) y otros con procfs.
    for (const char* link : {"/proc/self/exe", "/proc/curproc/exe", "/proc/curproc/file"}) {
        ssize_t n = readlink(link, buf, sizeof buf - 1);
        if (n > 0) {
            buf[n] = 0;
            s = buf;
            break;
        }
    }
#endif
    // sin forma del sistema: la ruta con que se lo llamó
    return fullPath(s.empty() ? argv0 : s);
}

std::string fullPath(const std::string& p) {
    char* r = p.empty() ? nullptr : realpath(p.c_str(), nullptr);
    if (!r) return "";
    std::string s = r;
    free(r);
    return s;
}

bool readable(const std::string& p) { return access(p.c_str(), R_OK) == 0; }

bool isAbsolute(const std::string& p) { return !p.empty() && p[0] == '/'; }

size_t lastSlash(const std::string& p) { return p.rfind('/'); }

std::string tempFile(const char* suffix) {
    const char* dir = getenv("TMPDIR");
    std::string tmpl = std::string(dir ? dir : "/tmp") + "/duna-XXXXXX" + suffix;
    std::vector<char> b(tmpl.begin(), tmpl.end());
    b.push_back(0);
    int fd = mkstemps(b.data(), (int)strlen(suffix));
    if (fd < 0) {
        perror("dunac: mkstemps");
        exit(1);
    }
    close(fd);
    return b.data();
}

int run(const std::vector<std::string>& argv) {
    fflush(stdout);
    fflush(stderr);
    pid_t pid = fork();
    if (pid == 0) {
        std::vector<char*> a;
        for (auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
        a.push_back(nullptr);
        execvp(a[0], a.data());
        fprintf(stderr, M("dunac: no pude ejecutar '%s'\n"), a[0]);
        _exit(127);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return 1;
}

int runCapture(const std::vector<std::string>& argv, std::string& out) {
    std::vector<char*> a;
    for (auto& s : argv) a.push_back(const_cast<char*>(s.c_str()));
    a.push_back(nullptr);
    // Los extremos de la tubería no se heredan en los programas que lancen otros
    // hilos al mismo tiempo (si no, la lectura no terminaría hasta que terminen ellos).
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    int fd[2];
    pthread_mutex_lock(&mu);
    if (pipe(fd) != 0) {
        pthread_mutex_unlock(&mu);
        return 127;
    }
    fcntl(fd[0], F_SETFD, FD_CLOEXEC);
    fcntl(fd[1], F_SETFD, FD_CLOEXEC);
    pid_t pid = fork();
    pthread_mutex_unlock(&mu);
    if (pid == 0) {
        dup2(fd[1], 1);
        dup2(fd[1], 2);
        close(fd[0]);
        close(fd[1]);
        execvp(a[0], a.data());
        _exit(127);
    }
    close(fd[1]);
    if (pid < 0) {
        close(fd[0]);
        return 127;
    }
    char b[4096];
    ssize_t n;
    while ((n = read(fd[0], b, sizeof b)) > 0) out.append(b, (size_t)n);
    close(fd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return 1;
}

#endif

int withBigStack(size_t bytes, int (*f)(void*), void* arg) {
    struct Call {
        int (*f)(void*);
        void* arg;
        int rc;
    } c{f, arg, 0};
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_t th;
    if (pthread_attr_setstacksize(&at, bytes) == 0 &&
        pthread_create(&th, &at, [](void* p) -> void* {
            auto* c = static_cast<Call*>(p);
            c->rc = c->f(c->arg);
            return nullptr;
        }, &c) == 0) {
        pthread_join(th, nullptr);
        return c.rc;
    }
    return f(arg);  // sin hilo: con la pila de siempre
}

}  // namespace sys
