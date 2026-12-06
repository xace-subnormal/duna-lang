// Idioma de los mensajes del runtime: inglés, o español si DUNA_LANG=es o si el
// sistema está en español. Los mensajes se escriben en español dentro de M("...");
// M da la traducción al inglés de runtime/mensajes_en.inc.
#pragma once

const char *duna_M(const char *es);
#define M(s) duna_M(s)
