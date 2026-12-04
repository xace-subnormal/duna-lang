#pragma once
#include "ast.h"
#include "lexer.h"

Program parse(std::vector<Token> toks);
