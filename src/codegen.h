#ifndef CODEGEN_H
#define CODEGEN_H

#include "ast.h"

void codegen_generate(ASTNode* program, const char* output_path);

#endif // CODEGEN_H
