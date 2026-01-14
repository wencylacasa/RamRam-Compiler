#ifndef PARSER_H
#define PARSER_H

#include "lexer.h"
#include "ast.h"

typedef struct {
    Lexer* lexer;
    Token current;
    Token previous;
    bool panic_mode;
    bool had_error;
} Parser;

void parser_init(Parser* parser, Lexer* lexer);
ASTNode* parse_program(Parser* parser);

#endif // PARSER_H
