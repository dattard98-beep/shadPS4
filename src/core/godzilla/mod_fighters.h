// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla PS4: which of the mods that bring their own weather are in the battle.
//
//   Godzilla Ultima: red mist, with any weather
//   Snow Goji: always a snowstorm
//
// Each is known by a texture of its body, not by the name of its file, which is the one of the
// monster it replaces and may have any skin letter. The game reads the file of every fighter
// again for each battle.

#pragma once

#include <array>
#include <filesystem>
#include <string_view>

#include "common/types.h"

namespace Core::Godzilla::ModFighters {

enum class Who : u32 {
    Nobody, // a monster of the game, or a mod that is not known here
    Ultima,
    SnowGoji,
};

// Whose monster file this is.
Who Identify(const std::filesystem::path& file);

// The game opens a file; `file` is what it really reads.
void OnFileOpened(std::string_view guest_path, const std::filesystem::path& file);

// The files read from now on are for another battle.
void OnBattleEnd();

// Whether `who` is among the files read for this battle. `fighters` are the numbers of the
// monsters that fight, 0 for none; if they are known, it has to be one of them.
bool IsThere(Who who, const std::array<u32, 4>& fighters);

} // namespace Core::Godzilla::ModFighters
