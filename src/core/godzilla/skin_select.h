// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla PS4: reads the skin a player picked with the Kaiju Skin Select mod.
//
// The mod (a game patch plus extra monster files chNNb_00.pac, chNNc_00.pac, ... in the game's
// -mods folder) keeps one byte per kaiju in game memory, the skin picked for it (0 = the
// original). Whenever the game builds a monster file name, the patch puts 'a' + that byte in
// place of the 'a'. The choice only exists on that player's PC, so mod sync sends it along.

#pragma once

#include "common/types.h"

namespace Core::Godzilla::SkinSelect {

// Called at load with the address of the mod's table when its patch is in the game code, and how
// many kaiju it is for: the game's 24, or 40 with custom characters.
void SetTable(const volatile u8* table, u8 size);

// Letter of the file the local game loads for this kaiju: 'a', or the picked skin's letter.
char Letter(u8 monster);

// Weather Volume and Streamer Mode, see settings_rows.h: byte 0 is Streamer Mode, byte 2 the volume
// (0 to 10), and from byte 16 on is the list of the monsters' themes.
void RegisterOptions(u8* data);
void CheckWeatherVolume();
bool Enabled();
bool Streaming();

// The music of a monster of the game's own list, from now on.
enum class ThemeChoice {
    Game,     // the game's
    AsBefore, // as the game or its mods had it
    OwnMusic, // sound `slot` of the monster's file
};
constexpr u32 ThemeMonsters = 24;
void SetTheme(u32 monster, ThemeChoice choice, u32 slot);

} // namespace Core::Godzilla::SkinSelect
