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
imulq %rax, %r10
jno L_norn_scalar_ok1
callq _nr_overflow
L_norn_scalar_ok1:
movq %r10, %rax
subq $16, %rsp
movq %rax, (%rsp)
movabsq $7, %rax
movq (%rsp), %r10
addq $16, %rsp
addq %rax, %r10
jno L_norn_scalar_ok2
callq _nr_overflow
L_norn_scalar_ok2:
movq %r10, %rax
subq $16, %rsp
movq %rax, -48(%rbp)
movq -48(%rbp), %rax
subq $16, %rsp
movq %rax, (%rsp)
movabsq $1000000, %rax
movq (%rsp), %r10
addq $16, %rsp
cmpq %rax, %r10
setl %al
movzbq %al, %rax
testq %rax, %rax
je L_norn_scalar_else3
movq -48(%rbp), %rax
leaq -16(%rbp), %rsp
popq %r13
popq %r12
popq %rbp
ret
L_norn_scalar_else3:
movq -48(%rbp), %rax
subq $16, %rsp
movq %rax, (%rsp)
movabsq $1000000, %rax
movq (%rsp), %r10
addq $16, %rsp
subq %rax, %r10
jno L_norn_scalar_ok4
callq _nr_overflow
L_norn_scalar_ok4:
movq %r10, %rax
leaq -16(%rbp), %rsp
popq %r13
popq %r12
popq %rbp
ret
L_norn_scalar1:
pushq %rbp
movq %rsp, %rbp
pushq %r12
pushq %r13
movq %rdi, %r12
subq $32, %rsp
movq 0(%r12), %rax
movq %rax, -32(%rbp)
movq 8(%r12), %rax
movq %rax, -48(%rbp)
movq -32(%rbp), %rax
subq $16, %rsp
movq %rax, (%rsp)
movabsq $0, %rax
movq (%rsp), %r10
addq $16, %rsp
cmpq %rax, %r10
sete %al
movzbq %al, %rax
testq %rax, %rax
je L_norn_scalar_else5
movq -48(%rbp), %rax
leaq -16(%rbp), %rsp
popq %r13
popq %r12
popq %rbp
ret
L_norn_scalar_else5:
cmpq $0, L_norn_g1(%rip)
jne L_norn_scalar_ready6
callq _nr_uninitialized
L_norn_scalar_ready6:
subq $16, %rsp
movq -32(%rbp), %rax
subq $16, %rsp
movq %rax, (%rsp)
movabsq $1, %rax
movq (%rsp), %r10
addq $16, %rsp
subq %rax, %r10
jno L_norn_scalar_ok7
callq _nr_overflow
L_norn_scalar_ok7:
movq %r10, %rax
movq %rax, 0(%rsp)
cmpq $0, L_norn_g0(%rip)
jne L_norn_scalar_ready8
callq _nr_uninitialized
L_norn_scalar_ready8:
subq $16, %rsp
movq -48(%rbp), %rax
movq %rax, 0(%rsp)
movq %rsp, %rdi
callq L_norn_scalar0
addq $16, %rsp
movq %rax, 8(%rsp)
movq 0(%rsp), %rax
movq %rax, 0(%r12)
movq 8(%rsp), %rax
movq %rax, 8(%r12)
movq %r12, %rdi
leaq -16(%rbp), %rsp
popq %r13
popq %r12
popq %rbp
jmp L_norn_scalar1
