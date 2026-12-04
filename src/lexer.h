#pragma once
#include "common.h"

enum class Tk { Ident, Int, Float, Str, Kw, Punct, NL, End };

struct Token {
    Tk t;
    std::string s;  // texto del identificador, palabra clave, símbolo o contenido del texto
    int64_t i = 0;
    double f = 0;
    Loc loc;
};

// Convierte el código en tokens. Los saltos de línea separan instrucciones,
// salvo dentro de () y [] o cuando la línea claramente continúa
// (termina en operador o la siguiente empieza con |>, =, etc.).
std::vector<Token> lex(const std::string& src, int file = 0);

std::string describe(const Token& t);
