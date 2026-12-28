L_norn_scalar0:
pushq %rbp
movq %rsp, %rbp
pushq %r12
pushq %r13
movq %rdi, %r12
subq $16, %rsp
movq 0(%r12), %rax
movq %rax, -32(%rbp)
movq -32(%rbp), %rax
subq $16, %rsp
movq %rax, (%rsp)
movabsq $2, %rax
movq (%rsp), %r10
addq $16, %rsp
cmpq %rax, %r10
setl %al
movzbq %al, %rax
testq %rax, %rax
je L_norn_scalar_else1
movq -32(%rbp), %rax
leaq -16(%rbp), %rsp
popq %r13
popq %r12
popq %rbp
ret
L_norn_scalar_else1:
cmpq $0, L_norn_g0(%rip)
jne L_norn_scalar_ready2
callq _nr_uninitialized
L_norn_scalar_ready2:
subq $16, %rsp
movq -32(%rbp), %rax
subq $16, %rsp
movq %rax, (%rsp)
movabsq $1, %rax
movq (%rsp), %r10
addq $16, %rsp
subq %rax, %r10
jno L_norn_scalar_ok3
callq _nr_overflow
L_norn_scalar_ok3:
movq %r10, %rax
movq %rax, 0(%rsp)
movq %rsp, %rdi
callq L_norn_scalar0
addq $16, %rsp
subq $16, %rsp
movq %rax, (%rsp)
cmpq $0, L_norn_g0(%rip)
jne L_norn_scalar_ready4
callq _nr_uninitialized
L_norn_scalar_ready4:
subq $16, %rsp
movq -32(%rbp), %rax
subq $16, %rsp
movq %rax, (%rsp)
movabsq $2, %rax
movq (%rsp), %r10
addq $16, %rsp
subq %rax, %r10
jno L_norn_scalar_ok5
callq _nr_overflow
L_norn_scalar_ok5:
movq %r10, %rax
movq %rax, 0(%rsp)
movq %rsp, %rdi
callq L_norn_scalar0
addq $16, %rsp
movq (%rsp), %r10
addq $16, %rsp
addq %rax, %r10
jno L_norn_scalar_ok6
callq _nr_overflow
L_norn_scalar_ok6:
movq %r10, %rax
leaq -16(%rbp), %rsp
popq %r13
popq %r12
popq %rbp
ret
