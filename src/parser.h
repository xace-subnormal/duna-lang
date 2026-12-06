#pragma once
#include "ast.h"
#include "lexer.h"

Program parse(std::vector<Token> toks);
// Vuelve a parsear una fn genérica desde sus tokens, para crear una versión.
std::unique_ptr<FnDecl> reparseFn(const std::vector<Token>& toks);
