// SPDX-FileCopyrightText: Copyright 2026 Minus Two contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdint>
#include "core/minustwo/fault_recover.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <pthread.h>
#endif

thread_local sigjmp_buf* runtime_fault_recover = nullptr;
extern "C" std::uint64_t runtime_disabled_optimizations = 0;

#ifdef _WIN32
// Win64: rcx = buffer. No unwinding through the faulting frames.
extern "C" void mt_longjmp(sigjmp_buf buffer, int value);
__asm__(
    ".text\n"
    ".globl mt_setjmp\n"
    ".def mt_setjmp; .scl 2; .type 32; .endef\n"
    "mt_setjmp:\n"
    "    mov %rbx,0(%rcx)\n    mov %rbp,8(%rcx)\n    mov %rdi,16(%rcx)\n    mov %rsi,24(%rcx)\n"
    "    mov %r12,32(%rcx)\n    mov %r13,40(%rcx)\n    mov %r14,48(%rcx)\n    mov %r15,56(%rcx)\n"
    "    lea 8(%rsp),%rdx\n    mov %rdx,64(%rcx)\n    mov (%rsp),%rdx\n    mov %rdx,72(%rcx)\n"
    "    movups %xmm6,80(%rcx)\n    movups %xmm7,96(%rcx)\n    movups %xmm8,112(%rcx)\n"
    "    movups %xmm9,128(%rcx)\n    movups %xmm10,144(%rcx)\n    movups %xmm11,160(%rcx)\n"
    "    movups %xmm12,176(%rcx)\n    movups %xmm13,192(%rcx)\n    movups %xmm14,208(%rcx)\n"
    "    movups %xmm15,224(%rcx)\n    stmxcsr 240(%rcx)\n    fnstcw 244(%rcx)\n"
    "    xor %eax,%eax\n    ret\n"
    ".globl mt_longjmp\n"
    ".def mt_longjmp; .scl 2; .type 32; .endef\n"
    "mt_longjmp:\n"
    "    mov %edx,%eax\n    test %eax,%eax\n    jnz 1f\n    mov $1,%eax\n"
    "1:  mov 0(%rcx),%rbx\n    mov 8(%rcx),%rbp\n    mov 16(%rcx),%rdi\n    mov 24(%rcx),%rsi\n"
    "    mov 32(%rcx),%r12\n    mov 40(%rcx),%r13\n    mov 48(%rcx),%r14\n    mov 56(%rcx),%r15\n"
    "    movups 80(%rcx),%xmm6\n    movups 96(%rcx),%xmm7\n    movups 112(%rcx),%xmm8\n"
    "    movups 128(%rcx),%xmm9\n    movups 144(%rcx),%xmm10\n    movups 160(%rcx),%xmm11\n"
    "    movups 176(%rcx),%xmm12\n    movups 192(%rcx),%xmm13\n    movups 208(%rcx),%xmm14\n"
    "    movups 224(%rcx),%xmm15\n    ldmxcsr 240(%rcx)\n    fldcw 244(%rcx)\n"
    "    mov 64(%rcx),%rsp\n    jmp *72(%rcx)\n");
#endif

namespace MtFaultRecover {

bool Recover(void* context) {
    sigjmp_buf* recover = runtime_fault_recover;
    if (!recover) {
        return false;
    }
    runtime_fault_recover = nullptr;
#ifdef _WIN32
    auto* ctx = static_cast<EXCEPTION_POINTERS*>(context)->ContextRecord;
    ctx->Rcx = reinterpret_cast<DWORD64>(*recover);
    ctx->Rdx = 1;
    ctx->Rsp = (ctx->Rsp & ~DWORD64{0xF}) - 0x28;
    ctx->Rip = reinterpret_cast<DWORD64>(&mt_longjmp);
    return true;
#else
    (void)context;
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGSEGV);
    sigaddset(&set, SIGBUS);
    pthread_sigmask(SIG_UNBLOCK, &set, nullptr);
    siglongjmp(*recover, 1);
#endif
}

} // namespace MtFaultRecover
