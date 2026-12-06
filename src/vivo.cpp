// dunac run --live: recarga en caliente (experimental, solo POSIX).
//
// El programa corre como un proceso hijo con DUNA_LIVE=<carpeta>. Cuando cambia un
// archivo fuente, dunac lo recompila a otro ejecutable. Si compila, le manda
// SIGUSR1 al hijo: el runtime termina la onda en curso, guarda en la carpeta las
// arenas que escriben sus procesos (como unload ... to), crea ".listo.estado" y
// sale. Entonces dunac ejecuta el programa nuevo, que al cargar esas arenas las lee
// de la carpeta en vez de usar sus valores iniciales. Si no compila, sigue la
// versión anterior y se muestran los errores.
#include "vivo.h"

#include "idioma.h"

#include <cstdio>
#include <map>

#include "sistema.h"

#ifdef _WIN32

int vivo(const std::string&, const std::string&, const std::vector<std::string>&, const std::vector<std::string>&,
         const std::vector<std::string>&) {
    fprintf(stderr, M("dunac: --live todavía no funciona en Windows\n"));
    return 1;
}

#else

#include <dirent.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void dormir(int ms) {
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&t, nullptr);
}

// Cuándo cambió cada archivo (0 si no existe).
static std::map<std::string, long long> firmas(const std::vector<std::string>& fs) {
    std::map<std::string, long long> m;
    for (auto& f : fs) {
        struct stat st;
#ifdef __APPLE__
        const struct timespec& t = st.st_mtimespec;
#else
        const struct timespec& t = st.st_mtim;
#endif
        m[f] = stat(f.c_str(), &st) == 0 ? (long long)t.tv_sec * 1000000000LL + t.tv_nsec : 0;
    }
    return m;
}

// Borra el estado guardado (cada recarga lo escribe de nuevo, completo).
static void borrar_estado(const std::string& dir) {
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            std::string n = e->d_name;
            if (n.size() > 7 && n.compare(n.size() - 7, 7, ".estado") == 0) unlink((dir + "/" + n).c_str());
        }
        closedir(d);
    }
}

static volatile sig_atomic_t terminar = 0;
static void al_terminar(int) { terminar = 1; }

static int codigo(int st) { return WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 1; }

static pid_t lanzar(const std::string& exe, const std::string& dir, const std::vector<std::string>& args) {
    pid_t p = fork();
    if (p == 0) {
        signal(SIGINT, SIG_DFL);  // dunac ignora Ctrl+C; el programa no
        signal(SIGTERM, SIG_DFL);
        signal(SIGHUP, SIG_DFL);
        setenv("DUNA_LIVE", dir.c_str(), 1);
        std::vector<char*> av{const_cast<char*>(exe.c_str())};
        for (auto& a : args) av.push_back(const_cast<char*>(a.c_str()));
        av.push_back(nullptr);
        execv(exe.c_str(), av.data());
        _exit(127);
    }
    return p;
}

static void limpiar(const std::string& dir) {
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d))
            if (e->d_name[0] != '.' || (e->d_name[1] && e->d_name[1] != '.' && e->d_name[1] != 0))
                unlink((dir + "/" + e->d_name).c_str());
        closedir(d);
    }
    rmdir(dir.c_str());
}

int vivo(const std::string& dunac, const std::string& file, const std::vector<std::string>& fuentes,
         const std::vector<std::string>& opciones, const std::vector<std::string>& args) {
    const char* tmp = getenv("TMPDIR");
    std::string plantilla = std::string(tmp && *tmp ? tmp : "/tmp") + "/duna-vivo-XXXXXX";
    std::vector<char> buf(plantilla.begin(), plantilla.end());
    buf.push_back(0);
    if (!mkdtemp(buf.data())) {
        perror(M("dunac: no pude crear la carpeta temporal"));
        return 1;
    }
    std::string dir = buf.data();
    std::string exe[2] = {dir + "/programa-a", dir + "/programa-b"}, listo = dir + "/.listo.estado";
    auto compilar = [&](const std::string& out) {
        std::vector<std::string> c{dunac, "build", file, "-o", out};
        c.insert(c.end(), opciones.begin(), opciones.end());
        return sys::run(c) == 0;
    };
    if (!compilar(exe[0])) {
        limpiar(dir);
        return 1;
    }
    signal(SIGINT, SIG_IGN);  // Ctrl+C le llega al programa; dunac termina cuando él termina
    signal(SIGTERM, al_terminar);  // si terminan a dunac, termina también el programa
    signal(SIGHUP, al_terminar);
    auto antes = firmas(fuentes);
    int cual = 0;
    pid_t hijo = lanzar(exe[cual], dir, args);
    fprintf(stderr, M("[live] vigilando %zu archivo%s: guarda uno para recargar (experimental)\n"), fuentes.size(),
            fuentes.size() == 1 ? "" : "s");
    for (;;) {
        dormir(200);
        int st;
        if (terminar) {
            kill(hijo, SIGTERM);
            waitpid(hijo, &st, 0);
            limpiar(dir);
            return 143;
        }
        if (waitpid(hijo, &st, WNOHANG) == hijo) {  // terminó solo
            limpiar(dir);
            return codigo(st);
        }
        auto ahora = firmas(fuentes);
        if (ahora == antes) continue;
        dormir(100);  // algunos editores guardan en dos pasos
        antes = firmas(fuentes);
        fprintf(stderr, M("[live] recompilando...\n"));
        if (!compilar(exe[1 - cual])) {
            fprintf(stderr, M("[live] hay errores: sigue corriendo la versión anterior\n"));
            continue;
        }
        borrar_estado(dir);
        kill(hijo, SIGUSR1);
        // Espera a que termine la onda en curso y guarde; si no responde, sin estado.
        bool salio = false;
        for (int i = 0; i < 100 && !salio; i++) {
            if (waitpid(hijo, &st, WNOHANG) == hijo) salio = true;
            else dormir(50);
        }
        if (!salio) {
            fprintf(stderr, M("[live] el programa no respondió en 5 s: se reinicia sin su estado\n"));
            kill(hijo, SIGKILL);
            waitpid(hijo, &st, 0);
            borrar_estado(dir);
        } else if (access(listo.c_str(), F_OK) != 0) {  // terminó por otra razón antes de guardar
            limpiar(dir);
            return codigo(st);
        }
        unlink(listo.c_str());  // los .estado quedan: los lee el programa nuevo
        cual = 1 - cual;
        hijo = lanzar(exe[cual], dir, args);
        fprintf(stderr, M("[live] recargado\n"));
    }
}

#endif
