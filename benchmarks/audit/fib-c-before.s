_run:                                   ## @run
	.cfi_startproc
## %bb.0:
	pushq	%rbp
	.cfi_def_cfa_offset 16
	.cfi_offset %rbp, -16
	movq	%rsp, %rbp
	.cfi_def_cfa_register %rbp
	pushq	%r14
	pushq	%rbx
	.cfi_offset %rbx, -32
	.cfi_offset %r14, -24
	xorl	%ebx, %ebx
	cmpq	$2, %rdi
	jl	LBB1_3
## %bb.1:
	movq	%rdi, %r14
	.p2align	4
LBB1_2:                                 ## =>This Inner Loop Header: Depth=1
	leaq	-1(%r14), %rdi
	callq	_run
	leaq	-2(%r14), %rdi
	addq	%rax, %rbx
	cmpq	$3, %r14
	movq	%rdi, %r14
	ja	LBB1_2
LBB1_3:
	addq	%rdi, %rbx
	movq	%rbx, %rax
	popq	%rbx
	popq	%r14
	popq	%rbp
	retq
	.cfi_endproc
