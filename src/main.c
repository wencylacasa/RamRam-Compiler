#include <stdio.h>
#include <stdlib.h>
#include "lexer.h"
#include "parser.h"
#include "ast.h"
#include "jit.h"

static char* read_file(const char* path) {
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        fprintf(stderr, "Could not open file \"%s\".\n", path);
        exit(74);
    }

    fseek(file, 0L, SEEK_END);
    size_t fileSize = ftell(file);
    rewind(file);

    char* buffer = (char*)malloc(fileSize + 1);
    if (buffer == NULL) {
        fprintf(stderr, "Not enough memory to read \"%s\".\n", path);
        exit(74);
    }

    size_t bytesRead = fread(buffer, sizeof(char), fileSize, file);
    if (bytesRead < fileSize) {
        fprintf(stderr, "Could not read file \"%s\".\n", path);
        exit(74);
    }

    buffer[bytesRead] = '\0';

    fclose(file);
    return buffer;
}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Usage: ramram <path>\n");
        exit(64);
    }

    char* source = read_file(argv[1]);
    
    Lexer lexer;
    lexer_init(&lexer, source);
    
    Parser parser;
    parser_init(&parser, &lexer);
    
    printf("Compiling and Running: %s\n", argv[1]);
    printf("----------------------------------------\n");
    
    ASTNode* program = parse_program(&parser);
    
    if (parser.had_error) {
        fprintf(stderr, "Compilation failed.\n");
        exit(65);
    }
    
    JIT jit;
    jit_init(&jit);
    
    jit_compile(&jit, program);
    jit_dump(&jit, "dump.bin");
    
    printf("Output:\n");
    int result = jit_run(&jit);
    
    printf("\n----------------------------------------\n");
    printf("Program exited with code: %d\n", result);
    
    jit_free(&jit);
    ast_free(program);
    free(source);
    return 0;
}
