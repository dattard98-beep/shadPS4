// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/godzilla/weather.h"

namespace Core::Godzilla::Weather::Ambience {

// The rain or wind of this weather, `level` 0 to 1. To be called every frame the game draws in a
// battle: it fades out when the calls stop.
void Set(Kind kind, float level);

} // namespace Core::Godzilla::Weather::Ambience
