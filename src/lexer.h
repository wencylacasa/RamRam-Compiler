#ifndef LEXER_H
#define LEXER_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    TOKEN_EOF = 0,
    TOKEN_IDENTIFIER,
    TOKEN_NUMBER,
    TOKEN_STRING,
    
    // Keywords
    TOKEN_FN,
    TOKEN_LET,
    TOKEN_RETURN,
    TOKEN_IF,
    TOKEN_ELSE,
    TOKEN_WHILE,
    TOKEN_FOR,
    TOKEN_STRUCT,
    TOKEN_ENUM,
    TOKEN_IMPL,
    TOKEN_NEW,
    
    // Types
    TOKEN_TYPE_I32,
    TOKEN_TYPE_F32,
    // Add more types as needed
    
    // Operators & Punctuation
    TOKEN_PLUS,
    TOKEN_MINUS,
    TOKEN_STAR,
    TOKEN_SLASH,
    TOKEN_PERCENT,    // %
    TOKEN_AND_AND,    // &&
    TOKEN_OR_OR,      // ||
    TOKEN_EQ,         // =
    TOKEN_EQ_EQ,      // ==
    TOKEN_BANG_EQ,    // !=
    TOKEN_LT,         // <
    TOKEN_LE,         // <=
    TOKEN_GT,         // >
    TOKEN_GE,         // >=
    TOKEN_LPAREN,     // (
    TOKEN_RPAREN,     // )
    TOKEN_LBRACE,     // {
    TOKEN_RBRACE,     // }
    TOKEN_LBRACKET,   // [
    TOKEN_RBRACKET,   // ]
    TOKEN_COLON,      // :
    TOKEN_SEMICOLON,  // ;
    TOKEN_COMMA,      // ,
    TOKEN_DOT,        // .
    
    TOKEN_UNKNOWN
} TokenType;

typedef struct {
    TokenType type;
    const char* start;
    int length;
    int line;
    int column;
} Token;

typedef struct {
    const char* source;
    const char* current;
    const char* start; // Start of current token
    int line;
    int column;
} Lexer;

void lexer_init(Lexer* lexer, const char* source);
Token lexer_next_token(Lexer* lexer);
const char* token_type_to_string(TokenType type);

#endif // LEXER_H
