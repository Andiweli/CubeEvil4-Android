// Windows x64 (COFF, Microsoft calling convention): stack switching for the game's stackful contexts
// (port/src/stack_context.cpp with RE4_WIN_STACKS) on stacks from the game's window below 4 GB.
// Windows fibers cannot be used: their stacks lie above 4 GB (measured, reports/ports-2026-11-29/
// windows.md). Every switch also moves the thread's stack bounds in the TEB (StackBase gs:0x08,
// StackLimit gs:0x10, DeallocationStack gs:0x1478): exception dispatch and RtlCaptureStackBackTrace
// accept only frames inside them. Saved: the non-volatile registers rbx rbp rdi rsi r12-r15 and
// xmm6-15. The floating-point environment is kept by stack_context.cpp (fegetenv / fesetenv).
//
//   void* re4_win_switch(void** save, void* to, void* value)
//       saves the running context's stack pointer to *save, continues the context `to` (a pointer
//       re4_win_switch saved or re4_win_make made), which sees `value` as its return value (or,
//       on its first run, as the argument of its entry)
//   void* re4_win_make(void* top, void* bottom, void (*entry)(void*))
//       a context on the stack [bottom, top) that calls entry(value) when first switched to;
//       entry must never return
//   void re4_win_run_on_stack(void* top, void* bottom, void (*fn)(void*), void* arg)
//       calls fn(arg) on the stack [bottom, top) and returns (the core's game thread)

    .text

    .globl re4_win_switch
    .def re4_win_switch
    .scl 2
    .type 32
    .endef
    .p2align 4
re4_win_switch:
    pushq %rbp
    pushq %rbx
    pushq %rsi
    pushq %rdi
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $184, %rsp
    movdqu %xmm6, 0(%rsp)
    movdqu %xmm7, 16(%rsp)
    movdqu %xmm8, 32(%rsp)
    movdqu %xmm9, 48(%rsp)
    movdqu %xmm10, 64(%rsp)
    movdqu %xmm11, 80(%rsp)
    movdqu %xmm12, 96(%rsp)
    movdqu %xmm13, 112(%rsp)
    movdqu %xmm14, 128(%rsp)
    movdqu %xmm15, 144(%rsp)
    movq %gs:0x08, %rax
    movq %rax, 160(%rsp)
    movq %gs:0x10, %rax
    movq %rax, 168(%rsp)
    movq %gs:0x1478, %rax
    movq %rax, 176(%rsp)
    movq %rsp, (%rcx)
    movq %rdx, %rsp
    movdqu 0(%rsp), %xmm6
    movdqu 16(%rsp), %xmm7
    movdqu 32(%rsp), %xmm8
    movdqu 48(%rsp), %xmm9
    movdqu 64(%rsp), %xmm10
    movdqu 80(%rsp), %xmm11
    movdqu 96(%rsp), %xmm12
    movdqu 112(%rsp), %xmm13
    movdqu 128(%rsp), %xmm14
    movdqu 144(%rsp), %xmm15
    movq 160(%rsp), %rax
    movq %rax, %gs:0x08
    movq 168(%rsp), %rax
    movq %rax, %gs:0x10
    movq 176(%rsp), %rax
    movq %rax, %gs:0x1478
    addq $184, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rdi
    popq %rsi
    popq %rbx
    popq %rbp
    movq %r8, %rax
    ret

// First run of a context made by re4_win_make: rax = the value of the switch, r12 = the entry.
    .def re4_win_start
    .scl 3
    .type 32
    .endef
    .p2align 4
re4_win_start:
    movq %rax, %rcx
    andq $-16, %rsp
    subq $32, %rsp
    call *%r12
    ud2

    .globl re4_win_make
    .def re4_win_make
    .scl 2
    .type 32
    .endef
    .p2align 4
re4_win_make:
    // rcx = top, rdx = bottom, r8 = entry; the frame re4_win_switch restores, 512 bytes below top
    leaq -512(%rcx), %rax
    andq $-16, %rax
    pxor %xmm0, %xmm0
    xorl %r9d, %r9d
1:
    movdqu %xmm0, (%rax,%r9)
    addq $16, %r9
    cmpq $160, %r9
    jb 1b
    movq %rcx, 160(%rax)
    movq %rdx, 168(%rax)
    movq %rdx, 176(%rax)
    movq $0, 184(%rax)
    movq $0, 192(%rax)
    movq $0, 200(%rax)
    movq %r8, 208(%rax)
    movq $0, 216(%rax)
    movq $0, 224(%rax)
    movq $0, 232(%rax)
    movq $0, 240(%rax)
    leaq re4_win_start(%rip), %r9
    movq %r9, 248(%rax)
    ret

    .globl re4_win_run_on_stack
    .def re4_win_run_on_stack
    .scl 2
    .type 32
    .endef
    .p2align 4
re4_win_run_on_stack:
    .seh_proc re4_win_run_on_stack
    pushq %rbp
    .seh_pushreg %rbp
    pushq %rsi
    .seh_pushreg %rsi
    pushq %rdi
    .seh_pushreg %rdi
    pushq %rbx
    .seh_pushreg %rbx
    movq %rsp, %rbp
    .seh_setframe %rbp, 0
    .seh_endprologue
    movq %gs:0x08, %rsi
    movq %gs:0x10, %rdi
    movq %gs:0x1478, %rbx
    movq %rcx, %gs:0x08
    movq %rdx, %gs:0x10
    movq %rdx, %gs:0x1478
    movq %rcx, %rsp
    andq $-16, %rsp
    subq $32, %rsp
    movq %r9, %rcx
    call *%r8
    movq %rsi, %gs:0x08
    movq %rdi, %gs:0x10
    movq %rbx, %gs:0x1478
    movq %rbp, %rsp
    popq %rbx
    popq %rdi
    popq %rsi
    popq %rbp
    ret
    .seh_endproc
