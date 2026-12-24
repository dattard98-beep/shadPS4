// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla PS4: "Streamer Mode" and "Weather Volume" in the game's own settings, below Music
// Volume, without anything to install.
//
// The game's settings screen is a set of scripts in mn_option.pac (main menu) and game_<lang>.pac
// (pause menu). Copies of these files with the two rows in them are made in the user folder when
// the game first asks for them, and the game's code that reads the controller there learns to walk
// and change them.
//
// With Streamer Mode on, custom monsters known to bring commercial music play the game's own
// theme instead.
//
// The rows, the code and the list of themes come from the "Weather Volume / Streamer Mode" kit a
// community contributor made for this fork.

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "common/types.h"
#include "core/godzilla/exact_math.h"

namespace Core::Godzilla::SettingsRows {

// Before the game runs, after all other patches. `code` is its code segment. Changes nothing when
// the game's menu files are not the ones it knows.
bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message);

// The file to read in place of `host_path` when the game opens `guest_path`. `borrowed`: it is
// another player's monster.
std::optional<std::filesystem::path> OnOpen(std::string_view guest_path,
                                            const std::filesystem::path& host_path, bool borrowed);

} // namespace Core::Godzilla::SettingsRows
