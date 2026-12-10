// SPDX-FileCopyrightText: Copyright 2026 Minus Two contributors
// SPDX-License-Identifier: GPL-2.0-or-later

// Speculative reads of guest memory (draw preparation ahead of the GPU thread) set a recovery
// point; an access violation on that thread that nothing else handles returns there.

#pragma once

#include <csetjmp>

#ifdef _WIN32
typedef unsigned long long sigjmp_buf[32];
extern "C" __attribute__((returns_twice)) int mt_setjmp(sigjmp_buf buffer);
#define sigsetjmp(buffer, save) mt_setjmp(buffer)
#endif

extern thread_local sigjmp_buf* runtime_fault_recover;

namespace MtFaultRecover {
// Signal or exception handler: resumes at the recovery point when one is set.
bool Recover(void* context);
} // namespace MtFaultRecover
