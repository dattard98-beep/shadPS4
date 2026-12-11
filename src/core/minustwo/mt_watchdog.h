// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <atomic>
#include <cstdint>

namespace MtWatchdog {
extern std::atomic<std::uint64_t> progress;

/// A frame went to the screen.
inline void Frame() {
    progress.fetch_add(1, std::memory_order_relaxed);
}

/// Starts a thread that writes every thread's call stack to the log when no frame comes for a
/// while. Windows only.
void Start();
} // namespace MtWatchdog
