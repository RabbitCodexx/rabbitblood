# Touch each page of a large stack frame in order, so the guard page moves one
# page at a time. RAX holds the frame size. Every register survives. The unwind
# notes keep stack traces correct when a probe hits the end of the stack.
    .text
    .globl __chkstk
    .p2align 4
    .seh_proc __chkstk
__chkstk:
    pushq %rcx
    .seh_pushreg %rcx
    pushq %rax
    .seh_pushreg %rax
    .seh_endprologue
    leaq 24(%rsp), %rcx
1:  cmpq $4096, %rax
    jbe 2f
    subq $4096, %rcx
    orq $0, (%rcx)
    subq $4096, %rax
    jmp 1b
2:  subq %rax, %rcx
    orq $0, (%rcx)
    popq %rax
    popq %rcx
    retq
    .seh_endproc
