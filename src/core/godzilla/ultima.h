// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla PS4: whether Godzilla Ultima, a mod, is in the battle; he brings red mist with him.
//
// He is known by a texture of his body, not by the name of his file, which is the one of the
// monster he replaces and may have any skin letter. The game reads the file of every fighter
// again for each battle.

#pragma once

#include <array>
#include <filesystem>
#include <string_view>

#include "common/types.h"

namespace Core::Godzilla::Ultima {

// Whether this monster file is his.
bool IsHis(const std::filesystem::path& file);

// The game opens a file; `file` is what it really reads.
void OnFileOpened(std::string_view guest_path, const std::filesystem::path& file);

// The files read from now on are for another battle.
void OnBattleEnd();

// Whether he is among the files read for this battle. `fighters` are the numbers of the monsters
// that fight, 0 for none; if they are known, he has to be one of them.
bool IsThere(const std::array<u32, 4>& fighters);

} // namespace Core::Godzilla::Ultima
