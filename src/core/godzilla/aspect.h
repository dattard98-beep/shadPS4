// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-FileCopyrightText: Copyright 2026 Minus Two contributors
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla PS4: ultrawide screens. With a render resolution wider than 16:9 the renderer draws the
// game's targets at that width; this widens the game's cameras to match, so the view widens
// instead of stretching.
//
// Adapted from Minus Two (https://github.com/gminustwo/minustwo, GPL-2.0): src/runtime_aspect.c.

#pragma once

#include "core/godzilla/exact_math.h"

namespace Core::Godzilla::Aspect {

struct Report {
    u32 cameras;
    bool layouts;
};

// The screen aspect (width / height) the game should draw for, 0 for its own 16:9.
float ScreenAspect();

Report Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, float screen);

} // namespace Core::Godzilla::Aspect
