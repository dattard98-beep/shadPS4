// SPDX-FileCopyrightText: Copyright 2026 Minus Two contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#if defined(_WIN32)
extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentThreadId(void);
static inline int gettid(void) {
    return static_cast<int>(GetCurrentThreadId());
}
#elif defined(__APPLE__)
#include <cstdint>
#include <pthread.h>
static inline int gettid(void) {
    std::uint64_t id = 0;
    pthread_threadid_np(nullptr, &id);
    return static_cast<int>(id);
}
#else
#include <unistd.h>
#endif
