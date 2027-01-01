// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <string>
#include <system_error>

#include <fmt/format.h>

#include "common/logging/log.h"
#include "common/path_util.h"
#include "core/godzilla/local_versus.h"
#include "core/godzilla/split_screen.h"
#include "core/godzilla/weather_menu.h"

namespace Core::Godzilla::WeatherMenu {

using Weather::Kind;

namespace {

// Addresses in the game's file, CUSA02046 1.01.
constexpr u64 LinkBase = 0x400000;
constexpr u64 GetTask = 0x57cf90;
constexpr u64 FindText = 0x43f250;
constexpr u64 FrameCounter = 0xe183e0 + 0x37c;
constexpr u64 PlayerNumbers = 0xb9aa10 + 0x2793c0; // in the records of the players, online
constexpr u64 PlayerRecordBytes = 0x28;
constexpr u32 PlayerCount = 4;

// Offsets in a menu.
constexpr u64 MenuPhase = 0x98;
constexpr u64 MenuState = 0x9a;
constexpr u64 MenuTextHandle = 0x3c0;
constexpr u64 MenuText = 0x3c8;
constexpr u64 MenuPressed = 0x3e0;
constexpr u64 MenuRepeat = 0x3e8; // buttons, again and again while they are held
constexpr u16 PhaseOpen = 2;
constexpr u16 VsMenuChoosing = 0x10;
constexpr u32 RightButton = 0x20;
constexpr u32 LeftButton = 0x80;
constexpr u32 TriangleButton = 0x1000;
constexpr u32 SquareButton = 0x8000;
constexpr u32 L1Button = 0x400;
// The screens of a battle are one menu too; its pause is this phase, and this state its list.
constexpr u16 PhasePause = 6;
constexpr u16 PauseChoosing = 1;

// Offsets in a line of text.
constexpr u64 TextAlpha = 0xdc;

constexpr u32 LastStockRow = 2;
constexpr u32 FirstLine = 0x7a00;
constexpr u32 FirstLocalLine = 0x7a20; // of LocalVersus::StatusText

struct Entry {
    std::optional<Kind> kind;
    const char* text;
    const char* name;
    const char* word; // in the file
};

// The game cannot change a line of text, so there is one for each and only one is seen.
constexpr std::array<Entry, 7> Entries{{
    {std::nullopt, "Weather (Left/Right): Random", "Random", "random"},
    {Kind::Clear, "Weather (Left/Right): Clear", "Clear", "clear"},
    {Kind::Rain, "Weather (Left/Right): Rain", "Rain", "rain"},
    {Kind::Storm, "Weather (Left/Right): Storm", "Storm", "storm"},
    {Kind::Fog, "Weather (Left/Right): Fog", "Fog", "fog"},
    {Kind::Snow, "Weather (Left/Right): Snow", "Snow", "snow"},
    {Kind::Snowstorm, "Weather (Left/Right): Snowstorm", "Snowstorm", "snowstorm"},
}};

// Used on the game's main thread only.
u8* g_image = nullptr;
u32 g_entry = 0;
std::array<bool, 2> g_on{true, true};
bool g_save = false;
u64 g_next_pause = 0;
u64 g_next_input = 0; // what the game or another patch has at the hooked places
u64 g_next_text = 0;

std::mutex g_panel_mutex;
Panel g_panel;
std::chrono::steady_clock::time_point g_panel_time;

template <typename T>
T& At(u64 address) {
    return *reinterpret_cast<T*>(g_image + (address - LinkBase));
}

template <typename T>
T& Field(u64 object, u64 offset) {
    return *reinterpret_cast<T*>(object + offset);
}

template <typename T>
T Guest(u64 address) {
    return reinterpret_cast<T>(g_image + (address - LinkBase));
}

std::filesystem::path SavedFile() {
    return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "weather_menu.txt";
}

void Save() {
    if (!g_save) {
        return;
    }
    std::ofstream file{SavedFile(), std::ios::trunc};
    file << "weather " << Entries[g_entry].word << "\nultima " << (g_on[0] ? "on" : "off")
         << "\nsnowgoji " << (g_on[1] ? "on" : "off") << "\n";
}

// True if the buttons changed the weather.
bool Turn(u32 buttons) {
    if (!(buttons & (LeftButton | RightButton))) {
        return false;
    }
    const u32 count = u32(Entries.size());
    g_entry = (g_entry + (buttons & RightButton ? 1 : count - 1)) % count;
    Save();
    return true;
}

// The number is a count of frames; it never gets this high by itself. The game only makes
// random numbers of it.
constexpr u32 MarkMask = 0xf8000000;
constexpr u32 Mark = 0xa8000000;

u32 WithKind(u32 number, Kind kind) {
    return Mark | u32(kind) << 24 | (number & 0xffffff);
}

std::optional<Kind> KindOf(u32 number) {
    const u32 kind = number >> 24 & 7;
    if ((number & MarkMask) != Mark || kind > u32(Kind::Snowstorm)) {
        return std::nullopt;
    }
    return Kind(kind);
}

u64 Text(u64 lines, u32 id) {
    return Guest<PS4_SYSV_ABI u64 (*)(u64, u32)>(FindText)(lines, id);
}

// One of our lines fades and moves with the menu's last stock row, the others are not seen.
void ShowOne(u64 lines, u64 stock, u32 first, u32 count, u32 seen) {
    for (u32 i = 0; i < count; ++i) {
        const u64 ours = Text(lines, first + i);
        if (!ours) {
            return;
        }
        Field<u16>(ours, 0x192) = Field<u16>(stock, 0x192);
        Field<u32>(ours, 0x1b0) = Field<u32>(stock, 0x1b0);
        Field<u32>(ours, 0x1b4) = Field<u32>(stock, 0x1b4);
        Field<float>(ours, TextAlpha) = i == seen ? Field<float>(stock, TextAlpha) : 0.0f;
    }
}

void ShowLine(u64 menu) {
    const u64 lines = Field<u64>(menu, MenuText);
    if (!lines ||
        Guest<PS4_SYSV_ABI u64 (*)(u32)>(GetTask)(Field<u32>(menu, MenuTextHandle)) != lines) {
        return;
    }
    const u64 stock = Text(lines, LastStockRow);
    if (!stock) {
        return;
    }
    ShowOne(lines, stock, FirstLine, u32(Entries.size()), g_entry);
    ShowOne(lines, stock, FirstLocalLine, u32(LocalVersus::StatusText.size()),
            u32(LocalVersus::MenuOpen()));
}

// In place of the VS MODE menu's call that reads the controller.
PS4_SYSV_ABI void OnVsMenuInput(u64 menu) {
    reinterpret_cast<PS4_SYSV_ABI void (*)(u64)>(g_next_input)(menu);
    if (Field<u16>(menu, MenuPhase) == PhaseOpen && Field<u16>(menu, MenuState) == VsMenuChoosing) {
        Turn(Field<u32>(menu, MenuRepeat));
        if (Field<u32>(menu, MenuPressed) & L1Button) {
            LocalVersus::Toggle();
        }
    }
    ShowLine(menu);
}

// In place of the call of a battle's screens that reads the controller.
PS4_SYSV_ABI void OnBattleMenuInput(u64 menu) {
    reinterpret_cast<PS4_SYSV_ABI void (*)(u64)>(g_next_pause)(menu);
    if (Field<u16>(menu, MenuPhase) != PhasePause || Field<u16>(menu, MenuState) != PauseChoosing) {
        return;
    }
    const auto now = Weather::GetPausePanel();
    if (!now.usable) {
        return;
    }
    bool chosen = Turn(Field<u32>(menu, MenuRepeat));
    const u32 pressed = Field<u32>(menu, MenuPressed);
    const auto toggle = [&](bool there, u32 button, Own own) {
        if (there && (pressed & button)) {
            g_on[u32(own)] = !g_on[u32(own)];
            Save();
            chosen = true;
        }
    };
    toggle(now.ultima, SquareButton, Own::UltimaMist);
    toggle(now.snow_goji, TriangleButton, Own::SnowGojiStorm);
    Weather::OnPauseMenu(chosen);
    std::scoped_lock lock{g_panel_mutex};
    g_panel = {true,          Entries[g_entry].name,   now.ultima, IsOn(Own::UltimaMist),
               now.snow_goji, IsOn(Own::SnowGojiStorm)};
    g_panel_time = std::chrono::steady_clock::now();
}

// Each menu draws the letters of all its text once into a texture of its own, and when that is full
// the game clears it and starts again, garbling what was drawn before. The kaiju lists have a row
// at the same place as the VS MODE menu, but a small texture: only the VS MODE menu's is this high.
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

using AddTextFunction = PS4_SYSV_ABI u64 (*)(u64, u32, u64, const char*, const float*, u64, u64,
                                             u64, u64, u64, u64, u64, u64, u64, u64, u64, u64);

// In place of the game's "add a line of text to a menu". Passes on what may be stack arguments.
PS4_SYSV_ABI u64 OnAddText(u64 lines, u32 id, u64 group, const char* text, const float* position,
                           u64 r9, u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h, u64 i,
                           u64 j, u64 k) {
    const auto add = reinterpret_cast<AddTextFunction>(g_next_text);
    const u64 result = add(lines, id, group, text, position, r9, a, b, c, d, e, f, g, h, i, j, k);
    // The VS MODE menu's last stock row. Two more may follow it, of Offline Versus and split
    // screen, 30 apart.
    if (id == LastStockRow && u32(group) == 0 && text && position && position[0] == -1365.0f &&
        position[1] == 312.0f && RoomForRows(lines) && !Text(lines, FirstLine)) {
        const auto add_hidden = [&](u32 number, const char* words, float height) {
            alignas(16) const float ours[4]{position[0], height, position[2], position[3]};
            add(lines, number, group, words, ours, r9, a, b, c, d, e, f, g, h, i, j, k);
            if (const u64 line = Text(lines, number)) {
                Field<float>(line, TextAlpha) = 0.0f;
            }
        };
        // A third row, Destruction, moves ours down.
        const float down = SplitScreen::HasDestructionRow() ? 30.0f : 0.0f;
        for (u32 n = 0; n < Entries.size(); ++n) {
            add_hidden(FirstLine + n, Entries[n].text, 207.0f - down);
        }
        for (u32 n = 0; n < LocalVersus::StatusText.size(); ++n) {
            add_hidden(FirstLocalLine + n, LocalVersus::StatusText[n], 177.0f - down);
        }
    }
    return result;
}

// In place of reading the frame counter for this player's record.
PS4_SYSV_ABI u32 OnPlayerNumber() {
    const u32 number = At<u32>(FrameCounter);
    const auto kind = Pick();
    return kind ? WithKind(number, *kind) : number;
}

struct Site {
    u64 address;
    u32 bytes;
};

constexpr Site InputSite{0x431f29, 5};  // call
constexpr Site PauseSite{0x4142c9, 5};  // call
constexpr Site TextSite{0x43efd0, 6};   // a function's begin, or a jump to another patch's
constexpr Site NumberSite{0x562988, 6}; // mov eax, [rax + 0x37c]

constexpr std::array<u8, 6> StockText{0x55, 0x48, 0x89, 0xe5, 0x41, 0x57};
constexpr std::array<u8, 9> StockNumber{0x8b, 0x80, 0x7c, 0x03, 0x00, 0x00, 0x89, 0x43, 0x14};

constexpr u32 StubBytes = 64;

bool Rel32(u8* at, const u8* target) {
    const s64 rel = target - (at + 4);
    if (rel < std::numeric_limits<s32>::min() || rel > std::numeric_limits<s32>::max()) {
        return false;
    }
    const s32 rel32 = s32(rel);
    std::memcpy(at, &rel32, 4);
    return true;
}

void Put(u8*& p, std::initializer_list<u8> bytes) {
    for (const u8 b : bytes) {
        *p++ = b;
    }
}

template <typename Function>
void PutAddress(u8*& p, Function* function) { // movabs rax, function
    Put(p, {0x48, 0xb8});
    const u64 v = reinterpret_cast<u64>(function);
    std::memcpy(p, &v, 8);
    p += 8;
}

} // namespace

std::optional<Kind> Pick() {
    return Entries[g_entry].kind;
}

void SetPick(std::optional<Kind> kind) {
    for (u32 i = 0; i < Entries.size(); ++i) {
        if (Entries[i].kind == kind) {
            g_entry = i;
        }
    }
}

bool IsOn(Own own) {
    return g_on[u32(own)];
}

void Load(std::optional<Kind> from_text, bool saved) {
    SetPick(from_text);
    g_save = saved;
    if (!saved) {
        return;
    }
    const auto path = SavedFile();
    std::ifstream file{path};
    std::string name;
    std::string value;
    std::error_code error;
    const auto time = std::filesystem::last_write_time(path, error);
    while (file >> name >> value) {
        if (name == "ultima") {
            g_on[u32(Own::UltimaMist)] = value != "off";
        } else if (name == "snowgoji") {
            g_on[u32(Own::SnowGojiStorm)] = value != "off";
        } else if (name == "weather") {
            bool newer = !error;
            for (const char* text : {"weather.txt", "weather.txt.txt"}) {
                std::error_code none;
                const auto other =
                    std::filesystem::last_write_time(path.parent_path() / text, none);
                newer = newer && (none || !from_text || other <= time);
            }
            const auto entry = std::ranges::find(Entries, value, &Entry::word);
            if (newer && entry != Entries.end()) {
                g_entry = u32(entry - Entries.begin());
            }
        }
    }
}

Panel GetPanel() {
    std::scoped_lock lock{g_panel_mutex};
    Panel panel = g_panel;
    // The menu says so every frame while it is open.
    if (std::chrono::steady_clock::now() - g_panel_time > std::chrono::milliseconds(200)) {
        panel.visible = false;
    }
    return panel;
}

std::optional<Kind> SharedPick() {
    for (u32 i = 0; g_image && i < PlayerCount; ++i) {
        if (const auto kind = KindOf(At<u32>(PlayerNumbers + i * PlayerRecordBytes))) {
            return kind;
        }
    }
    return std::nullopt;
}

bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message) {
    const auto fail = [message](const char* why) {
        *message = fmt::format("no weather choice in the VS menu: {}", why);
        return false;
    };
    u8* const input = code + (InputSite.address - LinkBase);
    u8* const pause = code + (PauseSite.address - LinkBase);
    u8* const text = code + (TextSite.address - LinkBase);
    u8* const number = code + (NumberSite.address - LinkBase);
    if (NumberSite.address - LinkBase + StockNumber.size() > size) {
        return fail("another version of the game");
    }
    const bool stock_text = std::memcmp(text, StockText.data(), StockText.size()) == 0;
    if (input[0] != 0xe8 || pause[0] != 0xe8 || (!stock_text && text[0] != 0xe9) ||
        std::memcmp(number, StockNumber.data(), StockNumber.size()) != 0) {
        return fail("the game's code is not as expected");
    }
    const auto target = [](const u8* at) { // of the call or jump there
        s32 rel32;
        std::memcpy(&rel32, at + 1, 4);
        return reinterpret_cast<u64>(at + 5 + rel32);
    };
    u8* const stubs = allocate(u64(5) * StubBytes);
    if (!stubs) {
        return fail("no room for its code");
    }
    u8* const input_stub = stubs;
    u8* const text_stub = stubs + StubBytes;
    u8* const number_stub = stubs + 2 * StubBytes;
    u8* const text_stock = stubs + 3 * StubBytes;
    u8* const pause_stub = stubs + 4 * StubBytes;

    u8* p = input_stub;
    PutAddress(p, &OnVsMenuInput);
    Put(p, {0xff, 0xe0}); // jmp rax
    p = pause_stub;
    PutAddress(p, &OnBattleMenuInput);
    Put(p, {0xff, 0xe0});
    p = text_stub;
    PutAddress(p, &OnAddText);
    Put(p, {0xff, 0xe0}); // the caller's stack arguments stay where they are
    p = number_stub;
    PutAddress(p, &OnPlayerNumber);
    Put(p, {0xff, 0xe0});
    // The begin of the game's own function, for when no other patch is there.
    p = text_stock;
    std::memcpy(p, StockText.data(), StockText.size());
    p += StockText.size();
    Put(p, {0xe9});
    if (!Rel32(p, text + TextSite.bytes)) {
        return fail("its code is out of the game's reach");
    }

    const u64 next_input = target(input);
    const u64 next_pause = target(pause);
    const u64 next_text = stock_text ? reinterpret_cast<u64>(text_stock) : target(text);
    std::array<u8, 5> new_input{0xe8};
    std::array<u8, 5> new_pause{0xe8};
    std::array<u8, 6> new_text{0xe9, 0, 0, 0, 0, 0x90};
    std::array<u8, 6> new_number{0xe8, 0, 0, 0, 0, 0x90};
    const auto aim = [](auto& bytes, const u8* at, const u8* stub) {
        const s64 rel = stub - (at + 5);
        const s32 rel32 = s32(rel);
        std::memcpy(bytes.data() + 1, &rel32, 4);
        return rel == rel32;
    };
    if (!aim(new_input, input, input_stub) || !aim(new_pause, pause, pause_stub) ||
        !aim(new_text, text, text_stub) || !aim(new_number, number, number_stub)) {
        return fail("its code is out of the game's reach");
    }
    g_image = code;
    g_next_input = next_input;
    g_next_pause = next_pause;
    g_next_text = next_text;
    std::memcpy(input, new_input.data(), new_input.size());
    std::memcpy(pause, new_pause.data(), new_pause.size());
    std::memcpy(text, new_text.data(), new_text.size());
    std::memcpy(number, new_number.data(), new_number.size());
    *message = "weather is a choice in the VS and pause menus";
    return true;
}

} // namespace Core::Godzilla::WeatherMenu
