#ifndef AST_H
#define AST_H

#include "lexer.h"
#include <stdbool.h>

typedef enum {
    AST_PROGRAM,
    AST_FUNCTION,
    AST_BLOCK,
    AST_VAR_DECL,
    AST_RETURN_STMT,
    AST_IF_STMT,
    AST_WHILE_STMT,
    AST_FOR_STMT,
    AST_EXPR_STMT,
    AST_ASSIGNMENT,
    AST_BINARY_EXPR,
    AST_UNARY_EXPR,
    AST_LITERAL,
    AST_VARIABLE,
    AST_CALL_EXPR,
    AST_INDEX_EXPR,
    AST_ARRAY_LITERAL,
    AST_STRUCT_DECL,
    AST_IMPL,
    AST_NEW_EXPR,
    AST_MEMBER_ACCESS,
    AST_METHOD_CALL
} ASTNodeType;

typedef struct ASTNode ASTNode;

struct ASTNode {
    ASTNodeType type;
    // Basic support for a tree structure
    // In a real compiler, we'd use a union or specific structs for each type
    // to save memory, but for bootstrapping simplicity, we'll use a generic struct
    // with optional fields.
    
    Token token; // The token associated with this node (e.g., operator, identifier)
    
    // Children
    struct ASTNode* left;
    struct ASTNode* right;
    struct ASTNode* condition;
    struct ASTNode* then_branch;
    struct ASTNode* else_branch;
    struct ASTNode* body;
    struct ASTNode* next; // For linked lists (statements, params)
    
    // Data
    struct ASTNode** args; // For function calls
    int arg_count;
    
    struct ASTNode** params; // For function declarations
    int param_count;
    
    // Type info (simple string for now)
    const char* data_type;
    
    // Literal values
    union {
        int int_val;
        float float_val;
        char* string_val;
    } value;
};

ASTNode* ast_new_node(ASTNodeType type, Token token);
void ast_free(ASTNode* node);
void ast_print(ASTNode* node, int indent);

#endif // AST_H
