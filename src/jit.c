#include "jit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// Helper for debugging
void print_num(long n) {
    printf("%ld\n", n);
}

// Helper for inline printing (no newline)
void print_str(const char* s) {
    printf("%s", s);
}

void print_num_inline(long n) {
    printf("%ld", n);
}

void jit_bounds_fail(long index, long size) {
    fprintf(stderr, "\nRuntime Error: Array index out of bounds: %ld >= %ld\n", index, size);
    exit(1);
}

// Initial capacity for JIT buffer
#define INITIAL_CAPACITY (64 * 1024) // 64KB

void jit_init(JIT* jit) {
    jit->capacity = INITIAL_CAPACITY;
    jit->size = 0;
    // Allocate executable memory
    jit->code = mmap(NULL, jit->capacity, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (jit->code == MAP_FAILED) {
        perror("mmap");
        exit(1);
    }
}

void jit_free(JIT* jit) {
    munmap(jit->code, jit->capacity);
}

static void emit_byte(JIT* jit, uint8_t byte) {
    if (jit->size >= jit->capacity) {
        // Simple resize not supported with mmap easily without mremap or new mmap + memcpy
        // For this demo, we assume fixed max size or panic
        fprintf(stderr, "JIT buffer overflow\n");
        exit(1);
    }
    jit->code[jit->size++] = byte;
}

static void emit_bytes(JIT* jit, uint8_t* bytes, size_t len) {
    for (size_t i = 0; i < len; i++) {
        emit_byte(jit, bytes[i]);
    }
}

static void emit_uint32(JIT* jit, uint32_t val) {
    emit_byte(jit, val & 0xFF);
    emit_byte(jit, (val >> 8) & 0xFF);
    emit_byte(jit, (val >> 16) & 0xFF);
    emit_byte(jit, (val >> 24) & 0xFF);
}

static void emit_uint64(JIT* jit, uint64_t val) {
    emit_uint32(jit, val & 0xFFFFFFFF);
    emit_uint32(jit, val >> 32);
}

// --- x86-64 Encoding Helpers ---

// push rax: 50
static void emit_push_rax(JIT* jit) {
    emit_byte(jit, 0x50);
}

// push rbx: 53
static void emit_push_rbx(JIT* jit) {
    emit_byte(jit, 0x53);
}

// pop rax: 58
static void emit_pop_rax(JIT* jit) {
    emit_byte(jit, 0x58);
}

// pop rbx: 5B
static void emit_pop_rbx(JIT* jit) {
    emit_byte(jit, 0x5B);
}

// pop rdi: 5F
static void emit_pop_rdi(JIT* jit) {
    emit_byte(jit, 0x5F);
}

// mov rax, imm64: 48 B8 imm64
static void emit_mov_rax_imm64(JIT* jit, uint64_t val) {
    emit_byte(jit, 0x48);
    emit_byte(jit, 0xB8);
    emit_uint64(jit, val);
}

// add rax, rbx: 48 01 D8
static void emit_add_rax_rbx(JIT* jit) {
    emit_byte(jit, 0x48);
    emit_byte(jit, 0x01);
    emit_byte(jit, 0xD8);
}

// sub rax, rbx: 48 29 D8
static void emit_sub_rax_rbx(JIT* jit) {
    emit_byte(jit, 0x48);
    emit_byte(jit, 0x29);
    emit_byte(jit, 0xD8);
}

// imul rax, rbx: 48 0F AF C3
static void emit_imul_rax_rbx(JIT* jit) {
    emit_byte(jit, 0x48);
    emit_byte(jit, 0x0F);
    emit_byte(jit, 0xAF);
    emit_byte(jit, 0xC3);
}

// ret: C3
static void emit_ret(JIT* jit) {
    emit_byte(jit, 0xC3);
}

// call rel32: E8 rel32
static void emit_call(JIT* jit, void* func) {
    emit_byte(jit, 0xE8);
    // Calculate relative offset
    // Target - (NextIP)
    // NextIP = CurrentIP + 4 (size of rel32)
    uintptr_t target = (uintptr_t)func;
    uintptr_t next_ip = (uintptr_t)jit->code + jit->size + 4;
    int32_t rel = (int32_t)(target - next_ip);
    emit_uint32(jit, rel);
}

// --- Struct Table ---

typedef struct {
    char name[32];
    int offset;
} FieldDef;

typedef struct {
    char name[32];
    FieldDef fields[32];
    int field_count;
    int size; // in bytes
} StructDef;

#define MAX_STRUCTS 32
static StructDef structs[MAX_STRUCTS];
static int struct_count = 0;

static void structs_reset() {
    struct_count = 0;
}

static void structs_add(const char* name) {
    if (struct_count >= MAX_STRUCTS) {
        fprintf(stderr, "Too many structs\n");
        exit(1);
    }
    StructDef* s = &structs[struct_count++];
    strncpy(s->name, name, 31);
    s->field_count = 0;
    s->size = 0;
}

static StructDef* structs_find(const char* name) {
    for (int i = 0; i < struct_count; i++) {
        if (strcmp(structs[i].name, name) == 0) {
            return &structs[i];
        }
    }
    return NULL;
}

static void structs_add_field(StructDef* s, const char* name) {
    if (s->field_count >= 32) {
        fprintf(stderr, "Too many fields in struct %s\n", s->name);
        exit(1);
    }
    FieldDef* f = &s->fields[s->field_count++];
    strncpy(f->name, name, 31);
    f->offset = (s->field_count - 1) * 8; // 64-bit aligned
    s->size += 8;
}

static int structs_find_field_offset(StructDef* s, const char* name) {
    for (int i = 0; i < s->field_count; i++) {
        if (strcmp(s->fields[i].name, name) == 0) {
            return s->fields[i].offset;
        }
    }
    return -1;
}

// --- AST Traversal ---

// --- Symbol Table ---

typedef struct {
    char name[32];
    char type_name[32];
    int offset; // Offset from RBP (e.g., -8, -16)
    int array_size; // 0 if not array
} Local;

#define MAX_LOCALS 256
static Local locals[MAX_LOCALS];
static int local_count = 0;
static int current_stack_offset = 0; // Tracks current stack usage relative to RBP

static void locals_reset() {
    local_count = 0;
    current_stack_offset = 0;
}

static void locals_push(const char* name, const char* type) {
    if (local_count >= MAX_LOCALS) {
        fprintf(stderr, "Too many local variables\n");
        exit(1);
    }
    Local* local = &locals[local_count++];
    strncpy(local->name, name, 31);
    strncpy(local->type_name, type ? type : "unknown", 31);
    
    // Default stack allocation
    current_stack_offset -= 8;
    local->offset = current_stack_offset;
    local->array_size = 0;
    printf("DEBUG: Declared var '%s' at offset %d\n", name, current_stack_offset);
}

static void locals_push_array(const char* name, const char* type, int size) {
    if (local_count >= MAX_LOCALS) {
        fprintf(stderr, "Too many local variables\n");
        exit(1);
    }
    Local* local = &locals[local_count++];
    strncpy(local->name, name, 31);
    strncpy(local->type_name, type ? type : "unknown", 31);
    
    // Array pointer is on stack (pushed by ARRAY_LITERAL compilation)
    current_stack_offset -= 8;
    local->offset = current_stack_offset;
    local->array_size = size;
    printf("DEBUG: Declared array '%s' size %d at offset %d\n", name, size, current_stack_offset);
}

static int locals_find(const char* name) {
    for (int i = local_count - 1; i >= 0; i--) {
        if (strcmp(locals[i].name, name) == 0) {
            return locals[i].offset;
        }
    }
    return 0; // Not found
}

static const char* locals_get_type(const char* name) {
    for (int i = local_count - 1; i >= 0; i--) {
        if (strcmp(locals[i].name, name) == 0) {
            return locals[i].type_name;
        }
    }
    return "unknown";
}

static int locals_get_array_size(const char* name) {
    for (int i = local_count - 1; i >= 0; i--) {
        if (strcmp(locals[i].name, name) == 0) {
            return locals[i].array_size;
        }
    }
    return 0;
}

// --- JIT Helpers ---

// cmp rax, 0: 48 83 F8 00
static void emit_cmp_rax_0(JIT* jit) {
    emit_byte(jit, 0x48);
    emit_byte(jit, 0x83);
    emit_byte(jit, 0xF8);
    emit_byte(jit, 0x00);
}

// je rel32: 0F 84 rel32
static void emit_je(JIT* jit, int32_t rel) {
    emit_byte(jit, 0x0F);
    emit_byte(jit, 0x84);
    emit_uint32(jit, rel);
}

// jmp rel32: E9 rel32
static void emit_jmp(JIT* jit, int32_t rel) {
    emit_byte(jit, 0xE9);
    emit_uint32(jit, rel);
}

// Patching jumps
static int emit_jump_placeholder(JIT* jit) {
    emit_byte(jit, 0xE9);
    emit_uint32(jit, 0);
    return jit->size - 4;
}

static int emit_je_placeholder(JIT* jit) {
    emit_byte(jit, 0x0F);
    emit_byte(jit, 0x84);
    emit_uint32(jit, 0);
    return jit->size - 4;
}

static void patch_jump(JIT* jit, int offset) {
    // Calculate relative jump from (offset + 4) to current size
    int32_t rel = jit->size - (offset + 4);
    // Write rel to jit->code[offset]
    jit->code[offset] = rel & 0xFF;
    jit->code[offset+1] = (rel >> 8) & 0xFF;
    jit->code[offset+2] = (rel >> 16) & 0xFF;
    jit->code[offset+3] = (rel >> 24) & 0xFF;
}

// --- Call Patching ---
typedef struct {
    int offset; // Offset of the rel32 part
    char target[64];
} CallSite;

#define MAX_CALL_SITES 256
static CallSite call_sites[MAX_CALL_SITES];
static int call_site_count = 0;

static void call_sites_reset() {
    call_site_count = 0;
}

static void emit_call_deferred(JIT* jit, const char* target) {
    if (call_site_count >= MAX_CALL_SITES) {
        fprintf(stderr, "Too many call sites\n");
        exit(1);
    }
    emit_byte(jit, 0xE8);
    
    CallSite* cs = &call_sites[call_site_count++];
    cs->offset = jit->size; // Offset of the rel32 part
    strncpy(cs->target, target, 63);
    
    emit_uint32(jit, 0); // Placeholder
}

// --- AST Traversal ---

static void compile_expression(JIT* jit, ASTNode* node) {
    if (!node) return;
    
    switch (node->type) {
        case AST_LITERAL:
            if (node->token.type == TOKEN_NUMBER) {
                emit_mov_rax_imm64(jit, atoi(node->token.start));
                emit_push_rax(jit);
            } else if (node->token.type == TOKEN_STRING) {
                char* str = malloc(node->token.length - 1);
                memcpy(str, node->token.start + 1, node->token.length - 2);
                str[node->token.length - 2] = '\0';
                emit_mov_rax_imm64(jit, (uint64_t)str);
                emit_push_rax(jit);
            }
            break;
        case AST_VARIABLE:
            {
                char name[32];
                int len = node->token.length < 31 ? node->token.length : 31;
                strncpy(name, node->token.start, len);
                name[len] = '\0';
                
                int offset = locals_find(name);
                if (offset != 0) {
                    // mov rax, [rbp + offset]
                    // 48 8B 45 offset (byte) or 48 8B 85 offset (dword)
                    // Since offset is likely small negative, use byte offset if fits?
                    // For simplicity, let's use dword offset: 48 8B 85 ...
                    emit_byte(jit, 0x48);
                    emit_byte(jit, 0x8B);
                    emit_byte(jit, 0x85);
                    emit_uint32(jit, offset);
                    emit_push_rax(jit);
                } else {
                    fprintf(stderr, "Undefined variable: %s\n", name);
                    exit(1);
                }
            }
            break;
        case AST_ASSIGNMENT:
            {
                // Check if it's a complex assignment (array or member)
                if (node->left) {
                    if (node->left->type == AST_INDEX_EXPR) {
                        // arr[i] = value
                        compile_expression(jit, node->right); // Push Value
                        
                        ASTNode* indexNode = node->left;
                        compile_expression(jit, indexNode->left); // Push Array Address
                        compile_expression(jit, indexNode->right); // Push Index
                        
                        emit_pop_rbx(jit); // Index
                        emit_pop_rax(jit); // Array Address
                        
                        // Bounds checking
                        if (indexNode->left->type == AST_VARIABLE) {
                            char name[32];
                            int len = indexNode->left->token.length < 31 ? indexNode->left->token.length : 31;
                            strncpy(name, indexNode->left->token.start, len);
                            name[len] = '\0';
                            
                            int size = locals_get_array_size(name);
                            if (size > 0) {
                                // Emit runtime check
                                emit_byte(jit, 0x48); emit_byte(jit, 0x81); emit_byte(jit, 0xFB); emit_uint32(jit, size); // cmp rbx, size
                                emit_byte(jit, 0x72); emit_byte(jit, 28); // jb .ok (skip 28 bytes)
                                
                                // Fail
                                emit_byte(jit, 0x48); emit_byte(jit, 0x89); emit_byte(jit, 0xDF); // mov rdi, rbx
                                emit_mov_rax_imm64(jit, size);
                                emit_byte(jit, 0x48); emit_byte(jit, 0x89); emit_byte(jit, 0xC6); // mov rsi, rax
                                emit_mov_rax_imm64(jit, (uint64_t)jit_bounds_fail);
                                emit_byte(jit, 0xFF); emit_byte(jit, 0xD0);
                            }
                        }
                        
                        // Calc address: rax - rbx * 8
                        emit_byte(jit, 0x48); emit_byte(jit, 0x6B); emit_byte(jit, 0xDB); emit_byte(jit, 0x08); // imul rbx, 8
                        emit_byte(jit, 0x48); emit_byte(jit, 0x29); emit_byte(jit, 0xD8); // sub rax, rbx
                        
                        emit_pop_rbx(jit); // Value
                        
                        // mov [rax], rbx
                        emit_byte(jit, 0x48);
                        emit_byte(jit, 0x89);
                        emit_byte(jit, 0x18);
                        
                        // Push result (assignment evaluates to value)
                        emit_byte(jit, 0x53); // push rbx
                        
                    } else if (node->left->type == AST_MEMBER_ACCESS) {
                         // obj.field = value
                         compile_expression(jit, node->right); // Push Value
                         compile_expression(jit, node->left->left); // Push Object Ptr
                         
                         // Determine type and offset
                         const char* type_name = "unknown";
                         if (node->left->left->type == AST_VARIABLE) {
                             char name[32];
                             int len = node->left->left->token.length < 31 ? node->left->left->token.length : 31;
                             strncpy(name, node->left->left->token.start, len);
                             name[len] = '\0';
                             type_name = locals_get_type(name);
                         }
                         
                         StructDef* s = structs_find(type_name);
                         if (!s) {
                             fprintf(stderr, "Unknown type for member assignment: %s\n", type_name);
                             exit(1);
                         }
                         
                         char member[32];
                         int len = node->left->right->token.length < 31 ? node->left->right->token.length : 31;
                         strncpy(member, node->left->right->token.start, len);
                         member[len] = '\0';
                         
                         int offset = structs_find_field_offset(s, member);
                         if (offset == -1) {
                             fprintf(stderr, "Unknown field: %s\n", member);
                             exit(1);
                         }
                         
                         emit_pop_rax(jit); // Object Ptr
                         emit_pop_rbx(jit); // Value
                         
                         // mov [rax + offset], rbx
                         emit_byte(jit, 0x48);
                         emit_byte(jit, 0x89);
                         emit_byte(jit, 0x98);
                         emit_uint32(jit, offset);
                         
                         emit_byte(jit, 0x53); // push rbx
                    }
                } else {
                    // Simple variable assignment
                    compile_expression(jit, node->right);
                    // Result is on stack.
                    // Find variable
                    char name[32];
                    int len = node->token.length < 31 ? node->token.length : 31;
                    strncpy(name, node->token.start, len);
                    name[len] = '\0';
                    
                    int offset = locals_find(name);
                    if (offset != 0) {
                        // Peek value
                        emit_byte(jit, 0x48); emit_byte(jit, 0x8B); emit_byte(jit, 0x04); emit_byte(jit, 0x24);
                        
                        // mov [rbp + offset], rax
                        emit_byte(jit, 0x48); emit_byte(jit, 0x89); emit_byte(jit, 0x85); emit_uint32(jit, offset);
                    } else {
                        fprintf(stderr, "Undefined variable: %s\n", name);
                        exit(1);
                    }
                }
            }
            break;
        case AST_BINARY_EXPR:
            compile_expression(jit, node->left);
            compile_expression(jit, node->right);
            emit_pop_rbx(jit); // Right
            emit_pop_rax(jit); // Left
            
            if (node->token.type == TOKEN_PLUS) {
                emit_add_rax_rbx(jit);
            } else if (node->token.type == TOKEN_MINUS) {
                emit_sub_rax_rbx(jit);
            } else if (node->token.type == TOKEN_STAR) {
                emit_imul_rax_rbx(jit);
            } else if (node->token.type == TOKEN_GT) {
                // cmp rax, rbx
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x39);
                emit_byte(jit, 0xD8);
                // setg al
                emit_byte(jit, 0x0F);
                emit_byte(jit, 0x9F);
                emit_byte(jit, 0xC0);
                // movzx rax, al
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x0F);
                emit_byte(jit, 0xB6);
                emit_byte(jit, 0xC0);
            } else if (node->token.type == TOKEN_LT) {
                // cmp rax, rbx
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x39);
                emit_byte(jit, 0xD8);
                // setl al
                emit_byte(jit, 0x0F);
                emit_byte(jit, 0x9C);
                emit_byte(jit, 0xC0);
                // movzx rax, al
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x0F);
                emit_byte(jit, 0xB6);
                emit_byte(jit, 0xC0);
            } else if (node->token.type == TOKEN_PERCENT) {
                // Modulo: rax % rbx
                // idiv rbx (result in rdx)
                emit_byte(jit, 0x48); // xor rdx, rdx (clear rdx for division)
                emit_byte(jit, 0x31);
                emit_byte(jit, 0xD2);
                emit_byte(jit, 0x48); // cqo (sign extend rax to rdx:rax)
                emit_byte(jit, 0x99);
                emit_byte(jit, 0x48); // idiv rbx
                emit_byte(jit, 0xF7);
                emit_byte(jit, 0xFB);
                emit_byte(jit, 0x48); // mov rax, rdx (remainder)
                emit_byte(jit, 0x89);
                emit_byte(jit, 0xD0);
            } else if (node->token.type == TOKEN_EQ_EQ) {
                // Equality: rax == rbx
                emit_byte(jit, 0x48); // cmp rax, rbx
                emit_byte(jit, 0x39);
                emit_byte(jit, 0xD8);
                emit_byte(jit, 0x0F); // sete al
                emit_byte(jit, 0x94);
                emit_byte(jit, 0xC0);
                emit_byte(jit, 0x48); // movzx rax, al
                emit_byte(jit, 0x0F);
                emit_byte(jit, 0xB6);
                emit_byte(jit, 0xC0);
            } else if (node->token.type == TOKEN_BANG_EQ) {
                // Not equal: rax != rbx
                emit_byte(jit, 0x48); // cmp rax, rbx
                emit_byte(jit, 0x39);
                emit_byte(jit, 0xD8);
                emit_byte(jit, 0x0F); // setne al
                emit_byte(jit, 0x95);
                emit_byte(jit, 0xC0);
                emit_byte(jit, 0x48); // movzx rax, al
                emit_byte(jit, 0x0F);
                emit_byte(jit, 0xB6);
                emit_byte(jit, 0xC0);
            } else if (node->token.type == TOKEN_AND_AND) {
                // Logical AND: rax && rbx
                // Convert to boolean: if (rax != 0 && rbx != 0) then 1 else 0
                emit_byte(jit, 0x48); // test rax, rax
                emit_byte(jit, 0x85);
                emit_byte(jit, 0xC0);
                emit_byte(jit, 0x0F); // setnz al
                emit_byte(jit, 0x95);
                emit_byte(jit, 0xC0);
                emit_byte(jit, 0x48); // test rbx, rbx
                emit_byte(jit, 0x85);
                emit_byte(jit, 0xDB);
                emit_byte(jit, 0x0F); // setnz bl
                emit_byte(jit, 0x95);
                emit_byte(jit, 0xC3);
                emit_byte(jit, 0x20); // and al, bl
                emit_byte(jit, 0xD8);
                emit_byte(jit, 0x48); // movzx rax, al
                emit_byte(jit, 0x0F);
                emit_byte(jit, 0xB6);
                emit_byte(jit, 0xC0);
            } else if (node->token.type == TOKEN_OR_OR) {
                // Logical OR: rax || rbx
                // Convert to boolean: if (rax != 0 || rbx != 0) then 1 else 0
                emit_byte(jit, 0x48); // test rax, rax
                emit_byte(jit, 0x85);
                emit_byte(jit, 0xC0);
                emit_byte(jit, 0x0F); // setnz al
                emit_byte(jit, 0x95);
                emit_byte(jit, 0xC0);
                emit_byte(jit, 0x48); // test rbx, rbx
                emit_byte(jit, 0x85);
                emit_byte(jit, 0xDB);
                emit_byte(jit, 0x0F); // setnz bl
                emit_byte(jit, 0x95);
                emit_byte(jit, 0xC3);
                emit_byte(jit, 0x08); // or al, bl
                emit_byte(jit, 0xD8);
                emit_byte(jit, 0x48); // movzx rax, al
                emit_byte(jit, 0x0F);
                emit_byte(jit, 0xB6);
                emit_byte(jit, 0xC0);
            }
            // TODO: Other operators
            emit_push_rax(jit);
            break;
        case AST_ARRAY_LITERAL:
            {
                // [1, 2, 3]
                // Push elements in order.
                // Address of array is address of first element.
                // But wait, if we push 1, 2, 3. Stack: [1, 2, 3].
                // 1 is at high address, 3 is at low address (stack grows down).
                // So &arr[0] is the highest address.
                // We want to return the address of the first element.
                // But we need to keep them on the stack.
                // So we push them, then we push the address of the first one.
                
                // We need to know where the first element is.
                // It will be at current_stack_offset - 8 (after first push).
                int start_offset = current_stack_offset - 8;
                
                if (node->args) {
                    for (int i = 0; i < node->arg_count; i++) {
                        compile_expression(jit, node->args[i]);
                        // Track stack usage for array elements so they are cleaned up
                        current_stack_offset -= 8;
                    }
                }
                
                // Now we need to push the address of the array.
                // Address = RBP + start_offset.
                // lea rax, [rbp + start_offset]
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x8D);
                emit_byte(jit, 0x85);
                emit_uint32(jit, start_offset);
                emit_push_rax(jit);
            }
            break;
        case AST_INDEX_EXPR:
            {
                // arr[i]
                compile_expression(jit, node->left); // Pushes array address
                compile_expression(jit, node->right); // Pushes index
                
                emit_pop_rbx(jit); // Index
                emit_pop_rax(jit); // Address
                
                // Bounds checking
                // Try to find array size if left is a variable
                if (node->left->type == AST_VARIABLE) {
                    char name[32];
                    int len = node->left->token.length < 31 ? node->left->token.length : 31;
                    strncpy(name, node->left->token.start, len);
                    name[len] = '\0';
                    
                    int size = locals_get_array_size(name);
                    if (size > 0) {
                        // Emit runtime check
                        // cmp rbx, size
                        emit_byte(jit, 0x48);
                        emit_byte(jit, 0x81); // cmp rbx, imm32
                        emit_byte(jit, 0xFB);
                        emit_uint32(jit, size);
                        
                        // jl .ok (signed check, handles negative too if we check < 0 separately)
                        // Actually use jae (unsigned >=) to catch negative (which become large unsigned) and >= size
                        // jae .fail
                        
                        // We need to jump over the fail call.
                        // jb .ok (unsigned <)
                        emit_byte(jit, 0x72); // jb rel8
                        emit_byte(jit, 28);   // Jump over 28 bytes of fail code
                        
                        // Fail code
                        // mov rdi, rbx (index)
                        emit_byte(jit, 0x48); emit_byte(jit, 0x89); emit_byte(jit, 0xDF);
                        // mov rsi, size
                        emit_mov_rax_imm64(jit, size);
                        emit_byte(jit, 0x48); emit_byte(jit, 0x89); emit_byte(jit, 0xC6); // mov rsi, rax
                        
                        // call jit_bounds_fail
                        emit_mov_rax_imm64(jit, (uint64_t)jit_bounds_fail);
                        emit_byte(jit, 0xFF); emit_byte(jit, 0xD0);
                        
                        // .ok:
                    }
                }
                
                // Element address = Address - Index * 8
                // sub rax, rbx * 8
                // imul rbx, 8
                // sub rax, rbx
                
                // imul rbx, 8
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x6B);
                emit_byte(jit, 0xDB);
                emit_byte(jit, 0x08);
                
                // sub rax, rbx
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x29);
                emit_byte(jit, 0xD8);
                
                // Load value: mov rax, [rax]
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x8B);
                emit_byte(jit, 0x00);
                
                emit_push_rax(jit);
            }
            break;
        case AST_CALL_EXPR:
            if (node->token.length == 5 && strncmp(node->token.start, "print", 5) == 0) {
                // Support multiple arguments
                if (node->args && node->arg_count > 0) {
                    for (int i = 0; i < node->arg_count; i++) {
                        compile_expression(jit, node->args[i]);
                        emit_pop_rdi(jit); // Arg in RDI
                        
                        // Detect type: if it's a string literal, use print_str, otherwise use print_num_inline
                        if (node->args[i]->type == AST_LITERAL && 
                            node->args[i]->token.type == TOKEN_STRING) {
                            // String - use print_str (no newline)
                            emit_mov_rax_imm64(jit, (uint64_t)print_str);
                        } else {
                            // Number - use print_num_inline (no newline)
                            emit_mov_rax_imm64(jit, (uint64_t)print_num_inline);
                        }
                        
                        // Call RAX: FF D0
                        emit_byte(jit, 0xFF);
                        emit_byte(jit, 0xD0);
                    }
                    
                    // Add newline at the end
                    // Call putchar('\n')
                    emit_mov_rax_imm64(jit, 10); // '\n'
                    emit_push_rax(jit);
                    emit_pop_rdi(jit);
                    emit_mov_rax_imm64(jit, (uint64_t)putchar);
                    emit_byte(jit, 0xFF);
                    emit_byte(jit, 0xD0);
                    
                    emit_mov_rax_imm64(jit, 0); // Return 0
                    emit_push_rax(jit);
                }
            } else if (node->token.length == 9 && strncmp(node->token.start, "print_num", 9) == 0) {
                if (node->args && node->arg_count > 0) {
                    compile_expression(jit, node->args[0]);
                    emit_pop_rdi(jit); // Arg 1 in RDI
                    
                    emit_mov_rax_imm64(jit, (uint64_t)print_num);
                    emit_byte(jit, 0xFF);
                    emit_byte(jit, 0xD0);
                    
                    emit_mov_rax_imm64(jit, 0);
                    emit_push_rax(jit);
                }
            } else {
                // Generic function call with arguments
                char name[32];
                int len = node->token.length < 31 ? node->token.length : 31;
                strncpy(name, node->token.start, len);
                name[len] = '\0';
                
                // Compile arguments and place them in registers
                // x86-64 calling convention: RDI, RSI, RDX, RCX, R8, R9
                if (node->args && node->arg_count > 0) {
                    // Compile all arguments first (they'll be on stack)
                    for (int i = 0; i < node->arg_count && i < 6; i++) {
                        compile_expression(jit, node->args[i]);
                    }
                    
                    // Pop arguments into registers in reverse order
                    for (int i = node->arg_count - 1; i >= 0 && i < 6; i--) {
                        if (i == 0) {
                            emit_pop_rdi(jit); // First arg in RDI
                        } else if (i == 1) {
                            // pop rsi: 5E
                            emit_byte(jit, 0x5E);
                        } else if (i == 2) {
                            // pop rdx: 5A
                            emit_byte(jit, 0x5A);
                        } else if (i == 3) {
                            // pop rcx: 59
                            emit_byte(jit, 0x59);
                        } else if (i == 4) {
                            // pop r8: 41 58
                            emit_byte(jit, 0x41);
                            emit_byte(jit, 0x58);
                        } else if (i == 5) {
                            // pop r9: 41 59
                            emit_byte(jit, 0x41);
                            emit_byte(jit, 0x59);
                        }
                    }
                }
                
                emit_call_deferred(jit, name);
                emit_push_rax(jit); // Return value
            }
            break;
        case AST_NEW_EXPR:
            {
                char name[32];
                int len = node->token.length < 31 ? node->token.length : 31;
                strncpy(name, node->token.start, len);
                name[len] = '\0';
                
                StructDef* s = structs_find(name);
                if (!s) {
                    fprintf(stderr, "Undefined struct: %s\n", name);
                    exit(1);
                }
                
                // malloc(s->size)
                emit_mov_rax_imm64(jit, s->size);
                emit_push_rax(jit);
                emit_pop_rdi(jit); // Arg 1
                
                emit_mov_rax_imm64(jit, (uint64_t)malloc);
                emit_byte(jit, 0xFF); emit_byte(jit, 0xD0); // call rax
                
                emit_push_rax(jit);
            }
            break;
        case AST_MEMBER_ACCESS:
            {
                // Compile left (object)
                compile_expression(jit, node->left);
                // Object ptr is on stack.
                
                // Determine type
                const char* type_name = "unknown";
                if (node->left->type == AST_VARIABLE) {
                    char name[32];
                    int len = node->left->token.length < 31 ? node->left->token.length : 31;
                    strncpy(name, node->left->token.start, len);
                    name[len] = '\0';
                    type_name = locals_get_type(name);
                }
                
                StructDef* s = structs_find(type_name);
                if (!s) {
                    fprintf(stderr, "Unknown type for member access: %s\n", type_name);
                    exit(1);
                }
                
                char member[32];
                int len = node->right->token.length < 31 ? node->right->token.length : 31;
                strncpy(member, node->right->token.start, len);
                member[len] = '\0';
                
                int offset = structs_find_field_offset(s, member);
                if (offset == -1) {
                    fprintf(stderr, "Unknown field: %s in struct %s\n", member, type_name);
                    exit(1);
                }
                
                emit_pop_rax(jit); // Object ptr
                
                // mov rax, [rax + offset]
                // 48 8B 80 offset (dword)
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x8B);
                emit_byte(jit, 0x80);
                emit_uint32(jit, offset);
                
                emit_push_rax(jit);
            }
            break;
        case AST_METHOD_CALL:
            {
                // left.method(args)
                compile_expression(jit, node->left); // Push self
                // Self is on stack (and in RAX from compile_expression, but pushed).
                // We need self in RDI for the call.
                // But we also need to preserve it if we have other args?
                // System V ABI: RDI, RSI, RDX, RCX, R8, R9.
                // My compiler currently only supports 1 arg in RDI for print/print_num.
                // I should support more args or just 1 for now.
                // Let's assume 1 arg (self) + maybe others?
                // For now, let's just support 'self' as single arg or handle args poorly.
                
                // Determine type
                const char* type_name = "unknown";
                if (node->left->type == AST_VARIABLE) {
                    char name[32];
                    int len = node->left->token.length < 31 ? node->left->token.length : 31;
                    strncpy(name, node->left->token.start, len);
                    name[len] = '\0';
                    type_name = locals_get_type(name);
                } else if (node->left->type == AST_NEW_EXPR) {
                     char name[32];
                     int len = node->left->token.length < 31 ? node->left->token.length : 31;
                     strncpy(name, node->left->token.start, len);
                     name[len] = '\0';
                     type_name = name; // new Vector3 -> type is Vector3
                }
                
                char method[32];
                int len = node->token.length < 31 ? node->token.length : 31;
                strncpy(method, node->token.start, len);
                method[len] = '\0';
                
                // Mangled name: Struct_Method
                char mangled[64];
                snprintf(mangled, 64, "%s_%s", type_name, method);
                
                // Compile args (pushed after self)
                // Wait, if I push args, they are on stack.
                // I need to pop them into registers.
                // Self is already on stack (pushed by compile_expression(left)).
                
                // If I have args:
                // arg1, arg2...
                // Calling convention: RDI (self), RSI (arg1), RDX (arg2)...
                
                // Currently 'self' is on stack.
                // Compile args.
                if (node->args) {
                    for (int i = 0; i < node->arg_count; i++) {
                        compile_expression(jit, node->args[i]);
                    }
                }
                
                // Now stack has: [Self, Arg1, Arg2...]
                // Pop in reverse order to registers.
                // Only support 1 arg + self for now?
                // Or just Self.
                
                if (node->arg_count > 0) {
                     // Pop last arg
                     emit_pop_rax(jit);
                     // Move to RSI?
                     // emit_mov_rsi_rax? I don't have it.
                     // Hack: only support 0 args for now (just self).
                     fprintf(stderr, "Method args not fully supported yet\n");
                }
                
                emit_pop_rdi(jit); // Pop self into RDI
                
                emit_call_deferred(jit, mangled);
                
                emit_push_rax(jit); // Return value
            }
            break;
        default:
            break;
    }
}

static void emit_epilogue(JIT* jit) {
    // Restore RSP to RBP-8 (where RBX is)
    // lea rsp, [rbp - 8]
    emit_byte(jit, 0x48);
    emit_byte(jit, 0x8D);
    emit_byte(jit, 0x65);
    emit_byte(jit, 0xF8);
    
    // pop rbx
    emit_byte(jit, 0x5B);
    // pop rbp
    emit_byte(jit, 0x5D);
    emit_ret(jit);
}

static void compile_statement(JIT* jit, ASTNode* node) {
    if (!node) return;
    
    switch (node->type) {
        case AST_EXPR_STMT:
            compile_expression(jit, node->left);
            emit_pop_rax(jit); // Discard result
            break;
        case AST_ASSIGNMENT:
            // Check if it's member assignment: obj.field = expr
            if (node->left && node->left->type == AST_MEMBER_ACCESS) {
                // Compile right side
                compile_expression(jit, node->right);
                // Value on stack.
                
                // Compile object ptr
                compile_expression(jit, node->left->left);
                // Object ptr on stack.
                
                // Determine type
                const char* type_name = "unknown";
                if (node->left->left->type == AST_VARIABLE) {
                    char name[32];
                    int len = node->left->left->token.length < 31 ? node->left->left->token.length : 31;
                    strncpy(name, node->left->left->token.start, len);
                    name[len] = '\0';
                    type_name = locals_get_type(name);
                }
                
                StructDef* s = structs_find(type_name);
                if (!s) {
                    fprintf(stderr, "Unknown type for assignment: %s\n", type_name);
                    exit(1);
                }
                
                char member[32];
                int len = node->left->right->token.length < 31 ? node->left->right->token.length : 31;
                strncpy(member, node->left->right->token.start, len);
                member[len] = '\0';
                
                int offset = structs_find_field_offset(s, member);
                
                emit_pop_rax(jit); // Object ptr
                emit_pop_rbx(jit); // Value
                
                // mov [rax + offset], rbx
                // 48 89 98 offset (dword)
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x89);
                emit_byte(jit, 0x98);
                emit_uint32(jit, offset);
                
                // Assignment returns value?
                emit_push_rbx(jit); // Push value back? Or discard?
                // compile_statement pops it.
            } else if (node->left && node->left->type == AST_INDEX_EXPR) {
                // Array element assignment: arr[i] = value
                // Compile right side (value)
                compile_expression(jit, node->right);
                // Value on stack
                
                // Compile array address
                compile_expression(jit, node->left->left);
                // Array address on stack
                
                // Compile index
                compile_expression(jit, node->left->right);
                // Index on stack
                
                // Stack: [value, array_addr, index]
                emit_pop_rbx(jit); // Index
                emit_pop_rax(jit); // Array address
                
                // Calculate element address: array_addr - index * 8
                // imul rbx, 8
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x6B);
                emit_byte(jit, 0xDB);
                emit_byte(jit, 0x08);
                
                // sub rax, rbx
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x29);
                emit_byte(jit, 0xD8);
                
                // Pop value into RBX
                emit_pop_rbx(jit); // Value
                
                // Store: mov [rax], rbx
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x89);
                emit_byte(jit, 0x18);
                
                emit_push_rbx(jit); // Push value back
            } else {
                compile_expression(jit, node);
            }
            emit_pop_rax(jit); // Discard result
            break;
        case AST_VAR_DECL:
            {
                // let x = expr;
                if (node->right) {
                    compile_expression(jit, node->right);
                } else {
                    emit_mov_rax_imm64(jit, 0);
                    emit_push_rax(jit);
                }
                // Value is now on stack.
                // Register variable.
                char name[32];
                int len = node->token.length < 31 ? node->token.length : 31;
                strncpy(name, node->token.start, len);
                name[len] = '\0';
                
                char inferred_type[32] = "unknown";
                int array_size = 0;
                
                if (node->data_type && strcmp(node->data_type, "unknown") != 0) {
                    strncpy(inferred_type, node->data_type, 31);
                } else if (node->right && node->right->type == AST_NEW_EXPR) {
                    int tlen = node->right->token.length < 31 ? node->right->token.length : 31;
                    strncpy(inferred_type, node->right->token.start, tlen);
                    inferred_type[tlen] = '\0';
                } else if (node->right && node->right->type == AST_ARRAY_LITERAL) {
                    strncpy(inferred_type, "array", 31);
                    array_size = node->right->arg_count;
                }
                
                if (array_size > 0) {
                    locals_push_array(name, inferred_type, array_size);
                } else {
                    locals_push(name, inferred_type);
                }
            }
            break;
        case AST_BLOCK:
            {
                int saved_local_count = local_count;
                int saved_stack_offset = current_stack_offset;
                
                ASTNode* stmt = node->body;
                while (stmt) {
                    compile_statement(jit, stmt);
                    stmt = stmt->next;
                }
                
                // Restore locals
                local_count = saved_local_count;
                
                // Restore stack
                int diff = saved_stack_offset - current_stack_offset;
                if (diff > 0) {
                    if (diff <= 127) {
                        emit_byte(jit, 0x48);
                        emit_byte(jit, 0x83);
                        emit_byte(jit, 0xC4);
                        emit_byte(jit, diff);
                    } else {
                        emit_byte(jit, 0x48);
                        emit_byte(jit, 0x81);
                        emit_byte(jit, 0xC4);
                        emit_uint32(jit, diff);
                    }
                }
                current_stack_offset = saved_stack_offset;
            }
            break;
        case AST_IF_STMT:
            {
                compile_expression(jit, node->condition);
                emit_pop_rax(jit);
                emit_cmp_rax_0(jit);
                
                int else_jump = emit_je_placeholder(jit);
                
                compile_statement(jit, node->then_branch);
                
                int end_jump = emit_jump_placeholder(jit);
                
                patch_jump(jit, else_jump);
                
                if (node->else_branch) {
                    compile_statement(jit, node->else_branch);
                }
                
                patch_jump(jit, end_jump);
            }
            break;
        case AST_WHILE_STMT:
            {
                int loop_start = jit->size;
                
                compile_expression(jit, node->condition);
                emit_pop_rax(jit);
                emit_cmp_rax_0(jit);
                
                int exit_jump = emit_je_placeholder(jit);
                
                compile_statement(jit, node->body);
                
                // Jump back to start
                // rel = target - (current + 5)
                int32_t rel = loop_start - (jit->size + 5);
                emit_byte(jit, 0xE9);
                emit_uint32(jit, rel);
                
                patch_jump(jit, exit_jump);
            }
            break;
        case AST_FOR_STMT:
            {
                // for (init; condition; increment) { body }
                // Compile initializer
                if (node->left) {
                    compile_statement(jit, node->left);
                }
                
                int loop_start = jit->size;
                
                // Compile condition
                if (node->condition) {
                    compile_expression(jit, node->condition);
                    emit_pop_rax(jit);
                    emit_cmp_rax_0(jit);
                    
                    int exit_jump = emit_je_placeholder(jit);
                    
                    // Compile body
                    compile_statement(jit, node->body);
                    
                    // Compile increment
                    if (node->right) {
                        compile_expression(jit, node->right);
                        emit_pop_rax(jit); // Discard increment result
                    }
                    
                    // Jump back to condition
                    int32_t rel = loop_start - (jit->size + 5);
                    emit_byte(jit, 0xE9);
                    emit_uint32(jit, rel);
                    
                    patch_jump(jit, exit_jump);
                } else {
                    // Infinite loop if no condition
                    compile_statement(jit, node->body);
                    
                    if (node->right) {
                        compile_expression(jit, node->right);
                        emit_pop_rax(jit);
                    }
                    
                    int32_t rel = loop_start - (jit->size + 5);
                    emit_byte(jit, 0xE9);
                    emit_uint32(jit, rel);
                }
            }
            break;
        case AST_RETURN_STMT:
             if (node->left) {
                 compile_expression(jit, node->left);
                 emit_pop_rax(jit); // Result in RAX
             } else {
                 emit_mov_rax_imm64(jit, 0);
             }
             emit_epilogue(jit);
             break;
        default:
            break;
    }
}



// Global funcs table for method lookup
typedef struct {
    char name[64]; // Increased size for mangled names
    int call_patch_offset;
    int func_start_offset;
} FuncInfo;

#define MAX_FUNCS 64
static FuncInfo funcs[MAX_FUNCS];
static int func_count = 0;

void jit_compile(JIT* jit, ASTNode* program) {
    locals_reset();
    structs_reset();
    call_sites_reset();
    func_count = 0;
    
    // Prologue for the main driver
    // push rbp
    emit_byte(jit, 0x55);
    // mov rbp, rsp
    emit_byte(jit, 0x48);
    emit_byte(jit, 0x89);
    emit_byte(jit, 0xE5);
    // push rbx (callee-saved)
    emit_byte(jit, 0x53);
    // sub rsp, 8 (align stack to 16 bytes)
    emit_byte(jit, 0x48);
    emit_byte(jit, 0x83);
    emit_byte(jit, 0xEC);
    emit_byte(jit, 0x08);
    
    // Base stack offset: -16 (after RBX and align)
    current_stack_offset = -16;
    
    // --- Pass 0: Register Structs ---
    ASTNode* current = program->body;
    while (current) {
        if (current->type == AST_STRUCT_DECL) {
            char name[32];
            int len = current->token.length < 31 ? current->token.length : 31;
            strncpy(name, current->token.start, len);
            name[len] = '\0';
            
            structs_add(name);
            StructDef* s = structs_find(name);
            
            ASTNode* field = current->body;
            while (field) {
                char fname[32];
                int flen = field->token.length < 31 ? field->token.length : 31;
                strncpy(fname, field->token.start, flen);
                fname[flen] = '\0';
                structs_add_field(s, fname);
                field = field->next;
            }
        }
        current = current->next;
    }

    // --- Pass 1: Generate Driver Code (Calls to all functions) ---
    /*
    typedef struct {
        char name[32];
        int call_patch_offset; // Offset in JIT code where the CALL rel32 starts
        int func_start_offset; // Offset in JIT code where the function body starts
    } FuncInfo;
    
    #define MAX_FUNCS 64
    FuncInfo funcs[MAX_FUNCS];
    int func_count = 0;
    */
    // Moved funcs to global
    
    current = program->body;
    while (current) {
        if (current->type == AST_FUNCTION) {
            if (func_count >= MAX_FUNCS) {
                fprintf(stderr, "Too many functions\n");
                exit(1);
            }
            
            // Store name
            int len = current->token.length < 63 ? current->token.length : 63;
            strncpy(funcs[func_count].name, current->token.start, len);
            funcs[func_count].name[len] = '\0';
            
            // Emit call placeholder
            // call rel32 (E8 xx xx xx xx)
            emit_byte(jit, 0xE8);
            funcs[func_count].call_patch_offset = jit->size;
            emit_uint32(jit, 0); // Placeholder
            
            func_count++;
        }
        current = current->next;
    }
    
    // Epilogue for driver
    emit_epilogue(jit);
    
    // --- Pass 2: Compile Function Bodies ---
    
    current = program->body;
    while (current) {
        if (current->type == AST_FUNCTION) {
            // Find which function this is
            char name[32];
            int len = current->token.length < 31 ? current->token.length : 31;
            strncpy(name, current->token.start, len);
            name[len] = '\0';
            
            int func_idx = -1;
            for (int i = 0; i < func_count; i++) {
                if (strcmp(funcs[i].name, name) == 0 && funcs[i].func_start_offset == 0) {
                    func_idx = i;
                    break;
                }
            }
            
            if (func_idx != -1) {
                // Record start offset
                funcs[func_idx].func_start_offset = jit->size;
                
                // Compile function body
                // Note: Functions need their own prologue/epilogue if they are to be called properly.
                // But for now, our compile_statement(AST_BLOCK) handles locals but not full prologue.
                // Let's add a mini-prologue for functions to handle RBP if needed, 
                // or rely on the fact that we are just jumping in.
                // Wait, if we use 'call', we push return address.
                // So we MUST have a prologue to save RBP.
                
                // Function Prologue
                emit_byte(jit, 0x55);         // push rbp
                emit_byte(jit, 0x48);         // mov rbp, rsp
                emit_byte(jit, 0x89);
                emit_byte(jit, 0xE5);
                
                // We might need to save RBX if we use it?
                // compile_statement uses RBX for binary ops, so yes.
                emit_byte(jit, 0x53);         // push rbx
                
                // Align stack?
                // If we push RBX (8 bytes), and we were 16-byte aligned before call.
                // Call pushes 8 bytes (ret addr). Stack is misaligned by 8.
                // Push RBP (8 bytes). Stack aligned.
                // Push RBX (8 bytes). Stack misaligned by 8.
                // So sub rsp, 8.
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x83);
                emit_byte(jit, 0xEC);
                emit_byte(jit, 0x08);
                
                // Reset locals for this function
                locals_reset();
                current_stack_offset = -16; // Match the offset after prologue
                
                // Handle function parameters
                // x86-64 calling convention: RDI, RSI, RDX, RCX, R8, R9 for first 6 args
                // We need to push them onto the stack as local variables
                if (current->param_count > 0) {
                    // Register codes for parameter passing
                    uint8_t param_regs[] = {0x57, 0x56, 0x52, 0x51, 0x50, 0x51}; // push rdi, rsi, rdx, rcx, r8, r9
                    // Actually: push rdi=0x57, push rsi=0x56, push rdx=0x52, push rcx=0x51
                    // For R8, R9 we need REX prefix: 41 50 (push r8), 41 51 (push r9)
                    
                    for (int i = 0; i < current->param_count && i < 6; i++) {
                        // Push parameter register onto stack
                        if (i == 0) {
                            emit_byte(jit, 0x57); // push rdi
                        } else if (i == 1) {
                            emit_byte(jit, 0x56); // push rsi
                        } else if (i == 2) {
                            emit_byte(jit, 0x52); // push rdx
                        } else if (i == 3) {
                            emit_byte(jit, 0x51); // push rcx
                        } else if (i == 4) {
                            emit_byte(jit, 0x41); // REX.B prefix
                            emit_byte(jit, 0x50); // push r8
                        } else if (i == 5) {
                            emit_byte(jit, 0x41); // REX.B prefix
                            emit_byte(jit, 0x51); // push r9
                        }
                        
                        // Register this as a local variable
                        char param_name[32];
                        int plen = current->params[i]->token.length < 31 ? current->params[i]->token.length : 31;
                        strncpy(param_name, current->params[i]->token.start, plen);
                        param_name[plen] = '\0';
                        
                        const char* param_type = current->params[i]->data_type ? current->params[i]->data_type : "i32";
                        locals_push(param_name, param_type);
                    }
                }
                
                compile_statement(jit, current->body);
                
                // Function Epilogue (if not already returned)
                // We need to ensure we return.
                // If the user didn't write return, we add one.
                // But compile_statement(AST_BLOCK) just runs instructions.
                // We need an explicit return here just in case.
                
                // Restore stack (add 8)
                emit_byte(jit, 0x48);
                emit_byte(jit, 0x83);
                emit_byte(jit, 0xC4);
                emit_byte(jit, 0x08);
                
                emit_byte(jit, 0x5B);         // pop rbx
                emit_byte(jit, 0x5D);         // pop rbp
                emit_ret(jit);
            }
        }
        current = current->next;
    }
    
    // --- Pass 2b: Compile Methods (AST_IMPL) ---
    
    current = program->body;
    while (current) {
        if (current->type == AST_IMPL) {
            // Compile methods
            char struct_name[32];
            int len = current->token.length < 31 ? current->token.length : 31;
            strncpy(struct_name, current->token.start, len);
            struct_name[len] = '\0';
            
            ASTNode* method = current->body;
            while (method) {
                // Mangle name: Struct_Method
                char method_name[32];
                int mlen = method->token.length < 31 ? method->token.length : 31;
                strncpy(method_name, method->token.start, mlen);
                method_name[mlen] = '\0';
                
                char mangled[64];
                snprintf(mangled, 64, "%s_%s", struct_name, method_name);
                
                int func_idx = -1;
                // Check if already exists (unlikely unless forward decl)
                for (int i = 0; i < func_count; i++) {
                    if (strcmp(funcs[i].name, mangled) == 0) {
                        func_idx = i;
                        break;
                    }
                }
                
                if (func_idx == -1) {
                    if (func_count >= MAX_FUNCS) exit(1);
                    func_idx = func_count++;
                    strncpy(funcs[func_idx].name, mangled, 63);
                    funcs[func_idx].call_patch_offset = -1; // No driver call
                }
                
                funcs[func_idx].func_start_offset = jit->size;
                
                // Compile body
                // Prologue
                emit_byte(jit, 0x55); emit_byte(jit, 0x48); emit_byte(jit, 0x89); emit_byte(jit, 0xE5);
                emit_byte(jit, 0x53); emit_byte(jit, 0x48); emit_byte(jit, 0x83); emit_byte(jit, 0xEC); emit_byte(jit, 0x08);
                
                locals_reset();
                current_stack_offset = -16;
                
                // Add 'self' as first argument
                // We assume 'self' is passed in RDI (System V ABI for 1st arg).
                // We push it to stack to make it a local variable.
                emit_byte(jit, 0x57); // push rdi
                current_stack_offset -= 8;
                
                // Register 'self'
                Local* local = &locals[local_count++];
                strncpy(local->name, "self", 31);
                strncpy(local->type_name, struct_name, 31);
                local->offset = current_stack_offset;
                
                compile_statement(jit, method->body);
                
                // Epilogue
                emit_byte(jit, 0x48); emit_byte(jit, 0x83); emit_byte(jit, 0xC4); emit_byte(jit, 0x08); // Restore stack
                emit_byte(jit, 0x5B); emit_byte(jit, 0x5D); emit_ret(jit);
                
                method = method->next;
            }
        }
        current = current->next;
    }

    // --- Pass 3: Patch Calls ---
    
    for (int i = 0; i < func_count; i++) {
        if (funcs[i].call_patch_offset != -1) {
             int call_site_end = funcs[i].call_patch_offset + 4;
             int target = funcs[i].func_start_offset;
             int32_t rel = target - call_site_end;
             
             jit->code[funcs[i].call_patch_offset] = rel & 0xFF;
             jit->code[funcs[i].call_patch_offset+1] = (rel >> 8) & 0xFF;
             jit->code[funcs[i].call_patch_offset+2] = (rel >> 16) & 0xFF;
             jit->code[funcs[i].call_patch_offset+3] = (rel >> 24) & 0xFF;
        }
    }
    
    // Patch deferred calls
    for (int i = 0; i < call_site_count; i++) {
        // Find target in funcs
        int target_offset = 0;
        for (int j = 0; j < func_count; j++) {
            if (strcmp(funcs[j].name, call_sites[i].target) == 0) {
                target_offset = funcs[j].func_start_offset;
                break;
            }
        }
        
        if (target_offset == 0) {
            fprintf(stderr, "Undefined function: %s\n", call_sites[i].target);
            exit(1);
        }
        
        int call_site_end = call_sites[i].offset + 4;
        int32_t rel = target_offset - call_site_end;
        
        jit->code[call_sites[i].offset] = rel & 0xFF;
        jit->code[call_sites[i].offset+1] = (rel >> 8) & 0xFF;
        jit->code[call_sites[i].offset+2] = (rel >> 16) & 0xFF;
        jit->code[call_sites[i].offset+3] = (rel >> 24) & 0xFF;
    }
}

typedef int (*JITFunc)();

int jit_run(JIT* jit) {
    JITFunc func = (JITFunc)jit->code;
    return func();
}

void jit_dump(JIT* jit, const char* filename) {
    FILE* f = fopen(filename, "wb");
    if (!f) {
        perror("fopen");
        return;
    }
    fwrite(jit->code, 1, jit->size, f);
    fclose(f);
}
