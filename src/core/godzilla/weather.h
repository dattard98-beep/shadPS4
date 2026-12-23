// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla PS4: weather in battles.
//
// Each battle rolls its weather when the stage is loaded. The game keeps the fog, the sky, the
// light and the brightness of a stage in one block that it hands to the materials; this changes
// the block just before it is handed over, and draws rain and snow over the picture. Clouds and
// lightning are added to the game's sky shader (weather_sky.h), behind everything; wet ground,
// puddles and snow to the shaders of the stages (weather_ground.h).
//
// Some mods bring their own (mod_fighters.h): with Godzilla Ultima there is red mist on top of any
// of them, and with Snow Goji it is always a snowstorm, even if another one is set.
//
// Online, both PCs compute the fight from the same random seed, which the game sets before the
// stage is loaded. The weather comes from that seed too, so both players see the same one; it
// reads the seed and never draws from the game's random numbers, which would end the match.
//
// GZ_WEATHER, or a file weather.txt with the same word in the shadPS4 user folder:
//   random (default), off, clear, rain, fog, snow, storm, snowstorm. A fixed weather is for offline
//   battles.
// GZ_LIGHTNING=0 leaves out the flashes of a storm.

#pragma once

#include <array>
#include <string>

#include "common/types.h"
#include "core/godzilla/exact_math.h"

namespace Core::Godzilla::Weather {

enum class Kind : u32 {
    Clear,
    Rain,
    Fog,
    Snow,
    Storm,
    Snowstorm,
};

// What the overlay needs to draw rain and snow for the frame the game last drew.
struct View {
    Kind kind = Kind::Clear;
    float strength = 0.0f;
    float seconds = 0.0f; // of the battle; stands still while it is paused
    float light = 1.0f;   // brightness of the scene, 1 as the game has it
    float mist = 0.0f;    // Ultima's, 0 to 1
    std::array<float, 3> eye{};
    std::array<float, 16> view{};       // world to view, a point is a row vector
    std::array<float, 16> projection{}; // view to clip
};

// What is on screen with rain or snow in it: nothing, one view, or the two of a split screen, where
// a view that is not there has no strength.
struct Views {
    std::array<View, 2> view{};
    bool split = false;
};
Views GetViews();

// The weather of a battle; the same on every PC for the same seed and stage.
Kind Roll(u32 seed, u32 stage);

// For the choice in the pause menu; on the game's main thread only.
struct PausePanel {
    bool ultima;    // fights
    bool snow_goji; // fights
    bool usable;    // in a battle, and not online
};
PausePanel GetPausePanel();
void OnPauseMenu(bool chosen); // every frame while it is open; `chosen`: with a new choice

// Whether Apply() has put it into the game that runs.
bool IsActive();

// The shader recompiler could not add the clouds to the sky shader.
void SkyShaderUnknown();

// Before the game is loaded: hooks its code, if it is the version this knows.
bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message);

} // namespace Core::Godzilla::Weather
