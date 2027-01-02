// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <fmt/format.h>

#include "common/logging/log.h"
#include "common/path_util.h"
#include "core/godzilla/aspect.h"
#include "core/godzilla/mirror_patch.h"
#include "core/godzilla/pac.h"
#include "core/godzilla/skin_select.h"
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
constexpr u64 SpawnKaiju = 0x56d2b0;      // (number of the fighter)
constexpr u64 UpdateRules = 0x534dc0;     // (rules of the battle, time of the step)
constexpr u64 ObjectDestroyed = 0x573460; // (its kind 1 to 7, ...): a building went down

// Data.
constexpr u64 Players = 0xac08a0;      // kaiju*[4]
constexpr u64 BattleCamera = 0xac0898; // the camera the rest of the game talks to
// "The camera" of the kaiju's scripts (their camera commands), of the battle's camera events and
// of the flag that stops the kaiju's input during them.
constexpr u64 MainCamera = 0xac0890;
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
constexpr u64 OfflineVersusKinds = 0xf3eb04; // and which, 16 bits each
constexpr u64 OfflineVersusRows = 0xf3eb84;  // and, a byte each, 24 and up: a custom character
constexpr u64 OfflineVersusMatch = 0xf3eb98; // Offline Versus: a match is on

constexpr u64 FighterNames = 0xe13e5c; // as the gauges show them
constexpr u64 FighterNameBytes = 0x24;
constexpr u64 Fighters = 0xb9aa10;
constexpr u64 FighterBytes = 0xd0;
constexpr u64 FighterMarker = 0xc4;         // where the gauges mark it, -960 to 960
constexpr u64 StageArea = Fighters + 0x3f0; // and its variant, 32 bits each
constexpr u64 BuildingsAtStart = Fighters + 0x408;
constexpr u64 BuildingsLeft = Fighters + 0x424;
constexpr u64 GeneratorsLeft = Fighters + 0x434; // what God of Destruction's rules count

// Offsets in the rules of a battle.
constexpr u64 RulesWon = 0x9a4;
constexpr u64 RulesLost = 0x9a8;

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
constexpr u64 StepBase = 0x388; // steps in a screen refresh, 1.0; times the speed, the step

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
constexpr u16 PhasePause = 3;
constexpr u32 PauseButton = 0x100000;
constexpr u64 KaijuDefeated = 0x63d;
constexpr u8 DefeatedBit = 0x10;
constexpr u32 ResultSteps = 300;     // how long the winner is shown
constexpr u32 ResultLeastSteps = 90; // before a button ends it
constexpr u32 LastStockRow = 2;
constexpr u32 SplitRow = 4;
constexpr u32 DestructionRow = 5;
constexpr u32 UpButton = 0x10;
constexpr u32 RightButton = 0x20;
constexpr u32 DownButton = 0x40;
constexpr u32 LeftButton = 0x80;
constexpr u32 ScoreSteps = 60 * 60;  // how long a Destruction run's score stays without a button
constexpr u32 AutoPickEvery = 4;     // frames between the presses that pick the unused kaiju
constexpr u32 AutoPickCovered = 240; // frames the list is covered while that happens
// Points for a building by its kind: the game's four sizes, then its special ones.
constexpr std::array<u32, 7> PointsOfKind{100, 200, 400, 1000, 1000, 1000, 1000};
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
    Choosing,  // Destruction: the tier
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
// What the frame's flip is told: FullScreen, or the view, with EarlyFlip if the frame is the first
// of the two of a screen refresh.
constexpr s32 EarlyFlip = 0x100;
s32 g_queue_view = FullScreen;
// Both views at the full rate: the game makes two steps of half the time in a screen refresh, one
// drawn for each player. GZ_SPLIT_FPS=30 keeps a whole step for each frame (every view at half
// the rate).
bool g_double = true;
bool g_scaled = false; // the game's step is half as long now
s32 g_owed = 0;        // half steps not yet made
std::atomic<bool> g_doubling{false};
s32 g_turn = 0;
// The pause menu of a battle in two views: one picture, of the player who paused, who alone has
// the menu.
bool g_pause_sites = false; // its hooks are in
u64 g_battle = 0;           // the battle that asked for its pause button
s32 g_pauser = 0;           // the controller that paused last
s32 g_pause_view = -1;      // 0 or 1 while that pause is shown, else -1
s32 g_menu_pad = 0;         // the controller read where the game asks for the first one
u32 g_frames = 0; // with two views
u32 g_frames_still = 0;
bool g_active = false;
bool g_was_active = false;

Session g_session = Session::None;
bool g_joined[2]{};
u32 g_joined_frames = 0;
bool g_next_round = false; // the VS menu goes to the stage list by itself
u32 g_result_steps = 0;    // left to show the winner
u32 g_result_shown = 0;    // steps it has been shown
u32 g_winner = 0;
u8 g_last_picks = 0;

// Destruction: one player against the clock.
bool g_destruction = false; // its hooks are in
bool g_solo = false;        // the session is one
u32 g_tier = 1;
u32 g_auto_frames = 0;
struct Run {
    bool on = false;
    bool timed_out = false;
    double left = 0.0;
    std::chrono::steady_clock::time_point last;
    u32 points = 0;
    float percent = 0.0f;
    s32 generators = 0; // the most the stage had
    // After it
    bool cleared = false; // nothing was left to destroy
    bool defeated = false;
    bool new_best = false;
    bool has_best = false;
    float best_percent = 0.0f;
    u32 best_points = 0;
};
Run g_run;

// Offline Versus: the file number and the skin letter of each kaiju as it was picked.
struct PickedSkin {
    u8 file = 0; // the NN of chNNa_00.pac
    char letter = 'a';
};
std::mutex g_skins_mutex;
std::array<PickedSkin, 4> g_skins;
u8 g_skins_count = 0;
std::array<u8, 100> g_skin_opens{}; // files the game opened for each number, this match
bool g_skins_ready = false;

std::mutex g_prompt_mutex;
Prompt g_prompt;
std::chrono::steady_clock::time_point g_prompt_time;

// Written by a stub on the game's render thread, read there.
s32 g_flip_view = FullScreen;

std::array<std::atomic<s32>, 16> g_buffer_views{};
std::array<std::atomic<bool>, 16> g_buffer_early{};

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
    return g_layout != Layout::Off && g_session == Session::Joined && !g_solo &&
           At<s32>(Online) == 0 && At<u8>(OfflineVersusMatch) != 0 && At<s32>(Pad2Handle) >= 0;
}

// The battle that begins or runs is a Destruction run.
bool SoloMatch() {
    return g_destruction && g_solo && g_session == Session::Joined && At<s32>(Online) == 0 &&
           At<u8>(OfflineVersusMatch) != 0;
}

// Of the buildings and the generators of the stage. Sets `all_gone` when none is left.
float DestroyedPercent(bool* all_gone = nullptr) {
    const s32 buildings = At<s32>(BuildingsAtStart);
    const s32 generators_left = std::max(At<s32>(GeneratorsLeft), 0);
    g_run.generators = std::max(g_run.generators, generators_left);
    const s32 all = std::max(buildings, 0) + g_run.generators;
    const s32 left = std::max(At<s32>(BuildingsLeft), 0) + generators_left;
    if (buildings <= 0 || all <= 0) {
        return 0.0f; // not counted yet
    }
    if (all_gone) {
        *all_gone = left <= 0;
    }
    return std::clamp(100.0f * float(all - left) / float(all), 0.0f, 100.0f);
}

std::filesystem::path ScoresFile() {
    return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "destruction_scores.txt";
}

// Keeps the best run of each stage and tier: the higher share of buildings, then the points.
void KeepScore() {
    struct Entry {
        u32 stage, tier, points;
        float percent;
        float left; // seconds left when all was destroyed, else 0
    };
    std::vector<Entry> entries;
    {
        // A line of an older build has no time.
        std::ifstream file{ScoresFile()};
        std::string line;
        while (std::getline(file, line)) {
            std::istringstream words{line};
            Entry entry{};
            if (words >> entry.stage >> entry.tier >> entry.percent >> entry.points) {
                words >> entry.left;
                entries.push_back(entry);
            }
        }
    }
    const float left = g_run.cleared ? float(g_run.left) : 0.0f;
    const u32 stage = At<u32>(StageArea) * 10 + At<u32>(StageArea + 4);
    const auto old = std::ranges::find_if(
        entries, [&](const Entry& entry) { return entry.stage == stage && entry.tier == g_tier; });
    g_run.has_best = old != entries.end();
    if (g_run.has_best) {
        g_run.best_percent = old->percent;
        g_run.best_points = old->points;
    }
    // More destroyed is better; with all destroyed, more time left; then the points.
    g_run.new_best = !g_run.has_best || g_run.percent > old->percent ||
                     (g_run.percent == old->percent &&
                      (left > old->left || (left == old->left && g_run.points > old->points)));
    if (!g_run.new_best) {
        return;
    }
    if (g_run.has_best) {
        old->percent = g_run.percent;
        old->points = g_run.points;
        old->left = left;
    } else {
        entries.push_back({stage, g_tier, g_run.points, g_run.percent, left});
    }
    std::ofstream file{ScoresFile(), std::ios::trunc};
    for (const Entry& entry : entries) {
        file << entry.stage << ' ' << entry.tier << ' ' << entry.percent << ' ' << entry.points
             << ' ' << entry.left << '\n';
    }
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
    g_queue_view = FullScreen;
    g_doubling.store(false, std::memory_order_relaxed);
    if (g_scaled) {
        Field<float>(application, StepBase) = 1.0f;
        g_scaled = false;
    }
    g_pause_view = -1;
    g_menu_pad = 0;
    if (!SecondCameraListed()) {
        g_battle = 0; // it went with its cameras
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
        g_owed = 0;
        return;
    }
    // Paused: one picture, that of the player who paused, and the menu listens to that player.
    if (g_pause_sites && g_battle && Field<u16>(g_battle, BattlePhase) == PhasePause) {
        g_pause_view = g_pauser == 1 ? 1 : 0;
        g_menu_pad = g_pause_view;
        Select(g_pause_view ? g_second_index : 0);
        SetAspect(first, g_screen);
        SetAspect(g_second_camera, g_screen);
        g_owed = 0;
        return; // g_draw_view stays FullScreen: the frame fills the screen
    }
    // The gauges and the map are worked out in a step, for the view it was made for: without one,
    // draw that view again, or they would be shown to the wrong player for a frame.
    ++g_frames;
    bool early = false;
    if (g_double) {
        // The game is about to make as many steps as the screen was refreshed since its last
        // frame. Twice as many are due, each half as long (the game's own way of slow motion:
        // the step time and its share of a frame are scaled everywhere), and one or two go into
        // this frame, so that a refresh has a frame for each view.
        if (Field<s32>(application, StepsHeld) == 0) {
            s32& due = Field<s32>(application, StepsDue);
            const s32 most = std::max(Field<s32>(application, StepsMost), 1);
            g_owed = std::min(g_owed + 2 * std::clamp(due, 0, most), 2 * most);
            const s32 take = (g_owed + 1) / 2;
            g_owed -= take;
            due = take;
            // More is due before the next refresh: this frame must not wait for it.
            early = g_owed > 0;
        }
        Field<float>(application, StepBase) = 0.5f;
        g_scaled = true;
        g_doubling.store(true, std::memory_order_relaxed);
    }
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
    g_queue_view = turn | (early ? EarlyFlip : 0);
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
        g_queue_view = FullScreen;
        if (g_second_camera) {
            Select(selected);
        }
        return;
    }
    Select((g_pause_view >= 0 ? g_pause_view : g_draw_view) ? g_second_index : 0);
}

// In place of "the camera" where a script asks for it: the one that follows the kaiju the script
// belongs to, so that a move's camera work is seen by the player who made it.
PS4_SYSV_ABI u64 OnScriptCamera(u64 kaiju) {
    const u64 main = At<u64>(MainCamera);
    if (g_second_camera && main && kaiju && kaiju == At<u64>(Players + 8) &&
        SecondCameraListed()) {
        return g_second_camera;
    }
    return main;
}

// In place of the battle's "buttons of the first controller just pressed", where it looks for the
// pause button: in two views the second player's counts as well. Remembers who it was.
PS4_SYSV_ABI u32 OnPauseButton(u64 battle) {
    g_battle = battle;
    u32 pressed = At<u32>(Pads + PadPressed);
    if ((pressed & PauseButton) != 0) {
        g_pauser = 0;
    } else if (g_active && At<s32>(Pad2Handle) >= 0 &&
               (At<u32>(Pads + PadBytes + PadPressed) & PauseButton) != 0) {
        g_pauser = 1;
        pressed |= PauseButton;
    }
    return pressed;
}

// In place of the battle's "select camera 0", after it has listed its own cameras.
PS4_SYSV_ABI void OnBattleStart() {
    Select(0);
    g_second_camera = 0;
    g_battle = 0;
    g_pauser = 0;
    g_run = {};
    if (SoloMatch()) {
        g_run.on = true;
        g_run.left = TierSeconds[g_tier];
        g_run.last = std::chrono::steady_clock::now();
        LOG_INFO(Core, "Godzilla destruction: a run begins, {} seconds", TierSeconds[g_tier]);
        return;
    }
    if (!Wanted()) {
        LOG_INFO(Core,
                 "Godzilla split screen: not used in this battle (joined {}, offline {}, Offline "
                 "Versus match {}, controller 2 {})",
                 g_session == Session::Joined, At<s32>(Online) == 0,
                 At<u8>(OfflineVersusMatch) != 0, At<s32>(Pad2Handle) >= 0);
        return;
    }
    const u64 first = At<u64>(BattleCamera);
    const u64 main = At<u64>(MainCamera);
    const auto handle = Guest<PS4_SYSV_ABI u32 (*)(u32, u32, u32, u32, u64, u64, u64)>(SpawnTask)(
        BattleCameraTask, 0, 0xffffffff, 0, 0, 0, 0);
    const u64 second = Guest<PS4_SYSV_ABI u64 (*)(u32)>(GetTask)(handle);
    // The constructor takes both places. Left with the second camera, every kaiju's camera
    // commands moved player 2's view, and the battle's events (with the stop of the kaiju's
    // input) went to it as well.
    At<u64>(BattleCamera) = first;
    At<u64>(MainCamera) = main;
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
    g_prompt.solo = g_solo;
    g_prompt.tier = g_tier;
    g_prompt.seconds = kind == Prompt::Kind::Run ? float(g_run.left) : TierSeconds[g_tier];
    g_prompt.percent = g_run.percent;
    g_prompt.points = g_run.points;
    g_prompt.defeated = g_run.defeated;
    g_prompt.cleared = g_run.cleared;
    g_prompt.left = float(g_run.left);
    g_prompt.new_best = g_run.new_best;
    g_prompt.has_best = g_run.has_best;
    g_prompt.best_percent = g_run.best_percent;
    g_prompt.best_points = g_run.best_points;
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
    if (!stock) {
        return;
    }
    for (const u32 row : {SplitRow, DestructionRow}) {
        const u64 ours = row == SplitRow || g_destruction ? find(text, row) : 0;
        if (!ours) {
            continue;
        }
        Field<u16>(ours, 0x192) = Field<u16>(stock, 0x192);
        Field<u32>(ours, 0x1b0) = Field<u32>(stock, 0x1b0);
        Field<u32>(ours, 0x1b4) = Field<u32>(stock, 0x1b4);
        Field<u32>(ours, 0xdc) = Field<u32>(stock, 0xdc);
    }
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
                    Field<u32>(object, ListRow) = g_solo ? DestructionRow : SplitRow;
                }
            }
        } else {
            g_session = Session::None; // back out of the stage list
        }
    }
    if (g_session != Session::Joining && g_session != Session::Accepting &&
        g_session != Session::Choosing) {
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
    if (g_session == Session::Choosing) {
        // Destruction: the tier, then the menu sees its row chosen.
        const u32 pressed = At<u32>(Pads + PadPressed);
        if (pressed & cancel) {
            g_session = Session::None;
            return;
        }
        if (pressed & (LeftButton | UpButton)) {
            g_tier = (g_tier + 2) % 3;
        }
        if (pressed & (RightButton | DownButton)) {
            g_tier = (g_tier + 1) % 3;
        }
        if (pressed & accept) {
            g_session = Session::Accepting;
            g_joined[0] = g_joined[1] = true;
            g_joined_frames = JoinedFrames;
            Field<u32>(menu, MenuPressed) = accept;
            return;
        }
        ShowPrompt(Prompt::Kind::Tier);
        return;
    }
    if (At<s32>(Pad2Handle) < 0 && !g_solo) {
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

// The Split Screen or the Destruction row was chosen. True: all is set, go on to the stage list.
PS4_SYSV_ABI bool OnOurRow(u32 row) {
    const bool solo = row == DestructionRow;
    if (g_session == Session::Accepting && g_solo == solo) {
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
        if (solo) {
            LOG_INFO(Core, "Godzilla destruction: chosen, tier {}", g_tier);
        } else {
            LOG_INFO(Core, "Godzilla split screen: both players joined");
        }
        return true;
    }
    g_solo = solo;
    g_session = solo ? Session::Choosing : Session::Joining;
    g_joined[0] = g_joined[1] = false;
    g_joined_frames = 0;
    return false;
}

// In place of the stage and kaiju screens' call that reads the controller.
// Offline Versus' list of kaiju: keeps the skin each kaiju has at the moment it is picked.
void NoteSkins() {
    if (At<u8>(OfflineVersusChosen) == 0 || At<s32>(Online) != 0) {
        return;
    }
    const u8 picks = std::min<u8>(At<u8>(OfflineVersusPicks), u8(g_skins.size()));
    std::scoped_lock lock{g_skins_mutex};
    if (picks == 0 && g_skins_count != 0) {
        MirrorPatch::Reset();
    }
    for (u8 n = g_skins_count; n < picks; ++n) {
        const u8 row = At<u8>(OfflineVersusRows + n);
        const u16 kind = At<u16>(OfflineVersusKinds + 2 * n);
        const u8 file = row >= 24 && row < 100 ? row : u8(kind < 100 ? kind : 0);
        g_skins[n] = {file, SkinSelect::Letter(file)};
        LOG_INFO(Core, "Godzilla skins: fighter {} is kaiju {} with skin {}", n + 1, file,
                 g_skins[n].letter);
    }
    g_skins_count = picks;
    if (picks == 0) {
        g_skin_opens.fill(0);
    }
}

// Player 2's pick: one press of a button came through as several, and the list ran on. A button
// counts once, and again only after a moment (held, it still repeats, a little slower).
void OnePress(u64 menu) {
    using Clock = std::chrono::steady_clock;
    static std::array<Clock::time_point, 32> last{};
    static u32 dropped = 0;
    const auto now = Clock::now();
    u32& pressed = Field<u32>(menu, MenuPressed);
    u32& repeat = Field<u32>(menu, MenuRepeat);
    u32 pass = 0;
    for (u32 bit = 0; bit < 32; ++bit) {
        const u32 button = 1u << bit;
        if (((pressed | repeat) & button) == 0) {
            continue;
        }
        if (now - last[bit] >= std::chrono::milliseconds(150)) {
            last[bit] = now;
            pass |= button;
        } else if (++dropped % 20 == 1) {
            LOG_INFO(Core, "Godzilla split screen: player 2's pick, {} repeated presses left out",
                     dropped);
        }
    }
    pressed &= pass;
    repeat &= pass;
}

PS4_SYSV_ABI void OnSelectInput(u64 menu) {
    if (g_session != Session::Joined || At<u8>(OfflineVersusChosen) == 0) {
        MenuInput(menu);
        NoteSkins();
        return;
    }
    // The call reads the first controller: for player 2's pick, put the second in its place.
    const bool second = !g_solo && At<u8>(OfflineVersusPicks) == 1 && At<s32>(Pad2Handle) >= 0;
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
        OnePress(menu);
    }
    NoteSkins();
    // Coming back from here or from the battle, the VS menu opens the stage list again.
    g_next_round = true;
    const u16 state = Field<u16>(menu, MenuState);
    const u8 picks = At<u8>(OfflineVersusPicks);
    if (picks == 0) {
        g_auto_frames = 0;
    }
    if (picks >= 2) {
        // Both have their kaiju.
        Field<u32>(menu, MenuPressed) = StartButton;
        Field<u32>(menu, MenuHeld) = 0;
        Field<u32>(menu, MenuRepeat) = 0;
    } else if (g_solo && picks == 1) {
        // Destruction: Offline Versus wants an opponent, who is not created. Take the kaiju the
        // list stands on, and the first of its variants if it asks.
        ++g_auto_frames;
        const bool press =
            Field<u16>(menu, MenuPhase) == PhaseOpen && g_auto_frames % AutoPickEvery == 0;
        Field<u32>(menu, MenuPressed) = press ? At<u32>(AcceptButton) : 0;
        Field<u32>(menu, MenuHeld) = 0;
        Field<u32>(menu, MenuRepeat) = 0;
    }
    if (picks != g_last_picks) {
        g_last_picks = picks;
        LOG_INFO(Core, "Godzilla split screen: {} kaiju picked", picks);
    }
    // The list of kaiju and those of a kaiju's variants.
    if (g_solo && picks >= 1) {
        // Destruction: the list of the opponent is not for the player. Should the pick not go
        // through, the list shows again, for the player to pick any kaiju.
        if (g_auto_frames < AutoPickCovered) {
            ShowPrompt(Prompt::Kind::Starting);
        }
    } else if (Field<u16>(menu, MenuPhase) == PhaseOpen && picks < 2 &&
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
    if (g_run.on) {
        // Destruction: the time is up, or the kaiju is down.
        g_run.on = false;
        g_run.percent = DestroyedPercent();
        g_run.defeated = !g_run.timed_out && !g_run.cleared;
        KeepScore();
        g_result_steps = ScoreSteps;
        g_result_shown = 0;
        Field<u32>(battle, BattlePhase) = PhaseLeave;
        LOG_INFO(Core, "Godzilla destruction: over ({}), {:.1f} percent, {} points{}",
                 g_run.defeated  ? "defeated"
                 : g_run.cleared ? "all destroyed"
                                 : "time up",
                 g_run.percent, g_run.points, g_run.new_best ? ", the best so far" : "");
        return;
    }
    if (g_session != Session::Joined || At<u8>(OfflineVersusMatch) == 0) {
        Field<u32>(battle, BattlePhase) = phase;
        return;
    }
    const bool first = Defeated(0);
    const bool second = Defeated(1);
    g_winner = first == second ? 0 : (first ? 2 : 1);
    g_result_steps = ResultSteps;
    g_result_shown = 0;
    Field<u32>(battle, BattlePhase) = PhaseLeave;
    LOG_INFO(Core, "Godzilla split screen: battle over, winner {}", g_winner);
}

// Every step of a battle that is being left. True: not yet.
PS4_SYSV_ABI bool OnLeaveBattle() {
    if (g_result_steps == 0) {
        return false;
    }
    --g_result_steps;
    ++g_result_shown;
    const u32 pressed = At<u32>(Pads + PadPressed) |
                        (At<s32>(Pad2Handle) >= 0 ? At<u32>(Pads + PadBytes + PadPressed) : 0);
    if (g_result_shown > ResultLeastSteps && (pressed & At<u32>(AcceptButton)) != 0) {
        g_result_steps = 0;
    }
    ShowPrompt(g_solo ? Prompt::Kind::Score : Prompt::Kind::Result);
    return true;
}

// In place of "load the main menu" after a battle. Gives the number of the menu.
PS4_SYSV_ABI u32 OnNextMenu() {
    const bool ours = g_session == Session::Joined && At<s32>(Online) == 0;
    // Back to the VS MODE menu, where the session is over: the rows are chosen anew.
    g_next_round = false;
    if (ours) {
        g_session = Session::None;
    }
    // Also when the battle was left from its pause menu.
    g_run.on = false;
    {
        std::scoped_lock lock{g_skins_mutex};
        if (g_skins_count != 0 && At<s32>(Online) == 0) {
            MirrorPatch::Reset();
        }
        g_skins_count = 0;
        g_skin_opens.fill(0);
    }
    return Guest<PS4_SYSV_ABI u32 (*)()>(ours ? ToVsMenu : ToMainMenu)();
}

// After Offline Versus has named the fighters of a battle, before the gauges are made.
PS4_SYSV_ABI void OnNamed() {
    if (g_session != Session::Joined || g_solo || At<s32>(Online) != 0 || At<s32>(Pad2Handle) < 0) {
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
    return g_active && g_pause_view < 0 && g_layout == Layout::Fill;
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
    const bool second = g_active && (g_pause_view >= 0 ? g_pause_view : g_draw_view) == 1;
    auto* const order = &Field<u32>(gauges, GaugeOrder);
    const std::array<u32, 2> stock{order[0], order[1]};
    if (second && stock[0] == 0 && stock[1] == 1) {
        std::swap(order[0], order[1]);
    }
    Guest<PS4_SYSV_ABI void (*)(u64)>(UpdateMap)(gauges);
    order[0] = stock[0];
    order[1] = stock[1];
}

// In place of the battle's "create the kaiju of fighter 1", in the game's King of Kaiju mode, which
// Offline Versus uses. The fighter stays in the game's list as it is: Offline Versus (0.35) counts
// a fighter of kind 0 as beaten, which ended the run at once, and waits for one that is not there
// yet.
PS4_SYSV_ABI void OnSpawnRival(u32 fighter) {
    if (SoloMatch() && fighter != 0 && fighter < 4) {
        LOG_INFO(Core, "Godzilla destruction: no opponent (fighter {} of kind {} is not created)",
                 fighter, At<u16>(Fighters + u64(fighter) * FighterBytes));
        return;
    }
    Guest<PS4_SYSV_ABI void (*)(u32)>(SpawnKaiju)(fighter);
}

// In place of the battle's call that updates its rules, every step it is fought.
PS4_SYSV_ABI u64 OnRules(u64 rules, float step) {
    const u64 result = Guest<PS4_SYSV_ABI u64 (*)(u64, float)>(UpdateRules)(rules, step);
    if (!g_run.on) {
        return result;
    }
    if (!SoloMatch()) {
        g_run.on = false;
        return result;
    }
    // By the clock, and not while the game stands still: it does not come here in its pause.
    const auto now = std::chrono::steady_clock::now();
    const double passed = std::min(std::chrono::duration<double>(now - g_run.last).count(), 0.1);
    g_run.last = now;
    bool all_gone = false;
    g_run.percent = DestroyedPercent(&all_gone);
    if (Field<u32>(rules, RulesWon) == 0 && Field<u32>(rules, RulesLost) == 0) {
        g_run.left -= passed;
        if (all_gone) {
            g_run.cleared = true; // with time to spare
            Field<u32>(rules, RulesWon) = 1;
        } else if (g_run.left <= 0.0) {
            g_run.left = 0.0;
            g_run.timed_out = true;
            Field<u32>(rules, RulesWon) = 1; // the battle ends as one that was won
        }
    }
    ShowPrompt(Prompt::Kind::Run);
    return result;
}

// In place of the two jumps to "a building went down".
PS4_SYSV_ABI u64 OnDestroyed(u64 kind, u64 b, u64 c, u64 d) {
    if (g_run.on && !g_run.timed_out && !g_run.cleared && u32(kind) >= 1 &&
        u32(kind) <= PointsOfKind.size()) {
        g_run.points += PointsOfKind[u32(kind) - 1];
    }
    return Guest<PS4_SYSV_ABI u64 (*)(u64, u64, u64, u64)>(ObjectDestroyed)(kind, b, c, d);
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
        if (g_destruction) {
            alignas(16) const float under[4]{position[0], 222.0f, position[2], position[3]};
            Guest<AddTextFunction>(g_versus.add_text)(menu, DestructionRow, group, "Destruction",
                                                      under, r9, a, b, c, d, e, f, g, h, i, j, k);
        }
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
    // Destruction. If another patch has these, only it is left out.
    SpawnRival,
    Rules,
    Destroyed1,
    Destroyed2,
    // The pause of two views. If another patch has these, only it is left out.
    PauseAsked,
    PadPressedNow,
    PadHeldNow,
    PadRepeated,
    PadStickX,
    PadStickY,
    ScriptCamera,
    SiteCount,
};
constexpr u32 FirstDestructionSite = SpawnRival;
constexpr u32 FirstPauseSite = PauseAsked;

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
    {0x54348a, 5, true,  {0xe8, 0x21, 0x9e, 0x02, 0x00}, 5},
    {0x5436d1, 5, true,  {0xe8, 0xea, 0x16, 0xff, 0xff}, 5},
    {0x592fd5, 5, false, {0xe9, 0x86, 0x04, 0xfe, 0xff}, 5},
    {0x593648, 5, false, {0xe9, 0x13, 0xfe, 0xfd, 0xff}, 5},
    {0x54391d, 5, true,  {0xe8, 0xee, 0x83, 0x02, 0x00}, 5},
    // The game's "what does controller edi say": movsxd rax, edi; imul rax (rcx), rax, 0x270.
    {0x56bd10, 10, false, {0x48, 0x63, 0xc7, 0x48, 0x69, 0xc0, 0x70, 0x02, 0x00, 0x00}, 10},
    {0x56bd30, 10, false, {0x48, 0x63, 0xc7, 0x48, 0x69, 0xc8, 0x70, 0x02, 0x00, 0x00}, 10},
    {0x56bd60, 10, false, {0x48, 0x63, 0xc7, 0x48, 0x69, 0xc8, 0x70, 0x02, 0x00, 0x00}, 10},
    {0x56bd90, 10, false, {0x48, 0x63, 0xc7, 0x48, 0x69, 0xc0, 0x70, 0x02, 0x00, 0x00}, 10},
    {0x56bdb0, 10, false, {0x48, 0x63, 0xc7, 0x48, 0x69, 0xc0, 0x70, 0x02, 0x00, 0x00}, 10},
    // lea rax, [MainCamera]; (mov rax, [rax]; pop rbp; ret), rsi = the script's kaiju
    {0x496e42, 7, false, {0x48, 0x8d, 0x05, 0x47, 0x9a, 0x62, 0x00, 0x48, 0x8b, 0x00}, 10},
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
        stub.Put({0x48, 0xb8}).Pointer(&g_queue_view);  // movabs rax, &g_queue_view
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
        stub.Put({0x83, 0xfa, u8(SplitRow), 0x0f, 0x82}); // cmp edx, SplitRow; jb
        stub.Rel32(g_image + (0x41f4f0 - LinkBase));      // Offline Versus' handler
        stub.Put({0x89, 0xd7});                           // mov edi, edx
        stub.Call(reinterpret_cast<const void*>(&OnOurRow));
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
    case SpawnRival:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnSpawnRival));
    case Rules:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnRules));
    case Destroyed1:
    case Destroyed2:
        return HostOnly(stub, reinterpret_cast<const void*>(&OnDestroyed));
    case PauseAsked:
        stub.Put({0x48, 0x89, 0xdf}); // mov rdi, rbx: the battle
        return HostOnly(stub, reinterpret_cast<const void*>(&OnPauseButton));
    case PadPressedNow:
    case PadHeldNow:
    case PadRepeated:
    case PadStickX:
    case PadStickY: {
        // Asked for the first controller: the one that has the menu. Then what was here.
        const auto& site = Sites[id];
        stub.Put({0x85, 0xff, 0x75, 0x0c});            // test edi, edi; jne +12
        stub.Put({0x48, 0xb8}).Pointer(&g_menu_pad);   // movabs rax, &g_menu_pad
        stub.Put({0x8b, 0x38});                        // mov edi, [rax]
        for (u32 i = 0; i < site.expected_size; ++i) {
            stub.Put({site.expected[i]});
        }
        stub.Jump(site.address + site.expected_size);
        return;
    }
    case ScriptCamera:
        stub.Put({0x48, 0x89, 0xf7}); // mov rdi, rsi
        stub.Call(reinterpret_cast<const void*>(&OnScriptCamera));
        stub.Put({0x5d, 0xc3}); // pop rbp; ret
        return;
    case LastRow:
    case RowCount:
    case RowHelp:
        return;
    default:
        stub.ok = false;
    }
}

// A setting of split screen: the environment variable if it is set, else the line "<key>=<value>"
// of godzilla_split.txt in the user folder (the Mod Hub's Game options write it), else nothing.
std::string Setting(const char* variable, std::string_view key) {
    if (const char* text = std::getenv(variable); text && *text) {
        return text;
    }
    std::ifstream file{Common::FS::GetUserPath(Common::FS::PathType::UserDir) /
                       "godzilla_split.txt"};
    for (std::string line; file && std::getline(file, line);) {
        std::erase_if(line, [](char c) { return c == ' ' || c == '\r' || c == '\t'; });
        if (line.size() > key.size() && line.starts_with(key) && line[key.size()] == '=') {
            return line.substr(key.size() + 1, 16);
        }
    }
    return {};
}

Layout ReadLayout() {
    const std::string value = Setting("GZ_SPLIT", "layout");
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

bool HasDestructionRow() {
    return g_destruction;
}

std::optional<std::filesystem::path> SkinRedirect(
    std::string_view guest_path,
    const std::function<std::filesystem::path(const std::string&)>& host_of, bool peek) {
    // "/app0/chNNx_00.pac"
    const auto slash = guest_path.find_last_of('/');
    const std::string_view name =
        guest_path.substr(slash == std::string_view::npos ? 0 : slash + 1);
    if (!g_skins_ready || name.size() != 12 || !name.starts_with("ch") ||
        !name.ends_with("_00.pac") || name[2] < '0' || name[2] > '9' || name[3] < '0' ||
        name[3] > '9' || name[4] < 'a' || name[4] > 'y') {
        return std::nullopt;
    }
    const u8 file = u8((name[2] - '0') * 10 + (name[3] - '0'));
    if (At<s32>(Online) != 0 ||
        (At<u8>(OfflineVersusMatch) == 0 && At<u8>(OfflineVersusChosen) == 0)) {
        return std::nullopt;
    }
    std::scoped_lock lock{g_skins_mutex};
    // The fighters with this kaiju, in their order.
    std::array<u8, 4> with{};
    u32 count = 0;
    bool differ = false;
    for (u8 n = 0; n < g_skins_count; ++n) {
        if (g_skins[n].file == file) {
            differ |= count != 0 && g_skins[n].letter != g_skins[with[0]].letter;
            with[count++] = n;
        }
    }
    if (count < 2 || !differ) {
        return std::nullopt; // one skin for all of them: as the game asks
    }
    const u32 turn = g_skin_opens[file] % count;
    if (!peek) {
        ++g_skin_opens[file];
    }
    const u8 fighter = with[turn];
    const char first = g_skins[with[0]].letter;
    const char letter = g_skins[fighter].letter;
    std::string wanted{guest_path};
    wanted[wanted.size() - 8] = letter;
    const std::filesystem::path own = host_of(wanted);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(own, ec)) {
        return std::nullopt;
    }
    if (letter == first) {
        if (!peek) {
            MirrorPatch::SetSlot(fighter, 0);
            LOG_INFO(Core,
                     "Godzilla skins: fighter {} reads its skin {} where the game asks for {}",
                     fighter + 1, letter, name);
        }
        return letter == name[4] ? std::nullopt : std::optional{own};
    }
    // Another skin than the first fighter's: under other names, or the game shows the first
    // one's model and textures for both. There is one set of other names, so a third skin of
    // the same kaiju looks like the first.
    if (!MirrorPatch::Active()) {
        return std::nullopt;
    }
    for (u32 earlier = 1; earlier < turn; ++earlier) {
        const char other = g_skins[with[earlier]].letter;
        if (other != first && other != letter) {
            return std::nullopt;
        }
    }
    const auto size = std::filesystem::file_size(own, ec);
    const auto time = std::filesystem::last_write_time(own, ec).time_since_epoch().count();
    const std::filesystem::path out =
        Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "mod_cache" / "local" /
        fmt::format("{}.{:x}-{:x}.mirror5.pac", own.filename().string(), u64(size), u64(time));
    if (!std::filesystem::exists(out, ec)) {
        std::filesystem::create_directories(out.parent_path(), ec);
        const auto source = PacArchive::Open(own);
        std::string error;
        if (!source || !BuildRenamedPac(*source, out, &error)) {
            LOG_WARNING(Core, "Godzilla skins: {} cannot get its own names ({}); both look alike",
                        own.filename().string(), source ? error : "unreadable file");
            return std::nullopt;
        }
    }
    if (!peek) {
        MirrorPatch::SetSlot(fighter, 'z');
        LOG_INFO(Core,
                 "Godzilla skins: fighter {} reads its skin {} where the game asks for {}, as a "
                 "copy with its own names",
                 fighter + 1, letter, name);
    }
    return out;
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
    bool destruction = true;
    bool pause = true;
    for (u32 i = 0; i < SiteCount; ++i) {
        const auto& site = Sites[i];
        const u64 at = site.address - LinkBase;
        if (at + site.expected_size > size ||
            std::memcmp(code + at, site.expected.data(), site.expected_size) != 0) {
            if (i >= FirstPauseSite) {
                pause = false;
                continue;
            }
            if (i >= FirstDestructionSite) {
                destruction = false;
                continue;
            }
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
    const auto used = [&](u32 i) {
        return i >= FirstPauseSite ? pause : i >= FirstDestructionSite ? destruction : true;
    };
    std::array<std::array<u8, 10>, SiteCount> replacements{};
    for (u32 i = 0; i < SiteCount; ++i) {
        if (!used(i)) {
            continue;
        }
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
        if (used(i)) {
            std::memcpy(code + (Sites[i].address - LinkBase), replacements[i].data(),
                        Sites[i].bytes);
        }
    }
    const u8 last_row = destruction ? DestructionRow : SplitRow;
    code[Sites[LastRow].address - LinkBase + 1] = last_row;
    code[Sites[RowCount].address - LinkBase + 2] = last_row + 1;
    code[Sites[RowHelp].address - LinkBase + 3] = 0x72; // jne -> jb
    g_layout = layout;
    g_destruction = destruction;
    g_pause_sites = pause;
    g_double = Setting("GZ_SPLIT_FPS", "fps") != "30";
    g_skins_ready = true;
    *message = fmt::format(
        "split screen: ready with Offline Versus {} (VS MODE - Split Screen{})", versus.name,
        destruction ? " and Destruction" : "; no Destruction: another patch has its places");
    return true;
}

void OnFlipQueued(u32 buffer) {
    if (buffer < g_buffer_views.size()) {
        const s32 view = g_flip_view < 0 ? FullScreen : g_flip_view & 0xff;
        const bool half = g_layout != Layout::Off && (view == 0 || view == 1);
        g_buffer_early[buffer].store(half && (g_flip_view & EarlyFlip) != 0,
                                     std::memory_order_release);
        g_buffer_views[buffer].store(half ? view : FullScreen, std::memory_order_release);
    }
}

bool EarlyOfBuffer(s32 buffer) {
    return g_layout != Layout::Off && buffer >= 0 && u32(buffer) < g_buffer_early.size() &&
           g_buffer_early[buffer].load(std::memory_order_acquire);
}

bool Doubling() {
    return g_doubling.load(std::memory_order_relaxed);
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
