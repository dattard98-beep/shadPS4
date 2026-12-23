// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include <string>

#include "common/types.h"
#include "core/godzilla/exact_math.h"
#include "core/godzilla/weather.h"

// The weather as a choice in the game's VS MODE menu and, offline, in its pause menu: left and
// right change it, for this battle and all that follow. Online it travels in a number all players
// send each other anyway. The pause menu can also switch off the weather some monsters bring
// along. All of it is kept in weather_menu.txt in the user folder.
namespace Core::Godzilla::WeatherMenu {

// What is chosen; nothing: random.
std::optional<Weather::Kind> Pick();
void SetPick(std::optional<Weather::Kind> kind);

// Weather that belongs to a monster.
enum class Own : u32 {
    UltimaMist,
    SnowGojiStorm,
};
bool IsOn(Own own);

// What to begin with: `from_text` is what weather.txt says. What was chosen in the game counts if
// it was chosen after that file was written, and `saved` allows it.
void Load(std::optional<Weather::Kind> from_text, bool saved);

// What the pause menu shows, for the overlay that draws it.
struct Panel {
    bool visible = false;
    const char* weather = "";
    bool ultima = false; // fights
    bool ultima_on = true;
    bool snow_goji = false;
    bool snow_goji_on = true;
};
Panel GetPanel();

// Online, once the players' records are there: what the first player in the room who chose a
// weather has chosen. All PCs find the same.
std::optional<Weather::Kind> SharedPick();

// Before the game is loaded, after the other patches of its menu.
bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message);

} // namespace Core::Godzilla::WeatherMenu
