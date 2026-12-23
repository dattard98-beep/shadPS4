// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla PS4: which of the mods that bring their own weather are in the battle.
//
//   Godzilla Ultima: red mist, with any weather
//   Snow Goji: always a snowstorm
//
// Each is known by a texture of its body, not by the name of its file, which is the one of the
// monster it replaces and may have any skin letter. The game reads the files of the fighters
// again for each battle, but the player's only once for all stages of King of Kaiju and God of
// Destruction.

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

// How the game loads the file it opens at this moment. In King of Kaiju and God of Destruction
// the player's kaiju is loaded once and stays for all stages, only the rest is loaded again.
enum class Stay {
    Stage,
    Run,
};
using StayFunction = Stay (*)(std::string_view name);
void SetStayFunction(StayFunction function);

// Whether `who` is among the files read for this battle. `fighters` are the numbers of the
// monsters that fight, 0 for none; if they are known, it has to be one of them.
bool IsThere(Who who, const std::array<u32, 4>& fighters);

} // namespace Core::Godzilla::ModFighters
