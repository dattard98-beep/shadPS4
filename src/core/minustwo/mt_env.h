// SPDX-FileCopyrightText: Copyright 2026 Minus Two contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <cstdlib>
#include "common/types.h"

namespace MtEnv {

inline bool Flag(const char* name, bool fallback) {
    const char* v = std::getenv(name);
    return v ? (v[0] == '1' || v[0] == 'y' || v[0] == 't') : fallback;
}

inline long Number(const char* name, long fallback) {
    const char* v = std::getenv(name);
    return v ? std::strtol(v, nullptr, 10) : fallback;
}

// Frames per second the present thread lets through; 0 is no limit.
inline u32 FrameLimit() {
    static const u32 value = [] {
        const long limit = Number("MT_FPS_LIMIT", -1);
        return limit >= 0 ? u32(limit) : 0u;
    }();
    return value;
}

} // namespace MtEnv
