// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla PS4: local two-player split screen, on top of the Offline Versus patch (0.2 or newer, by
// zachrimosa_dies_illa), which this file needs and does not contain.
//
// The game already reads four controllers, and every kaiju reads the one with its own player
// number. Only a rule in 0x49b2f0 hands everyone but player 1 to the CPU. It also keeps a list of
// cameras with a function that switches between them (0x496d20), of which it uses one. So this
//  - gives player 2 to the second controller,
//  - creates a second battle camera, which follows player 2 and reads their right stick,
//  - switches cameras once per drawn frame. The game steps its simulation by elapsed time, not by
//    drawn frame, so the fight keeps its speed; each view gets half of the drawn frames.
// The view a frame shows travels with the game's own end-of-frame command to its render thread and
// from there to the presenter, which shows the newest frame of each view side by side.
//
// The VS MODE menu gets a "Split Screen" row under Offline Versus' own. Both players join there
// with their accept button. Player 1 then chooses the stage and a kaiju, player 2 a kaiju with the
// second controller, and the battle starts. After it the winner is named and the VS MODE
// menu is back. These are Offline Versus' screens, in its King of the Monsters mode.
//
// Under it the menu gets a "Destruction" row: one player, a stage and a kaiju chosen on the same
// screens, no opponent, and a time limit (easy 5:00, medium 3:30, hard 2:30) to destroy as much of
// the stage as possible. The overlay shows the time, the share of the buildings destroyed and
// points for them; the best of each stage and tier are kept in destruction_scores.txt.
//
// Settings: godzilla_split.txt in the user folder, lines "layout=fill|box|off" and "fps=60|30"
// (30: each view at half the rate, lighter on the PC); the environment variables GZ_SPLIT
// (0, box) and GZ_SPLIT_FPS (30) come first when they are set.

#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "core/godzilla/exact_math.h"

namespace Core::Godzilla::SplitScreen {

constexpr s32 FullScreen = -1;

enum class Layout {
    Off,
    Fill, // each view fills its half of the picture
    Box,  // each view is a 16:9 picture in its half
};

// What the overlay shows over the menus.
struct Prompt {
    enum class Kind {
        None,
        Join,     // waiting for both players
        Stage,    // player 1 chooses the stage
        Pick,     // whose turn it is in the kaiju list
        Result,   // who won
        Tier,     // Destruction: how much time
        Run,      // Destruction: the time left and the score, in the battle
        Score,    // Destruction: how it went
        Starting, // Destruction: the kaiju is picked, the battle is about to load
    };
    Kind kind = Kind::None;
    bool joined[2]{};
    bool controller2 = false;
    u32 picks = 0;  // kaiju picked so far
    u32 winner = 0; // 1 or 2; 0: a draw
    // Destruction
    bool solo = false;
    u32 tier = 0;         // 0: easy, 1: medium, 2: hard
    float seconds = 0.0f; // left; for Tier and Score: what the tier gives
    float percent = 0.0f; // of the buildings, destroyed
    u32 points = 0;
    bool defeated = false; // the run ended with the kaiju, not with the time
    bool cleared = false;  // the run ended with nothing left to destroy
    float left = 0.0f;     // seconds left at its end
    bool new_best = false;
    bool has_best = false;
    float best_percent = 0.0f;
    u32 best_points = 0;
};

// Destruction: the seconds of its three tiers.
constexpr float TierSeconds[3]{300.0f, 210.0f, 150.0f};

Prompt GetPrompt();

// Before the game is loaded: not switched off by GZ_SPLIT.
bool MayBeUsed();

// The view the game draws this frame, as ViewOfBuffer. On the game's main thread only.
s32 DrawnView();

// Off until Apply has hooked the game.
Layout GetLayout();

// The VS MODE menu has a "Destruction" row under "Split Screen".
bool HasDestructionRow();

// Offline Versus (with or without split screen) with the same kaiju picked more than once in
// different skins of Kaiju Skin Select: each fighter gets the skin that was on when it was picked.
// The mod keeps one skin per kaiju, so the game asks for the last one for all of them; the game
// opens one file per fighter, in their order. Gives the file to read in place of the one the game
// opens at `guest_path`, if it is another: the first fighter's skin as it is, the next different
// one as a copy with its model and textures renamed (see mirror_patch.h), or the game would show
// the first for both. `host_of` gives the file on this PC for a path of the game; `peek` only asks,
// for the size, and does not count as the game opening it.
std::optional<std::filesystem::path> SkinRedirect(
    std::string_view guest_path,
    const std::function<std::filesystem::path(const std::string&)>& host_of, bool peek);

// Hooks the game's code (version 01.01). False, with nothing changed, if any of it is not as
// expected.
bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message);

// The game's render thread queues a flip of this display buffer.
void OnFlipQueued(u32 buffer);

// The view in this display buffer: 0 (player 1), 1 (player 2) or FullScreen.
s32 ViewOfBuffer(s32 buffer);

// The players' views are being shown side by side: every other frame has another camera.
bool Splitting();

// This display buffer holds the first of the two frames of a screen refresh: its flip is not to
// wait for the refresh, and it is shown with the second.
bool EarlyOfBuffer(s32 buffer);

// Two frames are made in a screen refresh, one for each view.
bool Doubling();

} // namespace Core::Godzilla::SplitScreen
