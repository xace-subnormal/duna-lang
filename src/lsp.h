#pragma once
#include <functional>
#include <string>

// Servidor LSP mínimo por stdin/stdout: al abrir o cambiar un archivo publica sus
// errores y avisos, y formatea el documento (textDocument/formatting).
// `check` analiza un programa (ruta, texto) dejando los mensajes en diag.
int lspMain(const std::function<void(const std::string&, const std::string&)>& check);
