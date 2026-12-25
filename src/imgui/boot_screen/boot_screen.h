// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <vector>

#include "common/types.h"

namespace BootScreen {

// Shows the graphics choice before the game window opens and applies it. With `online` it also has
// the online section and saves that choice (see GraphicsBoot::ApplyOnline). Returns false when the
// player closed the screen instead of starting the game.
bool Show(const std::string& game_title, const std::vector<u8>& icon_png, bool online);

} // namespace BootScreen
