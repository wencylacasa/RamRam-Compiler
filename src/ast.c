#include "ast.h"
#include <stdlib.h>
#include <stdio.h>

ASTNode* ast_new_node(ASTNodeType type, Token token) {
    ASTNode* node = (ASTNode*)malloc(sizeof(ASTNode));
    if (node == NULL) {
        fprintf(stderr, "Out of memory\n");
        exit(1);
    }
    node->type = type;
    node->token = token;
    node->left = NULL;
    node->right = NULL;
    node->condition = NULL;
    node->then_branch = NULL;
    node->else_branch = NULL;
    node->body = NULL;
    node->next = NULL;
    node->args = NULL;
    node->arg_count = 0;
    node->params = NULL;
    node->param_count = 0;
    node->data_type = NULL;
    return node;
}

void ast_free(ASTNode* node) {
    if (node == NULL) return;
    ast_free(node->left);
    ast_free(node->right);
    ast_free(node->condition);
    ast_free(node->then_branch);
    ast_free(node->else_branch);
    ast_free(node->body);
    ast_free(node->next);
    
    if (node->args) {
        for (int i = 0; i < node->arg_count; i++) {
            ast_free(node->args[i]);
        }
        free(node->args);
    }
    
    if (node->params) {
        for (int i = 0; i < node->param_count; i++) {
            ast_free(node->params[i]);
        }
        free(node->params);
    }
    
    free(node);
}

static void print_indent(int indent) {
    for (int i = 0; i < indent; i++) printf("  ");
}

void ast_print(ASTNode* node, int indent) {
    if (node == NULL) return;
    
    print_indent(indent);
    
    switch (node->type) {
        case AST_PROGRAM:
            printf("Program\n");
            break;
        case AST_FUNCTION:
            printf("Function %.*s -> %s\n", node->token.length, node->token.start, node->data_type);
            break;
        case AST_BLOCK:
            printf("Block\n");
            break;
        case AST_VAR_DECL:
            printf("VarDecl %.*s : %s\n", node->token.length, node->token.start, node->data_type);
            break;
        case AST_RETURN_STMT:
            printf("Return\n");
            break;
        case AST_IF_STMT:
            printf("If\n");
            break;
        case AST_WHILE_STMT:
            printf("While\n");
            break;
        case AST_EXPR_STMT:
            printf("ExprStmt\n");
            break;
        case AST_ASSIGNMENT:
            printf("Assignment %.*s\n", node->token.length, node->token.start);
            break;
        case AST_BINARY_EXPR:
            printf("BinaryExpr %.*s\n", node->token.length, node->token.start);
            break;
        case AST_UNARY_EXPR:
            printf("UnaryExpr %.*s\n", node->token.length, node->token.start);
            break;
        case AST_LITERAL:
            if (node->token.type == TOKEN_NUMBER) {
                 // Simplified check for float vs int
                 bool is_float = false;
                 for(int i=0; i<node->token.length; i++) {
                     if (node->token.start[i] == '.') { is_float = true; break; }
                 }
                 if (is_float) printf("Literal (Float) %.*s\n", node->token.length, node->token.start);
                 else printf("Literal (Int) %.*s\n", node->token.length, node->token.start);
            } else if (node->token.type == TOKEN_STRING) {
                printf("Literal (String) %.*s\n", node->token.length, node->token.start);
            }
            break;
        case AST_VARIABLE:
            printf("Variable %.*s\n", node->token.length, node->token.start);
            break;
            break;
        case AST_INDEX_EXPR:
            printf("IndexExpr\n");
            if (node->left) ast_print(node->left, indent + 1); // Array
            if (node->right) ast_print(node->right, indent + 1); // Index
            break;
        case AST_ARRAY_LITERAL:
            printf("ArrayLiteral\n");
            if (node->args) {
                for (int i = 0; i < node->arg_count; i++) {
                    ast_print(node->args[i], indent + 1);
                }
            }
            break;
        case AST_CALL_EXPR:
            printf("Call %.*s\n", node->token.length, node->token.start);
            if (node->args) {
                for (int i = 0; i < node->arg_count; i++) {
                    ast_print(node->args[i], indent + 1);
                }
            }
            break;
        default:
            printf("Unknown Node\n");
    }
    
    if (node->type == AST_PROGRAM) {
        ASTNode* current = node->body; // Program stores functions in body list
        while (current) {
            ast_print(current, indent + 1);
            current = current->next;
        }
    } else if (node->type == AST_BLOCK) {
        ASTNode* current = node->body; // Block stores statements in body list
        while (current) {
            ast_print(current, indent + 1);
            current = current->next;
        }
    } else {
        if (node->left) ast_print(node->left, indent + 1);
        if (node->right) ast_print(node->right, indent + 1);
        if (node->condition) {
            print_indent(indent + 1); printf("Condition:\n");
            ast_print(node->condition, indent + 2);
        }
        if (node->then_branch) {
            print_indent(indent + 1); printf("Then:\n");
            ast_print(node->then_branch, indent + 2);
        }
        if (node->else_branch) {
            print_indent(indent + 1); printf("Else:\n");
            ast_print(node->else_branch, indent + 2);
        }
        if (node->body) {
             print_indent(indent + 1); printf("Body:\n");
             ast_print(node->body, indent + 2);
        }
    }
}
