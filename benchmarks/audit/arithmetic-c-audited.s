_compute:                               ## @compute
	.cfi_startproc
## %bb.0:
	pushq	%rbp
	.cfi_def_cfa_offset 16
	.cfi_offset %rbp, -16
	movq	%rsp, %rbp
	.cfi_def_cfa_register %rbp
	testq	%rdi, %rdi
	jle	LBB2_1
## %bb.2:
	movl	%edi, %ecx
	andl	$3, %ecx
	cmpq	$4, %rdi
	jae	LBB2_4
## %bb.3:
	movl	$17, %eax
	jmp	LBB2_6
LBB2_1:
	movl	$17, %eax
	popq	%rbp
	retq
LBB2_4:
	movabsq	$9223372036854775804, %rax      ## imm = 0x7FFFFFFFFFFFFFFC
	andq	%rax, %rdi
	movl	$17, %eax
	.p2align	4
LBB2_5:                                 ## =>This Inner Loop Header: Depth=1
	cmpq	$499997, %rax                   ## imm = 0x7A11D
	leaq	7(%rax,%rax), %rdx
	leaq	-999993(%rax,%rax), %rax
	cmovlq	%rdx, %rax
	cmpq	$499997, %rax                   ## imm = 0x7A11D
	leaq	7(%rax,%rax), %rdx
	leaq	-999993(%rax,%rax), %rax
	cmovlq	%rdx, %rax
	cmpq	$499997, %rax                   ## imm = 0x7A11D
	leaq	7(%rax,%rax), %rdx
	leaq	-999993(%rax,%rax), %rax
	cmovlq	%rdx, %rax
	cmpq	$499997, %rax                   ## imm = 0x7A11D
	leaq	7(%rax,%rax), %rdx
	leaq	-999993(%rax,%rax), %rax
	cmovlq	%rdx, %rax
	addq	$-4, %rdi
	jne	LBB2_5
LBB2_6:
	testq	%rcx, %rcx
	je	LBB2_8
	.p2align	4
LBB2_7:                                 ## =>This Inner Loop Header: Depth=1
	cmpq	$499997, %rax                   ## imm = 0x7A11D
	leaq	7(%rax,%rax), %rdx
	leaq	-999993(%rax,%rax), %rax
	cmovlq	%rdx, %rax
	decq	%rcx
	jne	LBB2_7
LBB2_8:
	popq	%rbp
	retq
	.cfi_endproc
