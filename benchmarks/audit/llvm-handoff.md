# Arithmetic loop audit

This is the x86-64 benchmark audit from before LLVM. The benchmark inputs
and source kernels are unchanged. The full measured native bodies are in
[Norn arithmetic](arithmetic-norn-audited.s),
[C arithmetic](arithmetic-c-audited.s), and
[Norn fib](fib-norn-after.s).

At the after-audit median, arithmetic used 1,432.72 µs for 100,000 steps,
or **14.33 ns per step**. The naive fib call tree at input 25 has
`2 * fib(26) - 1 = 242,785` calls. Its 650.52 µs median averages **2.68 ns
per call**. About half of those calls are base cases. The two quotients
therefore divide by different kinds of work.

Each arithmetic step makes a separate, uninlined call to
`arithmetic-step`. Its tail edge then tears down and re-enters the
`arithmetic` frame. In the measured code:

```asm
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
```

The helper has its own prologue and spills, a multiply, an add, a compare,
and sometimes a subtract. The loop adds a checked decrement and performs
initialization checks. The principal structural cost is the **uninlined
helper plus the stack-vector ABI and frame reload on every iteration**.
The tail jump guarantees constant stack space. It does not turn the loop
into a register-resident recurrence. C at `-O3` keeps the update in its loop
and the live value in registers. This is an instruction-path explanation,
not a per-instruction CPU profile.

For Part B, the corresponding backend work is direct typed arguments, an
explicit LLVM tail-call convention and `musttail`, and allowing LLVM to
inline the helper and keep values in registers. Overflow checks must remain
observable. This checkpoint does not change arithmetic assembly or report
an LLVM or native arm64 benchmark.
