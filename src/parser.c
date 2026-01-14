#include "parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void parser_init(Parser* parser, Lexer* lexer) {
    parser->lexer = lexer;
    parser->had_error = false;
    parser->panic_mode = false;
    parser->current = lexer_next_token(lexer); // Prime the pump
}

static void error_at(Parser* parser, Token* token, const char* message) {
    if (parser->panic_mode) return;
    parser->panic_mode = true;
    fprintf(stderr, "[line %d] Error", token->line);

    if (token->type == TOKEN_EOF) {
        fprintf(stderr, " at end");
    } else if (token->type == TOKEN_UNKNOWN) {
        // Nothing
    } else {
        fprintf(stderr, " at '%.*s'", token->length, token->start);
    }

    fprintf(stderr, ": %s\n", message);
    parser->had_error = true;
}

static void advance(Parser* parser) {
    parser->previous = parser->current;
    
    for (;;) {
        parser->current = lexer_next_token(parser->lexer);
        if (parser->current.type != TOKEN_UNKNOWN) break;
        error_at(parser, &parser->current, parser->current.start);
    }
}

static void consume(Parser* parser, TokenType type, const char* message) {
    if (parser->current.type == type) {
        advance(parser);
        return;
    }
    error_at(parser, &parser->current, message);
}

static bool check(Parser* parser, TokenType type) {
    return parser->current.type == type;
}

static bool match(Parser* parser, TokenType type) {
    if (!check(parser, type)) return false;
    advance(parser);
    return true;
}

// Forward declarations
static ASTNode* expression(Parser* parser);
static ASTNode* statement(Parser* parser);
static ASTNode* declaration(Parser* parser);
static ASTNode* block(Parser* parser);
static ASTNode* var_declaration(Parser* parser);

// Expression parsing (Pratt Parser or Precedence Climbing)
// For simplicity, we'll use recursive descent for precedence levels

static ASTNode* primary(Parser* parser) {
    ASTNode* node = NULL;
    
    if (match(parser, TOKEN_NUMBER)) {
        node = ast_new_node(AST_LITERAL, parser->previous);
    } else if (match(parser, TOKEN_NEW)) {
        consume(parser, TOKEN_IDENTIFIER, "Expect struct name after 'new'.");
        node = ast_new_node(AST_NEW_EXPR, parser->previous);
    } else if (match(parser, TOKEN_STRING)) {
        node = ast_new_node(AST_LITERAL, parser->previous);
    } else if (match(parser, TOKEN_IDENTIFIER)) {
        node = ast_new_node(AST_VARIABLE, parser->previous);
    } else if (match(parser, TOKEN_LPAREN)) {
        node = expression(parser);
        consume(parser, TOKEN_RPAREN, "Expect ')' after expression.");
    } else if (match(parser, TOKEN_LBRACKET)) {
        // Array Literal: [1, 2, 3]
        node = ast_new_node(AST_ARRAY_LITERAL, parser->previous);
        if (!check(parser, TOKEN_RBRACKET)) {
            int capacity = 8;
            node->args = malloc(sizeof(ASTNode*) * capacity);
            do {
                if (node->arg_count >= capacity) {
                    capacity *= 2;
                    node->args = realloc(node->args, sizeof(ASTNode*) * capacity);
                }
                node->args[node->arg_count++] = expression(parser);
            } while (match(parser, TOKEN_COMMA));
        }
        consume(parser, TOKEN_RBRACKET, "Expect ']' after array literal.");
    } else {
        error_at(parser, &parser->current, "Expect expression.");
        return NULL;
    }
    
    // Postfix handling (Call, Index)
    for (;;) {
        if (match(parser, TOKEN_LPAREN)) {
            // Function Call: node(...)
            // We need to convert 'node' (which is likely Variable) to Call
            // Or wrap it?
            // Existing AST uses AST_CALL_EXPR with token name.
            // If node is AST_VARIABLE, we can convert it.
            if (node->type == AST_VARIABLE) {
                Token name = node->token;
                ast_free(node); // Free variable node
                node = ast_new_node(AST_CALL_EXPR, name);
                
                if (!check(parser, TOKEN_RPAREN)) {
                    int capacity = 8;
                    node->args = malloc(sizeof(ASTNode*) * capacity);
                    do {
                        if (node->arg_count >= capacity) {
                            capacity *= 2;
                            node->args = realloc(node->args, sizeof(ASTNode*) * capacity);
                        }
                        node->args[node->arg_count++] = expression(parser);
                    } while (match(parser, TOKEN_COMMA));
                }
                consume(parser, TOKEN_RPAREN, "Expect ')' after arguments.");
            } else if (node->type == AST_MEMBER_ACCESS) {
                // v.magnitude()
                // node is MEMBER_ACCESS(left=v, right=magnitude)
                // Convert to METHOD_CALL
                ASTNode* methodCall = ast_new_node(AST_METHOD_CALL, node->right->token);
                methodCall->left = node->left; // Object (v)
                // node->right is the method name variable, we used its token.
                // We can free node and node->right.
                free(node->right);
                free(node);
                node = methodCall;
                
                if (!check(parser, TOKEN_RPAREN)) {
                    int capacity = 8;
                    node->args = malloc(sizeof(ASTNode*) * capacity);
                    do {
                        if (node->arg_count >= capacity) {
                            capacity *= 2;
                            node->args = realloc(node->args, sizeof(ASTNode*) * capacity);
                        }
                        node->args[node->arg_count++] = expression(parser);
                    } while (match(parser, TOKEN_COMMA));
                }
                consume(parser, TOKEN_RPAREN, "Expect ')' after arguments.");
            } else {
                 error_at(parser, &parser->current, "Expected function name before '('.");
            }
        } else if (match(parser, TOKEN_LBRACKET)) {
            // Index: node[...]
            Token bracket = parser->previous;
            ASTNode* index = expression(parser);
            consume(parser, TOKEN_RBRACKET, "Expect ']' after index.");
            
            ASTNode* indexNode = ast_new_node(AST_INDEX_EXPR, bracket);
            indexNode->left = node;   // Array
            indexNode->right = index; // Index
            node = indexNode;
        } else if (match(parser, TOKEN_DOT)) {
            Token dot = parser->previous;
            consume(parser, TOKEN_IDENTIFIER, "Expect property name after '.'.");
            ASTNode* member = ast_new_node(AST_VARIABLE, parser->previous); // Reuse VARIABLE for member name
            
            ASTNode* access = ast_new_node(AST_MEMBER_ACCESS, dot);
            access->left = node;   // Object
            access->right = member; // Member
            node = access;
        } else {
            break;
        }
    }
    
    return node;
}

static ASTNode* unary(Parser* parser) {
    if (match(parser, TOKEN_MINUS) || match(parser, TOKEN_BANG_EQ)) { // ! is not yet in lexer as single token, using BANG_EQ logic? No, wait.
        // Lexer has BANG_EQ (!=) but not BANG (!). Let's assume MINUS for now.
        Token operator = parser->previous;
        ASTNode* right = unary(parser);
        ASTNode* node = ast_new_node(AST_UNARY_EXPR, operator);
        node->right = right;
        return node;
    }
    return primary(parser);
}

static ASTNode* multiplication(Parser* parser) {
    ASTNode* expr = unary(parser);
    while (match(parser, TOKEN_STAR) || match(parser, TOKEN_SLASH) || match(parser, TOKEN_PERCENT)) {
        Token operator = parser->previous;
        ASTNode* right = unary(parser);
        ASTNode* node = ast_new_node(AST_BINARY_EXPR, operator);
        node->left = expr;
        node->right = right;
        expr = node;
    }
    return expr;
}

static ASTNode* addition(Parser* parser) {
    ASTNode* expr = multiplication(parser);
    while (match(parser, TOKEN_PLUS) || match(parser, TOKEN_MINUS) || match(parser, TOKEN_DOT)) {
        Token operator = parser->previous;
        ASTNode* right = multiplication(parser);
        ASTNode* node = ast_new_node(AST_BINARY_EXPR, operator);
        node->left = expr;
        node->right = right;
        expr = node;
    }
    return expr;
}

static ASTNode* comparison(Parser* parser) {
    ASTNode* expr = addition(parser);
    while (match(parser, TOKEN_GT) || match(parser, TOKEN_GE) ||
           match(parser, TOKEN_LT) || match(parser, TOKEN_LE)) {
        Token operator = parser->previous;
        ASTNode* right = addition(parser);
        ASTNode* node = ast_new_node(AST_BINARY_EXPR, operator);
        node->left = expr;
        node->right = right;
        expr = node;
    }
    return expr;
}

static ASTNode* equality(Parser* parser) {
    ASTNode* expr = comparison(parser);
    while (match(parser, TOKEN_EQ_EQ) || match(parser, TOKEN_BANG_EQ)) {
        Token operator = parser->previous;
        ASTNode* right = comparison(parser);
        ASTNode* node = ast_new_node(AST_BINARY_EXPR, operator);
        node->left = expr;
        node->right = right;
        expr = node;
    }
    return expr;
}

static ASTNode* logical_and(Parser* parser) {
    ASTNode* expr = equality(parser);
    while (match(parser, TOKEN_AND_AND)) {
        Token operator = parser->previous;
        ASTNode* right = equality(parser);
        ASTNode* node = ast_new_node(AST_BINARY_EXPR, operator);
        node->left = expr;
        node->right = right;
        expr = node;
    }
    return expr;
}

static ASTNode* logical_or(Parser* parser) {
    ASTNode* expr = logical_and(parser);
    while (match(parser, TOKEN_OR_OR)) {
        Token operator = parser->previous;
        ASTNode* right = logical_and(parser);
        ASTNode* node = ast_new_node(AST_BINARY_EXPR, operator);
        node->left = expr;
        node->right = right;
        expr = node;
    }
    return expr;
}

static ASTNode* expression(Parser* parser) {
    return logical_or(parser);
}

static ASTNode* expression_statement(Parser* parser) {
    ASTNode* expr = expression(parser);
    
    // Check for assignment: variable = expr;
    if (check(parser, TOKEN_EQ)) {
        // This is a bit hacky for a recursive descent parser without l-value check first
        // But since we parsed 'expr' already, we need to check if it's a valid l-value (Variable)
        if (expr->type == AST_VARIABLE) {
            advance(parser); // consume '='
            ASTNode* value = expression(parser);
            ASTNode* assign = ast_new_node(AST_ASSIGNMENT, expr->token);
            assign->right = value;
            free(expr); // Free the variable node as it's replaced by assignment node (or keep it?)
            // Actually, AST_ASSIGNMENT should probably store the variable name.
            // My AST_ASSIGNMENT uses 'token' for the name.
            consume(parser, TOKEN_SEMICOLON, "Expect ';' after assignment.");
            return assign;
        } else if (expr->type == AST_MEMBER_ACCESS) {
            advance(parser); // consume '='
            ASTNode* value = expression(parser);
            ASTNode* assign = ast_new_node(AST_ASSIGNMENT, parser->previous);
            assign->left = expr;
            assign->right = value;
            consume(parser, TOKEN_SEMICOLON, "Expect ';' after assignment.");
            return assign;
        } else if (expr->type == AST_INDEX_EXPR) {
            // Array element assignment: arr[i] = value
            advance(parser); // consume '='
            ASTNode* value = expression(parser);
            ASTNode* assign = ast_new_node(AST_ASSIGNMENT, parser->previous);
            assign->left = expr;
            assign->right = value;
            consume(parser, TOKEN_SEMICOLON, "Expect ';' after assignment.");
            return assign;
        } else {
            error_at(parser, &parser->current, "Invalid assignment target.");
        }
    }
    
    consume(parser, TOKEN_SEMICOLON, "Expect ';' after expression.");
    ASTNode* stmt = ast_new_node(AST_EXPR_STMT, parser->previous); // Token doesn't matter much
    stmt->left = expr;
    return stmt;
}

static ASTNode* if_statement(Parser* parser) {
    Token token = parser->previous;
    
    ASTNode* condition = expression(parser);
    
    consume(parser, TOKEN_LBRACE, "Expect '{' after if condition.");
    ASTNode* then_branch = block(parser);
    ASTNode* else_branch = NULL;
    
    if (match(parser, TOKEN_ELSE)) {
        consume(parser, TOKEN_LBRACE, "Expect '{' after else.");
        else_branch = block(parser);
    }
    
    ASTNode* node = ast_new_node(AST_IF_STMT, token);
    node->condition = condition;
    node->then_branch = then_branch;
    node->else_branch = else_branch;
    return node;
}

static ASTNode* while_statement(Parser* parser) {
    Token token = parser->previous;
    ASTNode* condition = expression(parser);
    consume(parser, TOKEN_LBRACE, "Expect '{' after while condition.");
    ASTNode* body = block(parser);
    
    ASTNode* node = ast_new_node(AST_WHILE_STMT, token);
    node->condition = condition;
    node->body = body;
    return node;
}

static ASTNode* for_statement(Parser* parser) {
    Token token = parser->previous;
    
    consume(parser, TOKEN_LPAREN, "Expect '(' after 'for'.");
    
    // Initializer (let i = 0 or i = 0)
    ASTNode* initializer = NULL;
    if (match(parser, TOKEN_LET)) {
        initializer = var_declaration(parser);
    } else if (!check(parser, TOKEN_SEMICOLON)) {
        initializer = expression_statement(parser);
    } else {
        advance(parser); // consume ';'
    }
    
    // Condition (i < 10)
    ASTNode* condition = NULL;
    if (!check(parser, TOKEN_SEMICOLON)) {
        condition = expression(parser);
    }
    consume(parser, TOKEN_SEMICOLON, "Expect ';' after loop condition.");
    
    // Increment (i = i + 1) - parse as assignment expression
    ASTNode* increment = NULL;
    if (!check(parser, TOKEN_RPAREN)) {
        // Parse expression first
        ASTNode* expr = expression(parser);
        // Check if it's an assignment
        if (check(parser, TOKEN_EQ)) {
            advance(parser); // consume '='
            ASTNode* value = expression(parser);
            ASTNode* assign = ast_new_node(AST_ASSIGNMENT, parser->previous);
            if (expr->type == AST_VARIABLE) {
                assign->right = value;
                assign->token = expr->token;
                free(expr);
            } else {
                assign->left = expr;
                assign->right = value;
            }
            increment = assign;
        } else {
            increment = expr;
        }
    }
    consume(parser, TOKEN_RPAREN, "Expect ')' after for clauses.");
    
    consume(parser, TOKEN_LBRACE, "Expect '{' after for header.");
    ASTNode* body = block(parser);
    
    // Create FOR node
    ASTNode* node = ast_new_node(AST_FOR_STMT, token);
    node->left = initializer;      // Reuse left for initializer
    node->condition = condition;
    node->right = increment;       // Reuse right for increment
    node->body = body;
    return node;
}

static ASTNode* return_statement(Parser* parser) {
    Token token = parser->previous;
    ASTNode* value = NULL;
    if (!check(parser, TOKEN_SEMICOLON)) {
        value = expression(parser);
    }
    consume(parser, TOKEN_SEMICOLON, "Expect ';' after return value.");
    ASTNode* node = ast_new_node(AST_RETURN_STMT, token);
    node->left = value;
    return node;
}

static ASTNode* var_declaration(Parser* parser) {
    // let x: i32 = 42;
    consume(parser, TOKEN_IDENTIFIER, "Expect variable name.");
    Token name = parser->previous;
    
    const char* type_name = "unknown";
    if (match(parser, TOKEN_COLON)) {
        // Parse type
        if (match(parser, TOKEN_TYPE_I32)) type_name = "i32";
        else if (match(parser, TOKEN_TYPE_F32)) type_name = "f32";
        else consume(parser, TOKEN_IDENTIFIER, "Expect type name.");
    }
    
    ASTNode* initializer = NULL;
    if (match(parser, TOKEN_EQ)) {
        initializer = expression(parser);
    }
    
    consume(parser, TOKEN_SEMICOLON, "Expect ';' after variable declaration.");
    
    ASTNode* node = ast_new_node(AST_VAR_DECL, name);
    node->data_type = type_name;
    node->right = initializer;
    return node;
}

static ASTNode* statement(Parser* parser) {
    if (match(parser, TOKEN_IF)) return if_statement(parser);
    if (match(parser, TOKEN_WHILE)) return while_statement(parser);
    if (match(parser, TOKEN_FOR)) return for_statement(parser);
    if (match(parser, TOKEN_RETURN)) return return_statement(parser);
    if (match(parser, TOKEN_LET)) return var_declaration(parser);
    if (match(parser, TOKEN_LBRACE)) return block(parser);
    
    return expression_statement(parser);
}

static ASTNode* block(Parser* parser) {
    ASTNode* head = NULL;
    ASTNode* current = NULL;
    
    while (!check(parser, TOKEN_RBRACE) && !check(parser, TOKEN_EOF)) {
        ASTNode* stmt = statement(parser);
        if (head == NULL) {
            head = stmt;
            current = stmt;
        } else {
            current->next = stmt;
            current = stmt;
        }
    }
    
    consume(parser, TOKEN_RBRACE, "Expect '}' after block.");
    
    ASTNode* node = ast_new_node(AST_BLOCK, parser->previous); // Token }
    node->body = head;
    return node;
}

static ASTNode* function_declaration(Parser* parser) {
    // fn main() i32 { ... } or fn add(a: i32, b: i32) i32 { ... }
    consume(parser, TOKEN_IDENTIFIER, "Expect function name.");
    Token name = parser->previous;
    
    consume(parser, TOKEN_LPAREN, "Expect '(' after function name.");
    
    // Parse parameters
    int param_capacity = 8;
    ASTNode** params = NULL;
    int param_count = 0;
    
    if (!check(parser, TOKEN_RPAREN)) {
        params = malloc(sizeof(ASTNode*) * param_capacity);
        do {
            if (param_count >= param_capacity) {
                param_capacity *= 2;
                params = realloc(params, sizeof(ASTNode*) * param_capacity);
            }
            
            consume(parser, TOKEN_IDENTIFIER, "Expect parameter name.");
            Token param_name = parser->previous;
            
            const char* param_type = "i32"; // Default type
            if (match(parser, TOKEN_COLON)) {
                if (match(parser, TOKEN_TYPE_I32)) param_type = "i32";
                else if (match(parser, TOKEN_TYPE_F32)) param_type = "f32";
                else consume(parser, TOKEN_IDENTIFIER, "Expect type name.");
            }
            
            ASTNode* param = ast_new_node(AST_VAR_DECL, param_name);
            param->data_type = param_type;
            params[param_count++] = param;
            
        } while (match(parser, TOKEN_COMMA));
    }
    
    consume(parser, TOKEN_RPAREN, "Expect ')' after parameters.");
    
    const char* return_type = "void";
    if (match(parser, TOKEN_TYPE_I32)) return_type = "i32";
    else if (match(parser, TOKEN_TYPE_F32)) return_type = "f32";
    // else if identifier...
    
    consume(parser, TOKEN_LBRACE, "Expect '{' before function body.");
    ASTNode* body = block(parser);
    
    ASTNode* node = ast_new_node(AST_FUNCTION, name);
    node->data_type = return_type;
    node->params = params;
    node->param_count = param_count;
    node->body = body;
    return node;
}

static ASTNode* struct_declaration(Parser* parser) {
    consume(parser, TOKEN_IDENTIFIER, "Expect struct name.");
    Token name = parser->previous;
    consume(parser, TOKEN_LBRACE, "Expect '{' before struct body.");
    
    ASTNode* head = NULL;
    ASTNode* current = NULL;
    
    while (!check(parser, TOKEN_RBRACE) && !check(parser, TOKEN_EOF)) {
        consume(parser, TOKEN_IDENTIFIER, "Expect field name.");
        ASTNode* field = ast_new_node(AST_VAR_DECL, parser->previous);
        
        // Optional type? For now, just name.
        // struct Point { x, y }
        if (match(parser, TOKEN_COMMA)) {
            // continue
        } else if (!check(parser, TOKEN_RBRACE)) {
            // Expect comma if not end
             consume(parser, TOKEN_COMMA, "Expect ',' between fields.");
        }
        
        if (head == NULL) {
            head = field;
            current = field;
        } else {
            current->next = field;
            current = field;
        }
    }
    consume(parser, TOKEN_RBRACE, "Expect '}' after struct body.");
    
    ASTNode* node = ast_new_node(AST_STRUCT_DECL, name);
    node->body = head;
    return node;
}

static ASTNode* impl_declaration(Parser* parser) {
    consume(parser, TOKEN_IDENTIFIER, "Expect struct name.");
    Token name = parser->previous;
    consume(parser, TOKEN_LBRACE, "Expect '{' before impl body.");
    
    ASTNode* head = NULL;
    ASTNode* current = NULL;
    
    while (!check(parser, TOKEN_RBRACE) && !check(parser, TOKEN_EOF)) {
        if (match(parser, TOKEN_FN)) {
            ASTNode* method = function_declaration(parser);
            if (head == NULL) {
                head = method;
                current = method;
            } else {
                current->next = method;
                current = method;
            }
        } else {
            error_at(parser, &parser->current, "Expect method declaration in impl block.");
            advance(parser);
        }
    }
    consume(parser, TOKEN_RBRACE, "Expect '}' after impl body.");
    
    ASTNode* node = ast_new_node(AST_IMPL, name);
    node->body = head;
    return node;
}

static ASTNode* declaration(Parser* parser) {
    if (match(parser, TOKEN_FN)) return function_declaration(parser);
    if (match(parser, TOKEN_STRUCT)) return struct_declaration(parser);
    if (match(parser, TOKEN_IMPL)) return impl_declaration(parser);
    // Global variables?
    return statement(parser); // Fallback (error usually if not fn at top level, but let's be flexible)
}

ASTNode* parse_program(Parser* parser) {
    ASTNode* program = ast_new_node(AST_PROGRAM, parser->current);
    ASTNode* current = NULL;
    
    while (parser->current.type != TOKEN_EOF) {
        ASTNode* stmt = NULL;
        if (check(parser, TOKEN_FN) || check(parser, TOKEN_LET) || check(parser, TOKEN_STRUCT) || check(parser, TOKEN_ENUM) || check(parser, TOKEN_IMPL)) {
            stmt = declaration(parser);
        } else {
            stmt = statement(parser);
        }
        
        if (program->body == NULL) {
            program->body = stmt;
            current = stmt;
        } else {
            current->next = stmt;
            current = stmt;
        }
    }
    
    return program;
}
