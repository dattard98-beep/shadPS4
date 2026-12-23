// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>
#include <string>

#include "common/types.h"
#include "core/godzilla/exact_math.h"
#include "core/godzilla/weather.h"

// The weather as a choice in the game's VS MODE menu: left and right change it, for every battle
// that follows. Online it travels in a number all players send each other anyway.
namespace Core::Godzilla::WeatherMenu {

// What is chosen; nothing: random.
std::optional<Weather::Kind> Pick();
void SetPick(std::optional<Weather::Kind> kind);

// Online, once the players' records are there: what the first player in the room who chose a
// weather has chosen. All PCs find the same.
std::optional<Weather::Kind> SharedPick();

// Before the game is loaded, after the other patches of its menu.
bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message);

} // namespace Core::Godzilla::WeatherMenu
