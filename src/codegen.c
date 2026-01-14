#include "codegen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

static FILE* out;

static void emit(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vfprintf(out, fmt, args);
    va_end(args);
    fprintf(out, "\n");
}

static int string_count = 0;

static void gen_expression(ASTNode* node) {
    if (node == NULL) return;
    
    switch (node->type) {
        case AST_LITERAL:
            if (node->token.type == TOKEN_NUMBER) {
                emit("    movq $%d, %%rax", atoi(node->token.start));
                emit("    pushq %%rax");
            } else if (node->token.type == TOKEN_STRING) {
                // Emit string to .rodata immediately (switching sections)
                int id = string_count++;
                emit(".section .rodata");
                emit(".LC%d:", id);
                // We need to handle the quotes and potential escapes.
                // For now, just print the token as is (it includes quotes in lexer?)
                // Lexer string includes quotes. We need to strip them or use .string
                // .string "foo" works.
                emit("    .string %.*s", node->token.length, node->token.start);
                emit(".text"); // Switch back
                
                emit("    leaq .LC%d(%%rip), %%rax", id);
                emit("    pushq %%rax");
            }
            break;
        case AST_BINARY_EXPR:
            gen_expression(node->left);
            gen_expression(node->right);
            emit("    popq %%rbx"); // Right
            emit("    popq %%rax"); // Left
            
            if (node->token.type == TOKEN_PLUS) {
                emit("    addq %%rbx, %%rax");
            } else if (node->token.type == TOKEN_MINUS) {
                emit("    subq %%rbx, %%rax");
            } else if (node->token.type == TOKEN_STAR) {
                emit("    imulq %%rbx, %%rax");
            } else if (node->token.type == TOKEN_SLASH) {
                emit("    cqo");
                emit("    idivq %%rbx");
            } else if (node->token.type == TOKEN_DOT) {
                 // Concatenation? Not easy in assembly without a runtime function.
                 // For now, ignore or just return one of them.
                 // Real impl needs malloc + memcpy.
            }
            emit("    pushq %%rax");
            break;
        case AST_CALL_EXPR:
            if (node->token.length == 5 && strncmp(node->token.start, "print", 5) == 0) {
                // Handle print(arg)
                if (node->args && node->arg_count > 0) {
                    gen_expression(node->args[0]); // Evaluate arg
                    emit("    popq %%rdi"); // First arg for System V ABI
                    emit("    call puts@PLT"); // Use puts from libc
                    emit("    pushq $0"); // Return value
                }
            } else {
                // Generic call (no args supported yet for generic)
                emit("    call %.*s", node->token.length, node->token.start);
                emit("    pushq %%rax");
            }
            break;
        default:
            break;
    }
}

static void gen_statement(ASTNode* node) {
    if (node == NULL) return;
    
    switch (node->type) {
        case AST_RETURN_STMT:
            gen_expression(node->left);
            emit("    popq %%rax");
            emit("    movq %%rbp, %%rsp");
            emit("    popq %%rbp");
            emit("    ret");
            break;
        case AST_EXPR_STMT:
            gen_expression(node->left);
            emit("    popq %%rax"); // Discard result
            break;
        case AST_BLOCK:
            {
                ASTNode* stmt = node->body;
                while (stmt) {
                    gen_statement(stmt);
                    stmt = stmt->next;
                }
            }
            break;
        default:
            break;
    }
}

static void gen_function(ASTNode* node) {
    emit(".globl %.*s", node->token.length, node->token.start);
    emit("%.*s:", node->token.length, node->token.start);
    
    // Prologue
    emit("    pushq %%rbp");
    emit("    movq %%rsp, %%rbp");
    
    // Body
    gen_statement(node->body);
    
    // Epilogue (implicit return 0 if void?)
    emit("    movq $0, %%rax");
    emit("    movq %%rbp, %%rsp");
    emit("    popq %%rbp");
    emit("    ret");
}

void codegen_generate(ASTNode* program, const char* output_path) {
    out = fopen(output_path, "w");
    if (!out) {
        fprintf(stderr, "Could not open output file %s\n", output_path);
        exit(1);
    }
    
    emit(".text");
    
    // Simple print stub for testing
    emit(".globl print_stub");
    emit("print_stub:");
    emit("    ret");
    
    ASTNode* current = program->body;
    while (current) {
        if (current->type == AST_FUNCTION) {
            gen_function(current);
        } else {
            // Top-level statements?
            // Need to wrap in 'main' if not present, or a special init function.
            // For now, ignore or warn.
        }
        current = current->next;
    }
    
    fclose(out);
}
