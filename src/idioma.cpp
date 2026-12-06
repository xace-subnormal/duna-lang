#include "idioma.h"

#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unordered_map>
#ifdef _WIN32
#include <windows.h>
#endif

static int lang = -1;  // -1: sin decidir; 0: inglés; 1: español

static bool startsEs(const char* s) { return s && (s[0] == 'e' || s[0] == 'E') && (s[1] == 's' || s[1] == 'S'); }

bool spanish() {
    if (lang < 0) {
        const char* d = getenv("DUNA_LANG");
        if (d && *d) {
            lang = startsEs(d);
        } else {
            // La primera de estas variables que diga un idioma ("C" y "POSIX" no dicen
            // ninguno: MSYS2, por ejemplo, pone LANG=C.UTF-8).
            const char* v = nullptr;
            for (const char* k : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
                v = getenv(k);
                if (v && *v && strncmp(v, "C.", 2) != 0 && strcmp(v, "C") != 0 && strcmp(v, "POSIX") != 0) break;
                v = nullptr;
            }
            if (v) lang = startsEs(v);
#ifdef _WIN32
            else lang = (GetUserDefaultUILanguage() & 0x3ff) == 0x0a;  // LANG_SPANISH
#else
            else lang = 0;
#endif
        }
    }
    return lang == 1;
}

void setLanguage(const std::string& l) {
    lang = startsEs(l.c_str());
    const char* v = lang ? "es" : "en";
#ifdef _WIN32
    _putenv_s("DUNA_LANG", v);
#else
    setenv("DUNA_LANG", v, 1);
#endif
}

const char* M(const char* es) {
    if (spanish()) return es;
    static const std::unordered_map<std::string_view, const char*> en = {
#include "mensajes_en.inc"
    };
    auto it = en.find(es);
    return it == en.end() ? es : it->second;
}
