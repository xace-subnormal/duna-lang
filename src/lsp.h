#pragma once
#include <functional>
#include <string>

// Servidor LSP mínimo por stdin/stdout: al abrir o cambiar un archivo publica sus
// errores y avisos, y formatea el documento (textDocument/formatting).
// `check` analiza un programa (ruta, texto) dejando los mensajes en diag.
int lspMain(const std::function<void(const std::string&, const std::string&)>& check);

// Los errores y avisos de un programa (ruta, texto) y de sus módulos, en JSON: una
// lista de {file, line, start, end, severity, message}, con la línea desde 0 y las
// columnas en unidades UTF-16 (como LSP y JavaScript); severity 1 es error y 2 aviso.
// Para el IDE de Android, que marca los errores en todos los archivos del proyecto.
std::string diagnosticsJson(const std::function<void(const std::string&, const std::string&)>& check,
                            const std::string& path, const std::string& src);

// Lo mismo desde dunac: lee el archivo y lo revisa (src/main.cpp).
std::string dunacRevisar(const std::string& path);
