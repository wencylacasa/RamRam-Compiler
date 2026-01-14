.text
.globl print_stub
print_stub:
    ret
.globl run_test
run_test:
    pushq %rbp
    movq %rsp, %rbp
.section .rodata
.LC0:
    .string "Hello, World!"
.text
    leaq .LC0(%rip), %rax
    pushq %rax
    popq %rdi
    call puts@PLT
    pushq $0
    popq %rax
    movq $0, %rax
    movq %rbp, %rsp
    popq %rbp
    ret
.globl main
main:
    pushq %rbp
    movq %rsp, %rbp
.section .rodata
.LC1:
    .string "Main running..."
.text
    leaq .LC1(%rip), %rax
    pushq %rax
    popq %rdi
    call puts@PLT
    pushq $0
    popq %rax
    call run_test
    pushq %rax
    popq %rax
    movq $0, %rax
    pushq %rax
    popq %rax
    movq %rbp, %rsp
    popq %rbp
    ret
    movq $0, %rax
    movq %rbp, %rsp
    popq %rbp
    ret
