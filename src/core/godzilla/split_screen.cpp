// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <string_view>

#include <fmt/format.h>

#include "common/logging/log.h"
#include "core/godzilla/aspect.h"
#include "core/godzilla/split_screen.h"

namespace Core::Godzilla::SplitScreen {

namespace {

// Addresses in the 01.01 executable, as linked at 0x400000.
constexpr u64 LinkBase = 0x400000;

// Functions.
constexpr u64 SpawnTask = 0x57d090;
constexpr u64 GetTask = 0x57cf90;
constexpr u64 AddCamera = 0x496c30;
constexpr u64 SelectCamera = 0x496d20;
constexpr u64 UpdateFrame = 0x577eb0;
constexpr u64 DrawFrame = 0x578550;
constexpr u64 EndFrame = 0x6463a0;
constexpr u64 ReadMenuInput = 0x41d580;
constexpr u64 FindText = 0x43f250;
constexpr u64 AddTextOffline = 0x6e4cc0; // Offline Versus' version of the next one
constexpr u64 StickX = 0x56bdd0;
constexpr u64 StickY = 0x56bdf0;
constexpr u64 SetCamera = 0x600430;
constexpr u64 UpdateMarkers = 0x5b3d80;
constexpr u64 UpdateMap = 0x5b12a0;

// Data.
constexpr u64 Players = 0xac08a0;      // kaiju*[4]
constexpr u64 BattleCamera = 0xac0898; // the camera the rest of the game talks to
constexpr u64 CameraListBegin = 0xac0900;
constexpr u64 CameraListEnd = 0xac0908;
constexpr u64 CameraSelected = 0xac0918;
constexpr u64 Online = 0xac3350;
constexpr u64 Pads = 0xe183e0 + 0xee50;
constexpr u64 PadBytes = 0x270;
constexpr u64 PadPressed = 0x1d0;
constexpr u64 Pad2Handle = Pads + PadBytes + 0x250;
constexpr u64 AcceptButton = 0xe183e0 + 0xf830;
constexpr u64 CancelButton = AcceptButton + 4;
constexpr u64 OfflineVersusChosen = 0xf3eb9c;   // its screens are the ones being used
constexpr u64 OfflineVersusMode = 0xf3f7ac;     // 0: King of the Monsters
constexpr u64 OfflineVersusList = 0xf3f7ad;     // 1: its modes, 2: its difficulties
constexpr u64 OfflineVersusRules = 0xf3f7ae;    // 0.3: which of its new modes, 0 for none
constexpr u64 OfflineVersusSettings = 0xf3ff90; // -> [3]: the difficulty
constexpr u64 ToMainMenu = 0x42cd60;            // loads a menu after a battle and gives its number
constexpr u64 ToVsMenu = 0x438200;
constexpr u64 OfflineVersusPicks = 0xf3eb02; // Offline Versus: kaiju picked so far
constexpr u64 OfflineVersusMatch = 0xf3eb98; // Offline Versus: a match is on

constexpr u64 FighterNames = 0xe13e5c; // as the gauges show them
constexpr u64 FighterNameBytes = 0x24;
constexpr u64 Fighters = 0xb9aa10;
constexpr u64 FighterBytes = 0xd0;
constexpr u64 FighterMarker = 0xc4; // where the gauges mark it, -960 to 960

constexpr u32 BattleCameraTask = 0x601;

// Offsets in a battle camera.
constexpr u64 CameraTarget = 0x970;
constexpr u64 CameraFlags = 0x1c8; // bit 0: not drawn
constexpr u64 LensDirty = 0x560 + 0x3b0;
constexpr u64 LensAspect = 0x560 + 0x3b8;
constexpr u64 LensAspectUsed = 0x560 + 0x40 + 0x29c;

// Offsets in the application.
constexpr u64 StepsDue = 0x330; // from the screen refreshes since the last frame
constexpr u64 StepsMost = 0x340;
constexpr u64 StepsHeld = 0x110d0;

// Offsets in the gauges.
constexpr u64 GaugeOrder = 0x471cc; // fighters: the one it is made for, then the others

// Offsets in a menu.
constexpr u64 MenuPhase = 0x98;
constexpr u64 MenuState = 0x9a;
constexpr u64 MenuTextHandle = 0x3c0;
constexpr u64 MenuText = 0x3c8;
constexpr u64 MenuBoard = 0x3d8;
constexpr u64 ListRow = 0x1d0; // in the two above
constexpr u64 MenuPressed = 0x3e0;
constexpr u64 MenuHeld = 0x3e4;
constexpr u64 MenuRepeat = 0x3e8;

constexpr u16 PhaseOpen = 2;
constexpr u16 VsMenuChoosing = 0x10;
constexpr u32 StartButton = 0x1000; // Offline Versus' "start the match" in the kaiju list

// Offsets in a battle and its phases.
constexpr u64 BattlePhase = 0x98; // and its step, 16 bits each
constexpr u32 PhaseLeave = 0xf;
constexpr u64 KaijuDefeated = 0x63d;
constexpr u8 DefeatedBit = 0x10;
constexpr u32 ResultSteps = 300;     // how long the winner is shown
constexpr u32 ResultLeastSteps = 90; // before a button ends it
constexpr u32 LastStockRow = 2;
constexpr u32 SplitRow = 4;
constexpr u32 JoinedFrames = 30;

// The versions of Offline Versus this works with.
struct OfflineVersusVersion {
    const char* name;
    std::array<u8, 5> code; // at OfflineVersusAt, where the game calls 0x57d1e0
    u64 add_text;           // the game's own "add a line of text", past Offline Versus' hook.
                            // 0: it moves between versions, so it is looked for
    u64 name_fighters;      // gives the fighters their names: "Player", "CPU 1" and so on
    bool has_rules;         // has OfflineVersusRules
};

constexpr u64 OfflineVersusAt = 0x4a7985;
constexpr std::array<OfflineVersusVersion, 2> OfflineVersusVersions{{
    {"0.3 or newer", {0xe8, 0x87, 0xeb, 0x10, 0x00}, 0, 0x71b8d3, true},
    {"0.2", {0xe8, 0x4a, 0xd5, 0x25, 0x00}, 0x6e5077, 0x71b88e, false},
}};
// How the two begin.
constexpr std::array<u8, 6> AddTextCode{0x55, 0x48, 0x89, 0xe5, 0x41, 0x57};
constexpr u64 AddTextEnd = 0x6e5100; // end of the place Offline Versus uses there
constexpr std::array<u8, 2> NameFightersCode{0xc7, 0x05};

enum class Session {
    None,
    Joining,
    Accepting, // both joined, the menu is told so
    Joined,
};

u8* g_image = nullptr; // what is at LinkBase
Layout g_layout = Layout::Off;
OfflineVersusVersion g_versus{};
float g_screen = 16.0f / 9.0f; // the shape of the whole picture

// Written on the game's main thread, read there and by the stubs.
u64 g_second_camera = 0;
s32 g_second_index = 0;
s32 g_draw_view = FullScreen;
s32 g_turn = 0;
u32 g_frames = 0; // with two views
u32 g_frames_still = 0;
bool g_active = false;
bool g_was_active = false;

Session g_session = Session::None;
bool g_joined[2]{};
u32 g_joined_frames = 0;
bool g_next_round = false; // the VS menu goes to the stage list by itself
u32 g_result_steps = 0;    // left to show the winner
u32 g_winner = 0;
u8 g_last_picks = 0;

std::mutex g_prompt_mutex;
Prompt g_prompt;
std::chrono::steady_clock::time_point g_prompt_time;

// Written by a stub on the game's render thread, read there.
s32 g_flip_view = FullScreen;

std::array<std::atomic<s32>, 16> g_buffer_views{};

template <typename T>
T& At(u64 address) {
    return *reinterpret_cast<T*>(g_image + (address - LinkBase));
}

template <typename T>
T& Field(u64 object, u64 offset) {
    return *reinterpret_cast<T*>(object + offset);
}

template <typename Function>
Function Guest(u64 address) {
    return reinterpret_cast<Function>(g_image + (address - LinkBase));
}

void Select(s32 index) {
    Guest<PS4_SYSV_ABI void (*)(s32)>(SelectCamera)(index);
}

bool Wanted() {
    return g_layout != Layout::Off && g_session == Session::Joined && At<s32>(Online) == 0 &&
           At<u8>(OfflineVersusMatch) != 0 && At<s32>(Pad2Handle) >= 0;
}

// The camera list belongs to the battle: when it goes, so did our camera.
bool SecondCameraListed() {
    if (!g_second_camera) {
        return false;
    }
    const u64 begin = At<u64>(CameraListBegin);
    const u64 end = At<u64>(CameraListEnd);
    const u64 entry = begin + u64(g_second_index) * 16;
    if (!begin || entry + 16 > end || *reinterpret_cast<u64*>(entry) != g_second_camera) {
        g_second_camera = 0;
        return false;
    }
    return true;
}

void SetAspect(u64 camera, float aspect) {
    if (Field<float>(camera, LensAspect) != aspect ||
        Field<float>(camera, LensAspectUsed) != aspect) {
        Field<float>(camera, LensAspect) = aspect;
        Field<u8>(camera, LensDirty) = 1;
    }
}

// The game steps as often as the screen was refreshed since its last frame, which can be never.
bool WillStep(u64 application) {
    return std::min(Field<s32>(application, StepsDue), Field<s32>(application, StepsMost)) > 0 &&
           Field<s32>(application, StepsHeld) == 0;
}

// Before the game steps: pick the camera for this frame, so that all that is worked out for the
// active camera (markers, billboards) and the picture agree.
PS4_SYSV_ABI void OnUpdate(u64 application) {
    g_active = false;
    g_draw_view = FullScreen;
    if (!SecondCameraListed()) {
        return;
    }
    const u64 first = At<u64>(BattleCamera);
    const s32 selected = At<s32>(CameraSelected);
    const bool ours = selected == 0 || selected == g_second_index;
    if (!first || first == g_second_camera) {
        return;
    }
    g_active = ours && Wanted() && At<u64>(Players + 8) != 0 &&
               Field<u64>(g_second_camera, CameraTarget) != 0 &&
               Field<u64>(first, CameraTarget) != 0;
    const bool ended = g_was_active && !g_active;
    if (g_active != g_was_active) {
        LOG_INFO(Core, "Godzilla split screen: {} ({} frames, {} without a step)",
                 g_active ? "two views" : "one view", g_frames, g_frames_still);
        g_was_active = g_active;
    }
    if (!g_active) {
        if (selected == g_second_index || (ended && selected == 0)) {
            Select(0); // also puts the second camera away again
        }
        SetAspect(first, g_screen);
        return;
    }
    // The gauges and the map are worked out in a step, for the view it was made for: without one,
    // draw that view again, or they would be shown to the wrong player for a frame.
    ++g_frames;
    if (WillStep(application)) {
        g_turn ^= 1;
    } else {
        ++g_frames_still;
    }
    const s32 turn = g_turn;
    Select(turn ? g_second_index : 0);
    // A camera that is not drawn ignores its player's stick: let both listen while they update.
    Field<u32>(first, CameraFlags) &= ~1u;
    Field<u32>(g_second_camera, CameraFlags) &= ~1u;
    const float aspect = g_layout == Layout::Fill ? g_screen * 0.5f : g_screen;
    SetAspect(first, aspect);
    SetAspect(g_second_camera, aspect);
    g_draw_view = turn;
}

// Before the game draws: only this frame's camera.
PS4_SYSV_ABI void OnDraw() {
    if (!g_active) {
        return;
    }
    // The step may have ended the battle or cut to another camera.
    const s32 selected = At<s32>(CameraSelected);
    if (!SecondCameraListed() || At<u64>(BattleCamera) == 0 ||
        (selected != 0 && selected != g_second_index)) {
        g_active = false;
        g_draw_view = FullScreen;
        if (g_second_camera) {
            Select(selected);
        }
        return;
    }
    Select(g_draw_view ? g_second_index : 0);
}

// In place of the battle's "select camera 0", after it has listed its own cameras.
PS4_SYSV_ABI void OnBattleStart() {
    Select(0);
    g_second_camera = 0;
    if (!Wanted()) {
        LOG_INFO(Core,
                 "Godzilla split screen: not used in this battle (joined {}, offline {}, Offline "
                 "Versus match {}, controller 2 {})",
                 g_session == Session::Joined, At<s32>(Online) == 0,
                 At<u8>(OfflineVersusMatch) != 0, At<s32>(Pad2Handle) >= 0);
        return;
    }
    const u64 first = At<u64>(BattleCamera);
    const auto handle = Guest<PS4_SYSV_ABI u32 (*)(u32, u32, u32, u32, u64, u64, u64)>(SpawnTask)(
        BattleCameraTask, 0, 0xffffffff, 0, 0, 0, 0);
    const u64 second = Guest<PS4_SYSV_ABI u64 (*)(u32)>(GetTask)(handle);
    At<u64>(BattleCamera) = first; // the constructor takes this place
    if (!second || second == first) {
        LOG_ERROR(Core, "Godzilla split screen: the second camera was not created");
        Select(0);
        return;
    }
    Guest<PS4_SYSV_ABI void (*)(u64)>(AddCamera)(second);
    g_second_index = s32((At<u64>(CameraListEnd) - At<u64>(CameraListBegin)) / 16) - 1;
    g_second_camera = second;
    Select(0);
    LOG_INFO(Core, "Godzilla split screen: second camera created (number {})", g_second_index);
}

// In place of 0x49b2f0: who plays this kaiju. 0: its controller, 1: the CPU.
PS4_SYSV_ABI void OnPickControl(u64 control) {
    const u64 kaiju = Field<u64>(control, 0x70);
    const u32 player = Field<u32>(kaiju, 0x704);
    const bool human = player == 0 || At<s32>(Online) != 0 || (player == 1 && Wanted());
    Field<u32>(control, 0xa0) = human ? 0 : 1;
    if (player == 1) {
        LOG_INFO(Core, "Godzilla split screen: player 2 is {}", human ? "a person" : "the CPU");
    }
}

void ShowPrompt(Prompt::Kind kind) {
    std::scoped_lock lock{g_prompt_mutex};
    g_prompt.kind = kind;
    g_prompt.joined[0] = g_joined[0];
    g_prompt.joined[1] = g_joined[1];
    g_prompt.controller2 = At<s32>(Pad2Handle) >= 0;
    g_prompt.picks = At<u8>(OfflineVersusPicks);
    g_prompt.winner = g_winner;
    g_prompt_time = std::chrono::steady_clock::now();
}

void MenuInput(u64 menu) {
    Guest<PS4_SYSV_ABI void (*)(u64)>(ReadMenuInput)(menu);
}

// Our row fades and moves with the row above Offline Versus' own.
void FollowStockRow(u64 menu) {
    const u64 text = Field<u64>(menu, MenuText);
    if (!text ||
        Guest<PS4_SYSV_ABI u64 (*)(u32)>(GetTask)(Field<u32>(menu, MenuTextHandle)) != text) {
        return;
    }
    const auto find = Guest<PS4_SYSV_ABI u64 (*)(u64, u32)>(FindText);
    const u64 stock = find(text, LastStockRow);
    const u64 ours = find(text, SplitRow);
    if (!stock || !ours) {
        return;
    }
    Field<u16>(ours, 0x192) = Field<u16>(stock, 0x192);
    Field<u32>(ours, 0x1b0) = Field<u32>(stock, 0x1b0);
    Field<u32>(ours, 0x1b4) = Field<u32>(stock, 0x1b4);
    Field<u32>(ours, 0xdc) = Field<u32>(stock, 0xdc);
}

// In place of the VS MODE menu's call that reads the controller.
PS4_SYSV_ABI void OnVsMenuInput(u64 menu) {
    MenuInput(menu);
    FollowStockRow(menu);
    const u16 state = Field<u16>(menu, MenuState);
    if (g_session == Session::Joined) {
        // The menu is in its opening state also while it closes for the kaiju list.
        if (state != VsMenuChoosing) {
            if (Field<u16>(menu, MenuPhase) == PhaseOpen && state != 0 && !g_next_round) {
                ShowPrompt(Prompt::Kind::Stage);
            }
        } else if (g_next_round) {
            // Back from a battle or the kaiju list: choose our row again for them.
            g_next_round = false;
            g_session = Session::Accepting;
            g_joined[0] = g_joined[1] = true;
            g_joined_frames = JoinedFrames;
            for (const u64 list : {MenuBoard, MenuText}) {
                if (const u64 object = Field<u64>(menu, list)) {
                    Field<u32>(object, ListRow) = SplitRow;
                }
            }
        } else {
            g_session = Session::None; // back out of the stage list
        }
    }
    if (g_session != Session::Joining && g_session != Session::Accepting) {
        return;
    }
    Field<u32>(menu, MenuPressed) = 0;
    Field<u32>(menu, MenuHeld) = 0;
    Field<u32>(menu, MenuRepeat) = 0;
    if (state != VsMenuChoosing) {
        g_session = Session::None;
        return;
    }
    const u32 accept = At<u32>(AcceptButton);
    const u32 cancel = At<u32>(CancelButton);
    if (At<s32>(Pad2Handle) < 0) {
        g_joined[1] = false;
    }
    if (g_joined[0] && g_joined[1]) {
        // Both names stay lit for a moment, then the menu sees its row chosen.
        if (++g_joined_frames >= JoinedFrames) {
            g_session = Session::Accepting;
            Field<u32>(menu, MenuPressed) = accept;
            return;
        }
    } else {
        g_joined_frames = 0;
        for (u32 player = 0; player < 2; ++player) {
            const u32 pressed = At<u32>(Pads + player * PadBytes + PadPressed);
            if (player == 1 && At<s32>(Pad2Handle) < 0) {
                break;
            }
            if (pressed & cancel) {
                if (player == 0 && !g_joined[0]) {
                    g_session = Session::None;
                    return;
                }
                g_joined[player] = false;
            } else if (pressed & accept) {
                g_joined[player] = true;
            }
        }
    }
    ShowPrompt(Prompt::Kind::Join);
}

// The Split Screen row was chosen. True: both have joined, go on to the stage list.
PS4_SYSV_ABI bool OnSplitRow() {
    if (g_session == Session::Accepting) {
        g_session = Session::Joined;
        g_next_round = false;
        // What the lists of modes and difficulties would set: everyone for themselves, normal.
        At<u8>(OfflineVersusMode) = 0;
        At<u8>(OfflineVersusList) = 0;
        if (g_versus.has_rules) {
            At<u8>(OfflineVersusRules) = 0;
        }
        if (const u64 settings = At<u64>(OfflineVersusSettings)) {
            Field<u8>(settings, 3) = 0;
        }
        LOG_INFO(Core, "Godzilla split screen: both players joined");
        return true;
    }
    g_session = Session::Joining;
    g_joined[0] = g_joined[1] = false;
    g_joined_frames = 0;
    return false;
}

// In place of the stage and kaiju screens' call that reads the controller.
PS4_SYSV_ABI void OnSelectInput(u64 menu) {
    if (g_session != Session::Joined || At<u8>(OfflineVersusChosen) == 0) {
        MenuInput(menu);
        return;
    }
    // The call reads the first controller: for player 2's pick, put the second in its place.
    const bool second = At<u8>(OfflineVersusPicks) == 1 && At<s32>(Pad2Handle) >= 0;
    const auto swap = [] {
        u8* pads = &At<u8>(Pads);
        std::swap_ranges(pads, pads + PadBytes, pads + PadBytes);
    };
    if (second) {
        swap();
    }
    MenuInput(menu);
    if (second) {
        swap();
    }
    // Coming back from here or from the battle, the VS menu opens the stage list again.
    g_next_round = true;
    const u16 state = Field<u16>(menu, MenuState);
    const u8 picks = At<u8>(OfflineVersusPicks);
    if (picks >= 2) {
        // Both have their kaiju.
        Field<u32>(menu, MenuPressed) = StartButton;
        Field<u32>(menu, MenuHeld) = 0;
        Field<u32>(menu, MenuRepeat) = 0;
    }
    if (picks != g_last_picks) {
        g_last_picks = picks;
        LOG_INFO(Core, "Godzilla split screen: {} kaiju picked", picks);
    }
    // The list of kaiju and those of a kaiju's variants.
    if (Field<u16>(menu, MenuPhase) == PhaseOpen && picks < 2 &&
        (state < 0x60 || (state >= 0x80 && state < 0xa0))) {
        ShowPrompt(Prompt::Kind::Pick);
    }
}

bool Defeated(u32 player) {
    const u64 kaiju = At<u64>(Players + player * 8);
    return !kaiju || (Field<u8>(kaiju, KaijuDefeated) & DefeatedBit) != 0;
}

// The battle is over, `phase` is what the game does next: its own victory or defeat of player 1.
// After ours it leaves at once, as the game does in some of its modes.
PS4_SYSV_ABI void OnBattleOver(u64 battle, u32 phase) {
    if (g_session != Session::Joined || At<u8>(OfflineVersusMatch) == 0) {
        Field<u32>(battle, BattlePhase) = phase;
        return;
    }
    const bool first = Defeated(0);
    const bool second = Defeated(1);
    g_winner = first == second ? 0 : (first ? 2 : 1);
    g_result_steps = ResultSteps;
    Field<u32>(battle, BattlePhase) = PhaseLeave;
    LOG_INFO(Core, "Godzilla split screen: battle over, winner {}", g_winner);
}

// Every step of a battle that is being left. True: not yet.
PS4_SYSV_ABI bool OnLeaveBattle() {
    if (g_result_steps == 0) {
        return false;
    }
    --g_result_steps;
    const u32 pressed = At<u32>(Pads + PadPressed) |
                        (At<s32>(Pad2Handle) >= 0 ? At<u32>(Pads + PadBytes + PadPressed) : 0);
    if (g_result_steps < ResultSteps - ResultLeastSteps && (pressed & At<u32>(AcceptButton)) != 0) {
        g_result_steps = 0;
    }
    ShowPrompt(Prompt::Kind::Result);
    return true;
}

// In place of "load the main menu" after a battle. Gives the number of the menu.
PS4_SYSV_ABI u32 OnNextMenu() {
    const bool ours = g_session == Session::Joined && At<s32>(Online) == 0;
    g_next_round = ours;
    return Guest<PS4_SYSV_ABI u32 (*)()>(ours ? ToVsMenu : ToMainMenu)();
}

// After Offline Versus has named the fighters of a battle, before the gauges are made.
PS4_SYSV_ABI void OnNamed() {
    if (g_session != Session::Joined || At<s32>(Online) != 0 || At<s32>(Pad2Handle) < 0) {
        return;
    }
    constexpr std::array<std::string_view, 2> Names{"Player 1", "Player 2"};
    for (u64 i = 0; i < Names.size(); ++i) {
        char* name = &At<char>(FighterNames + i * FighterNameBytes);
        std::memset(name, 0, FighterNameBytes);
        std::memcpy(name, Names[i].data(), Names[i].size());
    }
}

// A half of the screen is half as wide as the picture the gauges are made for. All that a battle
// between two shows is in the left half of that picture: show that half, not all of it squeezed.
bool GaugesAreHalved() {
    return g_active && g_layout == Layout::Fill;
}

// In place of the gauges' "set the camera". `camera` begins with its matrices, which are for row
// vectors: view, projection and both.
PS4_SYSV_ABI void OnGaugeCamera(u64 graphics, u64 camera) {
    constexpr u64 Projection = 0x30;
    constexpr u64 Both = 0x70;
    if (GaugesAreHalved()) {
        // The game keeps the pointer until the next camera is set.
        struct alignas(16) Copy {
            std::array<u8, 0x100> bytes;
        };
        static std::array<Copy, 16> copies;
        static u32 next = 0;
        auto& copy = copies[next++ % copies.size()];
        std::memcpy(copy.bytes.data(), reinterpret_cast<const void*>(camera), copy.bytes.size());
        for (const u64 matrix : {Projection, Both}) {
            for (u64 row = 0; row < 4; ++row) {
                float x;
                float w;
                u8* const at = copy.bytes.data() + matrix + row * 16;
                std::memcpy(&x, at, 4);
                std::memcpy(&w, at + 12, 4);
                x = x * 2.0f + w;
                std::memcpy(at, &x, 4);
            }
        }
        camera = reinterpret_cast<u64>(copy.bytes.data());
    }
    Guest<PS4_SYSV_ABI void (*)(u64, u64)>(SetCamera)(graphics, camera);
}

// In place of the gauges' "move the marks over the fighters": those have to stay over them.
PS4_SYSV_ABI void OnMarkers(u64 gauges) {
    const auto update = Guest<PS4_SYSV_ABI void (*)(u64)>(UpdateMarkers);
    if (!GaugesAreHalved()) {
        update(gauges);
        return;
    }
    std::array<float, 4> stock;
    for (u64 i = 0; i < stock.size(); ++i) {
        float& x = At<float>(Fighters + i * FighterBytes + FighterMarker);
        stock[i] = x;
        x = std::clamp(x, -844.0f, 844.0f) * 0.5f - 480.0f;
    }
    update(gauges);
    for (u64 i = 0; i < stock.size(); ++i) {
        At<float>(Fighters + i * FighterBytes + FighterMarker) = stock[i];
    }
}

// In place of the gauges' "update the map": it has the first fighter in its middle.
PS4_SYSV_ABI void OnMap(u64 gauges) {
    const bool second = g_active && g_draw_view == 1;
    auto* const order = &Field<u32>(gauges, GaugeOrder);
    const std::array<u32, 2> stock{order[0], order[1]};
    if (second && stock[0] == 0 && stock[1] == 1) {
        std::swap(order[0], order[1]);
    }
    Guest<PS4_SYSV_ABI void (*)(u64)>(UpdateMap)(gauges);
    order[0] = stock[0];
    order[1] = stock[1];
}

using AddTextFunction = PS4_SYSV_ABI u64 (*)(u64, u32, u64, const char*, const float*, u64, u64,
                                             u64, u64, u64, u64, u64, u64, u64, u64, u64, u64);

// Only the VS MODE menu's text texture is this high, see weather_menu.cpp.
bool RoomForRows(u64 lines) {
    const u64 fonts = Field<u64>(lines, 0x3d0);
    for (u64 at = fonts ? Field<u64>(fonts, 0) : 0; at && at != fonts; at = Field<u64>(at, 0)) {
        const u64 font = Field<u64>(at, 0x10);
        if (Field<u16>(font, 0) == 0) {
            return Field<u16>(Field<u64>(font, 8), 2) >= 2048;
        }
    }
    return false;
}

// In place of the game's "add a line of text to a menu". Passes on what may be stack arguments,
// as Offline Versus does.
PS4_SYSV_ABI u64 OnAddText(u64 menu, u32 id, u64 group, const char* text, const float* position,
                           u64 r9, u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h, u64 i,
                           u64 j, u64 k) {
    const u64 result = Guest<AddTextFunction>(AddTextOffline)(menu, id, group, text, position, r9,
                                                              a, b, c, d, e, f, g, h, i, j, k);
    // The VS MODE menu's last stock row; Offline Versus puts its own 30 below, ours goes under it.
    if (id == LastStockRow && u32(group) == 0 && text && position && position[0] == -1365.0f &&
        position[1] == 312.0f && RoomForRows(menu)) {
        if (Guest<PS4_SYSV_ABI u64 (*)(u64, u32)>(FindText)(menu, SplitRow)) {
            LOG_WARNING(Core, "Godzilla split screen: the menu already has a text {}", SplitRow);
        }
        alignas(16) const float ours[4]{position[0], 252.0f, position[2], position[3]};
        Guest<AddTextFunction>(g_versus.add_text)(menu, SplitRow, group, "Split Screen", ours, r9,
                                                  a, b, c, d, e, f, g, h, i, j, k);
    }
    return result;
}

class Stub {
public:
    explicit Stub(u8* at) : start{at}, p{at} {}

    Stub& Put(std::initializer_list<u8> bytes) {
        for (const u8 b : bytes) {
            *p++ = b;
        }
        return *this;
    }

    Stub& Pointer(const void* value) {
        const u64 v = reinterpret_cast<u64>(value);
        std::memcpy(p, &v, 8);
        p += 8;
        return *this;
    }

    Stub& Call(const void* function) { // movabs rax, function; call rax
        Put({0x48, 0xb8});
        Pointer(function);
        return Put({0xff, 0xd0});
    }

    Stub& Rel32(const u8* target) {
        const s64 rel = target - (p + 4);
        ok = ok && rel >= std::numeric_limits<s32>::min() && rel <= std::numeric_limits<s32>::max();
        const s32 v = static_cast<s32>(rel);
        std::memcpy(p, &v, 4);
        p += 4;
        return *this;
    }

    Stub& Jump(u64 address) {
        Put({0xe9});
        return Rel32(g_image + (address - LinkBase));
    }

    u8* start;
    u8* p;
    bool ok = true;
};

struct Site {
    u64 address;
    u32 bytes; // replaced: a jmp or call, then nops
    bool call;
    std::array<u8, 10> expected;
    u32 expected_size;
};

constexpr u32 StubBytes = 64;

enum SiteId : u32 {
    Update1,
    Update2,
    Draw1,
    Draw2,
    PickControl,
    BattleStart,
    PickTarget,
    StickX1,
    StickY1,
    StickX2,
    StickY2,
    EndFrameQueued,
    EndFrameRun,
    VsMenuInput,
    SelectInput,
    AddTextLine,
    ChooseRow,
    LastRow,
    RowCount,
    RowHelp,
    BattleWon,
    BattleLost,
    LeaveBattle,
    NextMenu,
    NamesSet,
    GaugeCamera1,
    GaugeCamera2,
    GaugeCamera3,
    GaugeCamera4,
    Markers,
    Map,
    SiteCount,
};

// clang-format off
constexpr std::array<Site, SiteCount> Sites{{
    {0x578793, 5, true,  {0xe8, 0x18, 0xf7, 0xff, 0xff}, 5},
    {0x578813, 5, true,  {0xe8, 0x98, 0xf6, 0xff, 0xff}, 5},
    {0x57879b, 5, true,  {0xe8, 0xb0, 0xfd, 0xff, 0xff}, 5},
    {0x57881b, 5, true,  {0xe8, 0x30, 0xfd, 0xff, 0xff}, 5},
    {0x49b2f0, 5, false, {0x48, 0x8b, 0x47, 0x70, 0x83, 0xb8, 0x04, 0x07}, 8},
    {0x49fbc6, 5, true,  {0xe8, 0x55, 0x71, 0xff, 0xff}, 5},
    {0x4a00c9, 7, false, {0x48, 0x8d, 0x05, 0xd0, 0x07, 0x62, 0x00}, 7},
    {0x4a1214, 6, false, {0x31, 0xff, 0x48, 0x83, 0xc4, 0x08}, 6},
    {0x4a1264, 6, false, {0x31, 0xff, 0x48, 0x83, 0xc4, 0x08}, 6},
    {0x4a12b7, 5, true,  {0xe8, 0x14, 0xab, 0x0c, 0x00}, 5},
    {0x4a14e7, 5, true,  {0xe8, 0x04, 0xa9, 0x0c, 0x00}, 5},
    {0x615d01, 6, true,  {0xc7, 0x02, 0x17, 0x00, 0x00, 0x00}, 6},
    {0x5f3412, 5, true,  {0xe8, 0x89, 0x2f, 0x05, 0x00}, 5},
    {0x431f29, 5, true,  {0xe8, 0x52, 0xb6, 0xfe, 0xff}, 5},
    {0x41faf9, 5, true,  {0xe8, 0x82, 0xda, 0xff, 0xff}, 5},
    // From here on Offline Versus' code.
    {0x43efd0, 5, false, {0xe9, 0xeb, 0x5c, 0x2a, 0x00, 0x90}, 6},
    {0x4329d3, 5, false, {0xe9, 0x18, 0xcb, 0xfe, 0xff}, 5},
    // Immediates: the menu's rows, and the help text for rows past the stock three.
    {0x4330ba, 0, false, {0xb9, 0x03, 0x00, 0x00, 0x00}, 5},
    {0x4333da, 0, false, {0x83, 0xf9, 0x04}, 3},
    {0x41f585, 0, false, {0x83, 0xf9, 0x03, 0x75, 0x0a}, 5},
    // The game's again.
    {0x543774, 10, true, {0xc7, 0x83, 0x98, 0x00, 0x00, 0x00, 0x0c, 0x00, 0x00, 0x00}, 10},
    {0x54381f, 10, true, {0xc7, 0x83, 0x98, 0x00, 0x00, 0x00, 0x0d, 0x00, 0x00, 0x00}, 10},
    {0x545175, 5, true,  {0xe8, 0xe6, 0x64, 0xf1, 0xff}, 5},
    {0x54523d, 5, true,  {0xe8, 0x1e, 0x7b, 0xee, 0xff}, 5},
    {0x56c5ea, 5, true,  {0xe8}, 1}, // Offline Versus' call of its name_fighters
    {0x5b51ac, 5, true,  {0xe8, 0x7f, 0xb2, 0x04, 0x00}, 5},
    {0x5b51f0, 5, true,  {0xe8, 0x3b, 0xb2, 0x04, 0x00}, 5},
    {0x5b523a, 5, true,  {0xe8, 0xf1, 0xb1, 0x04, 0x00}, 5},
    {0x5b526d, 5, true,  {0xe8, 0xbe, 0xb1, 0x04, 0x00}, 5},
    {0x5b3cf0, 5, true,  {0xe8, 0x8b, 0x00, 0x00, 0x00}, 5},
    {0x5b3c9c, 5, true,  {0xe8, 0xff, 0xd5, 0xff, 0xff}, 5},
}};
// clang-format on

void HostThenJump(Stub& stub, const void* function, u64 next) {
    stub.Put({0x57}).Call(function).Put({0x5f}).Jump(next); // push rdi; ...; pop rdi
}

void HostOnly(Stub& stub, const void* function) {
    // sub rsp, 8; call; add rsp, 8; ret
    stub.Put({0x48, 0x83, 0xec, 0x08}).Call(function).Put({0x48, 0x83, 0xc4, 0x08, 0xc3});
}

// edi = the controller of the camera in rbx: 1 for the second camera, else 0.
void PadOfCamera(Stub& stub) {
    stub.Put({0x31, 0xff});                                     // xor edi, edi
    stub.Put({0x48, 0xb8}).Pointer(&g_second_camera);           // movabs rax, &g_second_camera
    stub.Put({0x48, 0x39, 0x18}).Put({0x40, 0x0f, 0x94, 0xc7}); // cmp [rax], rbx; sete dil
}

void Emit(SiteId id, Stub& stub) {
    switch (id) {
    case Update1:
    case Update2:
        return HostThenJump(stub, reinterpret_cast<const void*>(&OnUpdate), UpdateFrame);
    case Draw1:
    case Draw2:
        return HostThenJump(stub, reinterpret_cast<const void*>(&OnDraw), DrawFrame);
    case PickControl:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnPickControl));
    case BattleStart:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnBattleStart));
    case PickTarget:
        // rax = the entry of Players that the camera in rbx follows
        stub.Put({0x48, 0xb8}).Pointer(&g_second_camera); // movabs rax, &g_second_camera
        stub.Put({0x48, 0x39, 0x18});                     // cmp [rax], rbx
        stub.Put({0x48, 0x8d, 0x05}).Rel32(g_image + (Players - LinkBase)); // lea rax, [Players]
        stub.Put({0x75, 0x04, 0x48, 0x83, 0xc0, 0x08});                     // jne +4; add rax, 8
        stub.Jump(0x4a00d0);
        return;
    case StickX1:
    case StickY1:
        PadOfCamera(stub);
        stub.Put({0x48, 0x83, 0xc4, 0x08}); // add rsp, 8
        stub.Jump(id == StickX1 ? 0x4a121a : 0x4a126a);
        return;
    case StickX2:
    case StickY2:
        PadOfCamera(stub);
        stub.Jump(id == StickX2 ? StickX : StickY);
        return;
    case EndFrameQueued:
        stub.Put({0xc7, 0x02, 0x17, 0x00, 0x00, 0x00}); // mov dword [rdx], 0x17
        stub.Put({0x48, 0xb8}).Pointer(&g_draw_view);   // movabs rax, &g_draw_view
        stub.Put({0x8b, 0x00, 0x89, 0x42, 0x08, 0xc3}); // mov eax, [rax]; mov [rdx + 8], eax; ret
        return;
    case EndFrameRun:
        stub.Put({0x8b, 0x42, 0x08});                 // mov eax, [rdx + 8]
        stub.Put({0x48, 0xb9}).Pointer(&g_flip_view); // movabs rcx, &g_flip_view
        stub.Put({0x89, 0x01});                       // mov [rcx], eax
        stub.Jump(EndFrame);
        return;
    case VsMenuInput:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnVsMenuInput));
    case SelectInput:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnSelectInput));
    case AddTextLine:
        // movabs rax, OnAddText; jmp rax: the caller's stack arguments stay where they are
        stub.Put({0x48, 0xb8}).Pointer(reinterpret_cast<const void*>(&OnAddText));
        stub.Put({0xff, 0xe0});
        return;
    case ChooseRow:
        stub.Put({0x83, 0xfa, u8(SplitRow), 0x0f, 0x85}); // cmp edx, SplitRow; jne
        stub.Rel32(g_image + (0x41f4f0 - LinkBase));      // Offline Versus' handler
        stub.Call(reinterpret_cast<const void*>(&OnSplitRow));
        stub.Put({0x84, 0xc0, 0x0f, 0x85});          // test al, al; jnz
        stub.Rel32(g_image + (0x56f1df - LinkBase)); // Offline Versus' way to the stage list
        stub.Jump(0x4337a3);                         // the end of the menu's update
        return;
    case BattleWon:
    case BattleLost:
        stub.Put({0x48, 0x89, 0xdf, 0xbe, u8(id == BattleWon ? 0xc : 0xd), 0x00, 0x00,
                  0x00}); // mov rdi, rbx; mov esi, phase
        return HostOnly(stub, reinterpret_cast<const void*>(&OnBattleOver));
    case LeaveBattle:
        stub.Put({0x48, 0x83, 0xec, 0x08, 0xe8}); // sub rsp, 8; call what was called here
        stub.Rel32(g_image + (0x45b660 - LinkBase));
        stub.Call(reinterpret_cast<const void*>(&OnLeaveBattle));
        stub.Put({0x48, 0x83, 0xc4, 0x08});       // add rsp, 8
        stub.Put({0x84, 0xc0, 0x75, 0x01, 0xc3}); // test al, al; jnz +1; ret
        stub.Put({0x48, 0x83, 0xc4, 0x08});       // add rsp, 8: not back there
        stub.Jump(0x54526b);                      // the end of the step
        return;
    case NextMenu:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnNextMenu));
    case NamesSet:
        // The code around keeps values in registers and has no aligned stack.
        stub.Put({0x55, 0x48, 0x89, 0xe5, 0x57, 0x56, 0x52, 0x51}); // push rbp, ..., rcx
        stub.Put({0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53}); // push r8 ... r11
        stub.Put({0x48, 0x83, 0xe4, 0xf0, 0xe8});                   // and rsp, -16; call
        stub.Rel32(g_image + (g_versus.name_fighters - LinkBase));
        stub.Call(reinterpret_cast<const void*>(&OnNamed));
        stub.Put({0x48, 0x8d, 0x65, 0xc0});                         // lea rsp, [rbp - 64]
        stub.Put({0x41, 0x5b, 0x41, 0x5a, 0x41, 0x59, 0x41, 0x58}); // pop r11 ... r8
        stub.Put({0x59, 0x5a, 0x5e, 0x5f, 0x5d, 0xc3});             // pop rcx, ..., rbp; ret
        return;
    case GaugeCamera1:
    case GaugeCamera2:
    case GaugeCamera3:
    case GaugeCamera4:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnGaugeCamera));
    case Markers:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnMarkers));
    case Map:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnMap));
    case LastRow:
    case RowCount:
    case RowHelp:
        return;
    default:
        stub.ok = false;
    }
}

Layout ReadLayout() {
    const char* text = std::getenv("GZ_SPLIT");
    const std::string_view value = text ? text : "";
    if (value == "0" || value == "off") {
        return Layout::Off;
    }
    return value == "box" ? Layout::Box : Layout::Fill;
}

} // namespace

Prompt GetPrompt() {
    std::scoped_lock lock{g_prompt_mutex};
    // A menu that is on screen asks every frame.
    if (std::chrono::steady_clock::now() - g_prompt_time > std::chrono::milliseconds(300)) {
        return {};
    }
    return g_prompt;
}

bool MayBeUsed() {
    return ReadLayout() != Layout::Off;
}

s32 DrawnView() {
    return g_draw_view;
}

Layout GetLayout() {
    return g_layout;
}

bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message) {
    for (auto& view : g_buffer_views) {
        view.store(FullScreen, std::memory_order_relaxed);
    }
    const Layout layout = ReadLayout();
    if (layout == Layout::Off) {
        *message = "split screen: switched off (GZ_SPLIT)";
        return false;
    }
    const auto is_at = [&](u64 address, const auto& bytes) {
        const u64 at = address - LinkBase;
        return at + bytes.size() <= size && std::memcmp(code + at, bytes.data(), bytes.size()) == 0;
    };
    const auto known = std::ranges::find_if(OfflineVersusVersions, [&](const auto& version) {
        return is_at(OfflineVersusAt, version.code);
    });
    if (known == OfflineVersusVersions.end()) {
        *message = "split screen: needs the Offline Versus patch, 0.2 or newer, which is not on";
        return false;
    }
    OfflineVersusVersion versus = *known;
    if (versus.add_text == 0) {
        // 0.3 has it at 0x6e508f, 0.35 at 0x6e50f4. Only a single match is taken.
        u32 found = 0;
        for (u64 at = AddTextOffline; at + AddTextCode.size() <= AddTextEnd; ++at) {
            if (is_at(at, AddTextCode)) {
                versus.add_text = at;
                ++found;
            }
        }
        if (found != 1) {
            versus.add_text = 0;
        }
    }
    // The call that names the fighters has to go where this version has that function.
    const s32 to_names = s32(versus.name_fighters - (Sites[NamesSet].address + 5));
    std::array<u8, 5> names_call{0xe8};
    std::memcpy(names_call.data() + 1, &to_names, 4);
    if (versus.add_text == 0 || !is_at(versus.add_text, AddTextCode) ||
        !is_at(versus.name_fighters, NameFightersCode) ||
        !is_at(Sites[NamesSet].address, names_call)) {
        *message = fmt::format(
            "split screen: this Offline Versus {} is not the one known; not used", versus.name);
        return false;
    }
    for (const auto& site : Sites) {
        const u64 at = site.address - LinkBase;
        if (at + site.expected_size > size ||
            std::memcmp(code + at, site.expected.data(), site.expected_size) != 0) {
            *message = fmt::format("split screen: the code at {:#x} is not as expected (another "
                                   "patch or game version); not used",
                                   site.address);
            return false;
        }
    }
    u8* stubs = allocate(u64(SiteCount) * StubBytes);
    if (!stubs) {
        *message = "split screen: no room for its code";
        return false;
    }
    g_image = code;
    g_versus = versus;
    if (const float screen = Aspect::ScreenAspect(); screen > 0.0f) {
        g_screen = screen;
    }
    std::array<std::array<u8, 10>, SiteCount> replacements{};
    for (u32 i = 0; i < SiteCount; ++i) {
        const auto& site = Sites[i];
        Stub stub{stubs + i * StubBytes};
        Emit(static_cast<SiteId>(i), stub);
        const s64 rel = stub.start - (code + (site.address - LinkBase) + 5);
        if (!stub.ok || stub.p - stub.start > StubBytes || rel < std::numeric_limits<s32>::min() ||
            rel > std::numeric_limits<s32>::max()) {
            *message = "split screen: its code is out of the game's reach";
            return false;
        }
        const s32 rel32 = static_cast<s32>(rel);
        replacements[i].fill(0x90);
        replacements[i][0] = site.call ? 0xe8 : 0xe9;
        std::memcpy(&replacements[i][1], &rel32, 4);
    }
    for (u32 i = 0; i < SiteCount; ++i) {
        std::memcpy(code + (Sites[i].address - LinkBase), replacements[i].data(), Sites[i].bytes);
    }
    code[Sites[LastRow].address - LinkBase + 1] = SplitRow;
    code[Sites[RowCount].address - LinkBase + 2] = SplitRow + 1;
    code[Sites[RowHelp].address - LinkBase + 3] = 0x72; // jne -> jb
    g_layout = layout;
    *message = fmt::format("split screen: ready with Offline Versus {} (VS MODE - Split Screen)",
                           versus.name);
    return true;
}

void OnFlipQueued(u32 buffer) {
    if (buffer < g_buffer_views.size()) {
        const bool half = g_layout != Layout::Off && (g_flip_view == 0 || g_flip_view == 1);
        g_buffer_views[buffer].store(half ? g_flip_view : FullScreen, std::memory_order_release);
    }
}

s32 ViewOfBuffer(s32 buffer) {
    if (g_layout == Layout::Off || buffer < 0 || u32(buffer) >= g_buffer_views.size()) {
        return FullScreen;
    }
    return g_buffer_views[buffer].load(std::memory_order_acquire);
}

bool Splitting() {
    return g_layout != Layout::Off && std::ranges::any_of(g_buffer_views, [](const auto& view) {
               return view.load(std::memory_order_relaxed) != FullScreen;
           });
}

} // namespace Core::Godzilla::SplitScreen
