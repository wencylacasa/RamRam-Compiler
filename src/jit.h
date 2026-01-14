#ifndef JIT_H
#define JIT_H

#include "ast.h"
#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint8_t* code;
    size_t size;
    size_t capacity;
} JIT;

void jit_init(JIT* jit);
void jit_free(JIT* jit);
void jit_compile(JIT* jit, ASTNode* program);
int jit_run(JIT* jit);
void jit_dump(JIT* jit, const char* filename);

#endif // JIT_H
