// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <vector>

#include "common/types.h"

namespace Core::Godzilla::Weather::Thunder {

constexpr u32 SampleRate = 48000;

// Makes the sound of a strike, stereo, every one different. near: 0 a far rumble, 1 overhead.
std::vector<float> Make(u32 seed, float near);

// Plays one after `delay` seconds, without holding up the caller.
void Play(u32 seed, float near, float delay);

} // namespace Core::Godzilla::Weather::Thunder
