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
// second controller, and the battle starts. After it the winner is named and the stage list opens
// again. These are Offline Versus' screens, in its King of the Monsters mode.
//
// Set GZ_SPLIT=0 to switch it off, GZ_SPLIT=box for two uncropped 16:9 pictures.

#pragma once

#include <string>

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
        Join,   // waiting for both players
        Stage,  // player 1 chooses the stage
        Pick,   // whose turn it is in the kaiju list
        Result, // who won
    };
    Kind kind = Kind::None;
    bool joined[2]{};
    bool controller2 = false;
    u32 picks = 0;  // kaiju picked so far
    u32 winner = 0; // 1 or 2; 0: a draw
};

Prompt GetPrompt();

// Before the game is loaded: not switched off by GZ_SPLIT.
bool MayBeUsed();

// The view the game draws this frame, as ViewOfBuffer. On the game's main thread only.
s32 DrawnView();

// Off until Apply has hooked the game.
Layout GetLayout();

// Hooks the game's code (version 01.01). False, with nothing changed, if any of it is not as
// expected.
bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message);

// The game's render thread queues a flip of this display buffer.
void OnFlipQueued(u32 buffer);

// The view in this display buffer: 0 (player 1), 1 (player 2) or FullScreen.
s32 ViewOfBuffer(s32 buffer);

// The players' views are being shown side by side: every other frame has another camera.
bool Splitting();

} // namespace Core::Godzilla::SplitScreen
