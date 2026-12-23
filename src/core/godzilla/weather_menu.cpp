// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <cstring>
#include <initializer_list>
#include <limits>

#include <fmt/format.h>

#include "common/logging/log.h"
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
constexpr u64 MenuRepeat = 0x3e8; // buttons, again and again while they are held
constexpr u16 PhaseOpen = 2;
constexpr u16 VsMenuChoosing = 0x10;
constexpr u32 RightButton = 0x20;
constexpr u32 LeftButton = 0x80;

// Offsets in a line of text.
constexpr u64 TextAlpha = 0xdc;

constexpr u32 LastStockRow = 2;
constexpr u32 FirstLine = 0x7a00;

struct Entry {
    std::optional<Kind> kind;
    const char* text;
};

// The game cannot change a line of text, so there is one for each and only one is seen.
constexpr std::array<Entry, 7> Entries{{
    {std::nullopt, "Weather (Left/Right): Random"},
    {Kind::Clear, "Weather (Left/Right): Clear"},
    {Kind::Rain, "Weather (Left/Right): Rain"},
    {Kind::Storm, "Weather (Left/Right): Storm"},
    {Kind::Fog, "Weather (Left/Right): Fog"},
    {Kind::Snow, "Weather (Left/Right): Snow"},
    {Kind::Snowstorm, "Weather (Left/Right): Snowstorm"},
}};

// Used on the game's main thread only.
u8* g_image = nullptr;
u32 g_entry = 0;
u64 g_next_input = 0; // what the game or another patch has at the hooked places
u64 g_next_text = 0;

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

// Our line fades and moves with the menu's last stock row.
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
    for (u32 i = 0; i < Entries.size(); ++i) {
        const u64 ours = Text(lines, FirstLine + i);
        if (!ours) {
            return;
        }
        Field<u16>(ours, 0x192) = Field<u16>(stock, 0x192);
        Field<u32>(ours, 0x1b0) = Field<u32>(stock, 0x1b0);
        Field<u32>(ours, 0x1b4) = Field<u32>(stock, 0x1b4);
        Field<float>(ours, TextAlpha) = i == g_entry ? Field<float>(stock, TextAlpha) : 0.0f;
    }
}

// In place of the VS MODE menu's call that reads the controller.
PS4_SYSV_ABI void OnVsMenuInput(u64 menu) {
    reinterpret_cast<PS4_SYSV_ABI void (*)(u64)>(g_next_input)(menu);
    if (Field<u16>(menu, MenuPhase) == PhaseOpen && Field<u16>(menu, MenuState) == VsMenuChoosing) {
        const u32 buttons = Field<u32>(menu, MenuRepeat);
        const u32 count = u32(Entries.size());
        if (buttons & (LeftButton | RightButton)) {
            g_entry = (g_entry + (buttons & RightButton ? 1 : count - 1)) % count;
        }
    }
    ShowLine(menu);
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
        position[1] == 312.0f && !Text(lines, FirstLine)) {
        alignas(16) const float ours[4]{position[0], 207.0f, position[2], position[3]};
        for (u32 n = 0; n < Entries.size(); ++n) {
            add(lines, FirstLine + n, group, Entries[n].text, ours, r9, a, b, c, d, e, f, g, h, i,
                j, k);
            if (const u64 line = Text(lines, FirstLine + n)) {
                Field<float>(line, TextAlpha) = 0.0f;
            }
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
    u8* const text = code + (TextSite.address - LinkBase);
    u8* const number = code + (NumberSite.address - LinkBase);
    if (NumberSite.address - LinkBase + StockNumber.size() > size) {
        return fail("another version of the game");
    }
    const bool stock_text = std::memcmp(text, StockText.data(), StockText.size()) == 0;
    if (input[0] != 0xe8 || (!stock_text && text[0] != 0xe9) ||
        std::memcmp(number, StockNumber.data(), StockNumber.size()) != 0) {
        return fail("the game's code is not as expected");
    }
    const auto target = [](const u8* at) { // of the call or jump there
        s32 rel32;
        std::memcpy(&rel32, at + 1, 4);
        return reinterpret_cast<u64>(at + 5 + rel32);
    };
    u8* const stubs = allocate(u64(4) * StubBytes);
    if (!stubs) {
        return fail("no room for its code");
    }
    u8* const input_stub = stubs;
    u8* const text_stub = stubs + StubBytes;
    u8* const number_stub = stubs + 2 * StubBytes;
    u8* const text_stock = stubs + 3 * StubBytes;

    u8* p = input_stub;
    PutAddress(p, &OnVsMenuInput);
    Put(p, {0xff, 0xe0}); // jmp rax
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
    const u64 next_text = stock_text ? reinterpret_cast<u64>(text_stock) : target(text);
    std::array<u8, 5> new_input{0xe8};
    std::array<u8, 6> new_text{0xe9, 0, 0, 0, 0, 0x90};
    std::array<u8, 6> new_number{0xe8, 0, 0, 0, 0, 0x90};
    const auto aim = [](auto& bytes, const u8* at, const u8* stub) {
        const s64 rel = stub - (at + 5);
        const s32 rel32 = s32(rel);
        std::memcpy(bytes.data() + 1, &rel32, 4);
        return rel == rel32;
    };
    if (!aim(new_input, input, input_stub) || !aim(new_text, text, text_stub) ||
        !aim(new_number, number, number_stub)) {
        return fail("its code is out of the game's reach");
    }
    g_image = code;
    g_next_input = next_input;
    g_next_text = next_text;
    std::memcpy(input, new_input.data(), new_input.size());
    std::memcpy(text, new_text.data(), new_text.size());
    std::memcpy(number, new_number.data(), new_number.size());
    *message = "weather is a choice in the VS menu";
    return true;
}

} // namespace Core::Godzilla::WeatherMenu
