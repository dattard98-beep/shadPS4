// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include "common/logging/log.h"
#include "common/path_util.h"
#include "common/singleton.h"
#include "core/file_sys/fs.h"
#include "core/godzilla/pac.h"
#include "core/godzilla/settings_rows.h"
#include "core/godzilla/skin_select.h"

namespace Core::Godzilla::SettingsRows {

namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<u8>;

// Part of the names of the copies: raise it when they are made differently.
constexpr u32 CopyVersion = 1;

// ---- The scripts of the settings screen ----
// A script is a stream of commands: u32 group, u32 size, u32 command, then its arguments. Jumps
// are byte offsets in the file, so new commands go to the end and are jumped to.

void Check(bool ok, const char* what) {
    if (!ok) {
        throw std::runtime_error(what);
    }
}

u32 GetU(const Bytes& b, size_t at) {
    Check(at + 4 <= b.size(), "a script is shorter than expected");
    u32 v;
    std::memcpy(&v, &b[at], 4);
    return v;
}

float GetF(const Bytes& b, size_t at) {
    return std::bit_cast<float>(GetU(b, at));
}

void PutU(Bytes& b, size_t at, u32 v) {
    Check(at + 4 <= b.size(), "a script is shorter than expected");
    std::memcpy(&b[at], &v, 4);
}

void PutF(Bytes& b, size_t at, float v) {
    PutU(b, at, std::bit_cast<u32>(v));
}

Bytes Words(std::initializer_list<u32> words) {
    Bytes b(words.size() * 4);
    std::memcpy(b.data(), words.begin(), b.size());
    return b;
}

void Add(Bytes& b, const Bytes& more) {
    b.insert(b.end(), more.begin(), more.end());
}

Bytes Slice(const Bytes& b, size_t from, size_t to) {
    Check(from <= to && to <= b.size(), "a script is shorter than expected");
    return Bytes(b.begin() + from, b.begin() + to);
}

void Overwrite(Bytes& b, size_t at, const Bytes& with) {
    Check(at + with.size() <= b.size(), "a script is shorter than expected");
    std::memcpy(&b[at], with.data(), with.size());
}

bool Has(const Bytes& b, size_t at, std::initializer_list<u32> words) {
    return at + words.size() * 4 <= b.size() &&
           std::memcmp(&b[at], words.begin(), words.size() * 4) == 0;
}

std::vector<size_t> Find(const Bytes& b, std::initializer_list<u32> words) {
    std::vector<size_t> found;
    for (size_t at = 0; at + words.size() * 4 <= b.size(); at += 4) {
        if (Has(b, at, words)) {
            found.push_back(at);
        }
    }
    return found;
}

size_t FindOne(const Bytes& b, std::initializer_list<u32> words) {
    const auto found = Find(b, words);
    Check(found.size() == 1, "a command of the settings screen is not where it should be");
    return found[0];
}

size_t FindFirst(const Bytes& b, std::initializer_list<u32> words) {
    const auto found = Find(b, words);
    Check(!found.empty(), "a command of the settings screen is missing");
    return found[0];
}

Bytes Jump(size_t to) {
    return Words({0, 16, 7, u32(to)});
}

// Jumps when the menu's variable has this value.
Bytes JumpIf(size_t to, u32 variable, u32 value) {
    return Words({0, 28, 10, u32(to), variable, value, 0});
}

constexpr u32 FocusVariable = 0x4012; // 0 Music Volume, 1 Streamer Mode, 2 Weather Volume
constexpr u32 LevelVariable = 0x4013;

// The rows were 60 apart; with two more they are 51 apart.
float RowY(int row) {
    return float(369 - 51 * row);
}

float Moved(float y, int music_row, float offset = 0.0f) {
    const float row = (369.0f - y - offset) / 60.0f;
    if (row == std::floor(row) && row >= 0.0f && row <= 12.0f) {
        return RowY(int(row) + (int(row) > music_row ? 2 : 0)) - offset;
    }
    return y;
}

// The bars, boxes and the cursor.
Bytes ModelRows(const Bytes& src, int music_row) {
    Bytes b = src;
    std::vector<size_t> cursors;
    for (const size_t at : Find(src, {3, 44, 23})) {
        const u32 slot = GetU(src, at + 12) & 0xffff;
        if (slot == 8 && GetF(src, at + 24) == float(369 - 60 * music_row)) {
            cursors.push_back(at);
        }
        const bool line = slot == 8 || slot == 9 || (slot >= 70 && slot <= 95);
        const bool part = (slot >= 14 && slot <= 24) || (slot >= 30 && slot <= 51) ||
                          (slot >= 100 && slot <= 143);
        if (!line && !part) {
            continue;
        }
        for (const size_t y : {at + 24, at + 36}) {
            PutF(b, y, Moved(GetF(src, y), music_row, line ? 0.0f : 30.0f));
        }
    }
    // At the cursor's place for Music Volume: the new rows' places, if they are chosen.
    Check(!cursors.empty(), "the cursor of the settings screen is missing");
    const size_t cursor = cursors.back();
    Check(GetU(b, cursor + 44) == 3 && GetU(b, cursor + 48) == 16,
          "the cursor of the settings screen is not as expected");
    const Bytes music = Slice(b, cursor, cursor + 44);
    Bytes streamer = music;
    Bytes weather = music;
    for (const size_t y : {24, 36}) {
        PutF(streamer, y, RowY(music_row + 1));
        PutF(weather, y, RowY(music_row + 2));
    }
    const size_t choice = b.size();
    Add(b, JumpIf(choice + 56 + 60, FocusVariable, 1));
    Add(b, JumpIf(choice + 56 + 120, FocusVariable, 2));
    for (const Bytes* place : std::initializer_list<const Bytes*>{&music, &streamer, &weather}) {
        Add(b, *place);
        Add(b, Jump(cursor + 44));
    }
    Overwrite(b, cursor, Jump(choice));

    // Weather Volume's bar and arrows are Music Volume's once more, with numbers of their own.
    const u32 arrow = u32(30 + 2 * music_row);
    const std::map<u32, u32> numbers{{15, 25}, {arrow, 26}, {arrow + 1, 27}};
    const std::array<u32, 3> parts{15, arrow, arrow + 1};
    for (const auto& [from, to] : numbers) {
        Check(Find(src, {3, 52, 18, 0xffff0000 + to}).empty(),
              "a number of the settings screen is taken");
    }
    const auto clone = [&](size_t at) {
        Bytes c = Slice(src, at, at + GetU(src, at + 4));
        const u32 command = GetU(c, 8);
        const u32 slot = GetU(c, 12);
        const auto number = numbers.find(slot & 0xffff);
        Check(number != numbers.end(), "a part of the volume bar is not as expected");
        PutU(c, 12, (slot & 0xffff0000) | number->second);
        if (command == 18) {
            for (const size_t offset : {20, 24}) {
                PutU(c, offset, u32(b.size() + GetU(c, offset) - at));
            }
        } else if (command == 23 && slot >> 16 == 768) {
            for (const size_t y : {24, 36}) {
                PutF(c, y, RowY(music_row + 2) - 30.0f);
            }
        }
        Add(b, c);
    };
    const auto bars = Find(src, {3, 16, 20, 15});
    Check(bars.size() >= 12, "the volume bar is not as expected");
    const auto show_level = [&](size_t then) {
        const size_t levels = b.size() + 280;
        for (u32 level = 1; level < 11; ++level) {
            Add(b, JumpIf(levels + level * 68, LevelVariable, level));
        }
        for (u32 level = 0; level < 11; ++level) {
            const size_t at = bars[1 + level];
            Check(GetU(src, at + 24) == 21 && GetF(src, at + 40) == float(level) &&
                      GetF(src, at + 44) == float(level),
                  "the volume bar is not as expected");
            clone(at);
            clone(at + 16);
            Add(b, Jump(then));
        }
    };
    // When the menu opens.
    Overwrite(b, bars[0], Jump(b.size()));
    for (const u32 part : parts) {
        clone(FindFirst(src, {3, 52, 18, 0xffff0000 + part}));
    }
    for (const u32 part : parts) {
        clone(FindFirst(src, {3, 44, 23, 0x3000000 + part}));
    }
    Add(b, Slice(src, bars[0], bars[0] + 16));
    show_level(bars[0] + 16);
    // When it slides in.
    const size_t slide = FindOne(src, {3, 44, 23, 0x101000f});
    Overwrite(b, slide, Jump(b.size()));
    for (const u32 part : parts) {
        clone(FindFirst(src, {3, 44, 23, 0x1010000 + part}));
    }
    Add(b, Slice(src, slide, slide + 44));
    Add(b, Jump(slide + 44));
    // After each button.
    const size_t refresh = GetU(src, GetU(src, 16)) + 20;
    Check(Has(src, refresh, {0, 28, 10}), "the settings screen does not refresh as expected");
    Overwrite(b, refresh, Jump(b.size()));
    show_level(b.size() + 280 + 11 * 68);
    Add(b, Slice(src, refresh, refresh + 28));
    Add(b, Jump(refresh + 28));
    return b;
}

// The words.
Bytes TextRows(const Bytes& src, int music_row) {
    Bytes b = src;
    std::vector<size_t> templates;
    std::set<u32> slots;
    for (const size_t at : Find(src, {2, 96, 3})) {
        slots.insert(GetU(src, at + 12) & 0xffff);
        if (GetU(b, at + 92) == 84) {
            templates.push_back(at);
        }
        const float offset = GetF(b, at + 24) == -825.0f ? 0.0f : 26.0f;
        PutF(b, at + 28, Moved(GetF(b, at + 28), music_row, offset));
    }
    Check(templates.size() == 4, "the words of the settings screen are not as expected");
    for (u32 slot = 21; slot < 57; ++slot) {
        Check((slot != 21 && slot != 29 && slot < 42) || !slots.contains(slot),
              "a number of the settings screen is taken");
    }
    for (const u32 font : {5u, 6u}) {
        const size_t at = FindOne(src, {2, 24, 0, font});
        Check(Find(src, {2, 16, 2, font}).empty(),
              "the words of the settings screen are not as expected");
        PutU(b, at + 16, 512);
        if (font == 6) {
            PutU(b, at + 20, 256);
        }
    }
    const auto text = [&](std::string_view words) {
        const u32 at = u32(b.size());
        const u32 to = at + 32; // one for each language
        Add(b, Words({to, to, to, to, to, to, to, to}));
        b.insert(b.end(), words.begin(), words.end());
        b.push_back(0);
        b.resize((b.size() + 3) & ~size_t{3});
        return at;
    };
    const u32 title = text("STREAMER MODE");
    const u32 off = text("OFF");
    const u32 on = text("ON");
    text("< OFF >");
    text("< ON >");
    const u32 weather = text("WEATHER VOLUME");
    const auto draw = [&](size_t at, u32 slot, u32 font, u32 words, float x, float y) {
        Check(at >= 32, "the words of the settings screen are not as expected");
        Bytes c = Slice(b, at - 32, at + 224);
        Check(Has(c, 0, {2, 16, 2}) && Has(c, 16, {0, 16, 0, 1}) && Has(c, 128, {2, 56, 9}) &&
                  Has(c, 184, {2, 16, 18}),
              "the words of the settings screen are not as expected");
        PutU(c, 12, font);
        PutU(c, 44, font << 16 | slot);
        PutU(c, 124, words);
        PutF(c, 56, x);
        PutF(c, 60, y);
        if (font == 6) {
            PutU(c, 52, 0x10005);
            PutF(c, 68, 20.0f);
        }
        PutU(c, 140, slot);
        PutU(c, 144, 1);
        PutU(c, 180, 7);
        PutU(c, 196, 0x1950000 | slot);
        Add(b, Slice(c, 32, 200));
    };
    const float y = RowY(music_row + 1);
    struct Value {
        u32 slot;
        u32 variable;
        u32 value;
        u32 words;
    };
    const u32 arrows = text("<          >");
    const std::array<Value, 3> values{
        {{42, FocusVariable, 0, off}, {43, FocusVariable, 1, on}, {55, LevelVariable, 1, arrows}}};
    const size_t move_command = FindOne(src, {2, 48, 6, 1});
    const auto move = [&](u32 slot, float x, std::optional<float> end = {}) {
        Bytes c = Slice(src, move_command, move_command + 48);
        PutU(c, 12, end ? 65536 + slot : slot);
        if (end) {
            PutU(c, 16, 20);
        }
        PutF(c, 20, x);
        PutF(c, 32, end.value_or(x));
        Add(b, c);
    };
    // Only the word that is true now is on the screen; the others wait beside it.
    const auto position = [&](bool sliding) {
        for (const Value& value : values) {
            const size_t start = b.size();
            Add(b, JumpIf(start + 92, value.variable, value.value));
            move(value.slot, -2200.0f);
            Add(b, Jump(start + 140));
            if (sliding) {
                move(value.slot, -1138.0f, -598.0f);
            } else {
                move(value.slot, -598.0f);
            }
        }
    };
    const auto block = [&](size_t at, u32 then, bool opening) {
        const u32 start = u32(b.size());
        if (opening) {
            Add(b, Words({2, 16, 2, 5, 2, 16, 2, 6, 0, 16, 0, 1}));
            draw(at, 29, 5, title, -825.0f, y);
            draw(at, 21, 5, weather, -825.0f, RowY(music_row + 2));
            for (const Value& value : values) {
                draw(at, value.slot, 6, value.words, -2200.0f, y - 26.0f);
            }
        } else {
            position(false);
        }
        Add(b, Jump(then));
        return start;
    };
    for (const size_t at : templates) {
        Check(Has(b, at + 224, {0, 16, 7}), "the words of the settings screen are not as expected");
        const u32 start = block(at, GetU(b, at + 236), at < GetU(src, 12));
        PutU(b, at + 236, start);
    }
    // After each button.
    const u32 table = GetU(b, 12);
    const u32 end = GetU(b, table);
    Check(Has(b, end, {0, 12, 1}), "the settings screen does not refresh as expected");
    const u32 start = block(templates[0], end, false);
    PutU(b, table, start);
    // The new words slide in as Music Volume's do.
    for (const u32 sliding : {0u, 65536u}) {
        const size_t at = FindOne(src, {2, 48, 6, sliding + 1});
        const Bytes motion = Slice(src, at, at + 48);
        Check(GetF(motion, 20) == -1365.0f && GetF(motion, 32) == (sliding ? -825.0f : -1365.0f),
              "the settings screen does not slide in as expected");
        Overwrite(b, at, Jump(b.size()));
        Add(b, motion);
        for (const u32 slot : {29u, 21u}) {
            Bytes c = motion;
            PutU(c, 12, sliding + slot);
            Add(b, c);
        }
        if (sliding) {
            position(true);
        }
        Add(b, Jump(at + 48));
    }
    return b;
}

// ---- Copies of the game's files ----

Bytes Unpacked(const PacArchive& pac, const PacEntry& entry, Bytes* stored = nullptr) {
    Bytes packed;
    Bytes raw;
    Check(pac.ReadEntry(entry, &packed), "a file cannot be read");
    if (IsLzs(packed)) {
        Check(LzsUnpack(packed, &raw), "a file cannot be unpacked");
    } else {
        raw = packed;
    }
    if (stored) {
        *stored = std::move(packed);
    }
    return raw;
}

std::map<std::string, PacBlob> MenuScripts(const PacArchive& pac) {
    std::map<std::string, PacBlob> replace;
    for (const PacEntry& entry : pac.Entries()) {
        const bool text = entry.name.starts_with("mn_option_fnt");
        if (!text && !entry.name.starts_with("mn_option_mdl")) {
            continue;
        }
        Bytes stored;
        const Bytes raw = Unpacked(pac, entry, &stored);
        static constexpr std::string_view Mark = "STREAMER MODE";
        Check(std::ranges::search(raw, Mark).empty(), "the menu already has the two rows");
        const int music_row = entry.name.find("_us") != std::string::npos ? 1 : 0;
        const Bytes made = text ? TextRows(raw, music_row) : ModelRows(raw, music_row);
        replace[entry.name] = {IsLzs(stored) ? LzsStore(made, stored) : made, entry.stamp};
    }
    Check(replace.size() >= 4 && replace.size() % 2 == 0, "it has no settings screen we know");
    return replace;
}

struct Theme {
    std::string_view file; // begin of the name
    u32 slot;              // of the monster's sounds
    u32 game_theme;        // in the game's sounds
    std::string_view digest;
};

constexpr std::array<Theme, 7> Themes{{
    {"ch04", 11, 9, "3a90e8d92b984ba15dd6acd2bb85e9115cf4648dbfd2f9714954b3b35b2273ab"},
    {"ch05", 12, 10, "7768d1d3d98386436c3113bc596413d397d07982e13d633324fd44ce8cda4cd6"},
    {"ch13", 24, 18, "f1f1170ca15bb777816df1f4b5d7bf00e01d5ccfdb94f9e239539096264b65b7"},
    {"ch14", 13, 19, "188f9b96c54e82c0a5488dda9582c525f5d13ec5a6d79b70e6eb40c718b0fd47"},
    {"ch19", 30, 24, "81fcf3ef0f1610a2d394e80e16563f1be78d19da052aba6044758bea51be00c2"},
    {"ch28", 23, 26, "3c3d2cdffde97277411c161d54ddd3a833b5e72fc14bc206268648337f8abcb0"},
    {"ch25", 31, 26, "82f0b4f56ff4d911c2dddc52917de7901ec29c3a2b4de17e6a7ca987ffbd7a94"},
}};

// A bank of sounds: at 0x20 their number, then where each is, counted from 0x1c. A sound is 0x24
// bytes, the last four its size, and a RIFF file. Behind the last two lists follow, which bytes
// 0x10, 0x18 and 0x1c of the bank point behind.
struct Sound {
    size_t header;
    size_t size;
    size_t Wave() const {
        return header + 0x24;
    }
};

std::vector<Sound> Sounds(const Bytes& bank) {
    Check(bank.size() >= 0x24 && std::memcmp(bank.data(), "SND\0", 4) == 0,
          "sounds are not as expected");
    const u32 count = GetU(bank, 0x20);
    Check(count <= 4096, "sounds are not as expected");
    std::vector<Sound> sounds;
    for (u32 i = 0; i < count; ++i) {
        const size_t header = size_t{0x1c} + GetU(bank, 0x24 + i * 4);
        Sound sound{header, GetU(bank, header + 0x20)};
        Check(sound.Wave() <= bank.size(), "sounds are not as expected");
        // A few are only the name of a sound elsewhere.
        if (sound.Wave() + sound.size > bank.size() || sound.size < 4 ||
            std::memcmp(&bank[sound.Wave()], "RIFF", 4) != 0) {
            sound.size = 0;
        }
        sounds.push_back(sound);
    }
    return sounds;
}

Bytes WithSound(const Bytes& bank, u32 slot, const Bytes& wave) {
    const auto sounds = Sounds(bank);
    const Sound& old = sounds.at(slot);
    Check(old.size != 0 && !wave.empty(), "sounds are not as expected");
    Bytes b = Slice(bank, 0, old.Wave());
    PutU(b, old.header + 0x20, u32(wave.size()));
    Add(b, wave);
    b.insert(b.end(), bank.begin() + old.Wave() + old.size, bank.end());
    const u32 longer = u32(wave.size()) - u32(old.size);
    for (u32 i = 0; i < sounds.size(); ++i) {
        if (sounds[i].header > old.header) {
            PutU(b, 0x24 + i * 4, GetU(b, 0x24 + i * 4) + longer);
        }
    }
    for (const size_t at : {0x10, 0x18, 0x1c}) {
        PutU(b, at, GetU(b, at) + longer);
    }
    return b;
}

enum class Music {
    None,   // the monster has no music of its own
    Own,    // it may have
    Listed, // it has, of a kind Streamer Mode is for
};

std::string SoundsName(const Theme& theme) {
    return fmt::format("sound_{}.snd", theme.file);
}

Music MusicOf(const PacArchive& pac, const Theme& theme) {
    const PacEntry* entry = pac.Find(SoundsName(theme));
    if (!entry) {
        return Music::None;
    }
    const Bytes bank = Unpacked(pac, *entry);
    const auto sounds = Sounds(bank);
    if (theme.slot >= sounds.size()) {
        return Music::None;
    }
    const Sound& sound = sounds[theme.slot];
    return DigestHex(Sha256(bank.data() + sound.Wave(), sound.size)) == theme.digest ? Music::Listed
                                                                                     : Music::Own;
}

std::map<std::string, PacBlob> GameMusic(const PacArchive& pac, const Theme& theme,
                                         const fs::path& system_file) {
    const auto system = PacArchive::Open(system_file);
    Check(system.has_value(), "system.pac cannot be read");
    const PacEntry* themes = system->Find("sound_boot.snd");
    Check(themes, "the game's themes are not in system.pac");
    const Bytes game = Unpacked(*system, *themes);
    const auto game_sounds = Sounds(game);
    Check(theme.game_theme < game_sounds.size(), "the game's themes are not in system.pac");
    const Sound& wave = game_sounds[theme.game_theme];
    const PacEntry* entry = pac.Find(SoundsName(theme));
    Check(entry, "its sounds are missing");
    Bytes stored;
    const Bytes bank = Unpacked(pac, *entry, &stored);
    const Bytes made =
        WithSound(bank, theme.slot, Slice(game, wave.Wave(), wave.Wave() + wave.size));
    return {{entry->name, {IsLzs(stored) ? LzsStore(made, stored) : made, entry->stamp}}};
}

// What a file was when we looked at it.
std::string Stamp(const fs::path& file) {
    std::error_code error;
    const u64 size = fs::file_size(file, error);
    const auto time = fs::last_write_time(file, error);
    const auto name = file.generic_u8string();
    return fmt::format("{} {} {}", std::string(name.begin(), name.end()), size,
                       time.time_since_epoch().count());
}

fs::path CopyFolder() {
    return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "godzilla_settings";
}

// The copy of `file`, made now unless it is there. One is kept for each name of a file.
fs::path Copy(const fs::path& file, const std::string& made_from,
              const std::function<std::map<std::string, PacBlob>(const PacArchive&)>& change) {
    const std::string stem = file.filename().string().substr(0, file.filename().string().find('.'));
    const std::string key = fmt::format("{} {}", CopyVersion, made_from);
    const std::string digest =
        DigestHex(Sha256(reinterpret_cast<const u8*>(key.data()), key.size())).substr(0, 16);
    const fs::path folder = CopyFolder();
    const fs::path copy = folder / fmt::format("{}.{}.pac", stem, digest);
    std::error_code error;
    if (fs::is_regular_file(copy, error)) {
        return copy;
    }
    const auto pac = PacArchive::Open(file);
    Check(pac.has_value(), "it cannot be read");
    const auto replace = change(*pac);
    fs::create_directories(folder, error);
    std::vector<fs::path> old;
    for (const auto& there : fs::directory_iterator{folder, error}) {
        if (there.path().filename().string().starts_with(stem + ".")) {
            old.push_back(there.path());
        }
    }
    for (const auto& path : old) {
        fs::remove(path, error); // stays if it is in use
    }
    std::string why;
    if (!BuildPatchedPac(*pac, replace, copy, &why)) {
        throw std::runtime_error(why);
    }
    return copy;
}

// ---- The game's code ----

constexpr u64 LinkBase = 0x400000;

// CUSA02046 1.01. RowsSite: where the settings screen copies its values from the player's
// profile. The new code there does this in less room, and what is left of the room reads the
// controller for the new rows.
constexpr u64 RowsSite = 0x44dfb1;
constexpr u64 RowsStock = 0xea9daf02b1f98580;
constexpr std::array<u8, 431> RowsCode{
    0x49, 0x8b, 0x96, 0xb8, 0x03, 0x00, 0x00, 0x49, 0x8b, 0xb6, 0xc8, 0x03, 0x00, 0x00, 0x49, 0x8b,
    0x8e, 0xd8, 0x03, 0x00, 0x00, 0x4c, 0x8d, 0x0d, 0x5b, 0x00, 0x00, 0x00, 0x41, 0xb8, 0x0a, 0x00,
    0x00, 0x00, 0x43, 0x0f, 0xb6, 0x3c, 0x01, 0x0f, 0xbf, 0x04, 0x3b, 0x42, 0x89, 0x84, 0x81, 0xe4,
    0x01, 0x00, 0x00, 0x42, 0x89, 0x84, 0x86, 0xe4, 0x01, 0x00, 0x00, 0x45, 0x85, 0xc0, 0x74, 0x0d,
    0x42, 0x89, 0x84, 0x82, 0xe4, 0x01, 0x00, 0x00, 0x41, 0xff, 0xc8, 0xeb, 0xd5, 0x8d, 0x04, 0x45,
    0x01, 0x00, 0x00, 0x00, 0x0f, 0xbf, 0x7b, 0x3a, 0x29, 0xf8, 0x89, 0x82, 0xe4, 0x01, 0x00, 0x00,
    0x89, 0x86, 0x14, 0x02, 0x00, 0x00, 0xc6, 0x05, 0xe3, 0x01, 0xaf, 0x00, 0x00, 0xe8, 0xfb, 0x00,
    0x00, 0x00, 0xe9, 0x39, 0x01, 0x00, 0x00, 0x2a, 0x20, 0x22, 0x24, 0x26, 0x34, 0x28, 0x2e, 0x30,
    0x32, 0x36, 0xe8, 0xe6, 0x00, 0x00, 0x00, 0x49, 0x8b, 0x86, 0xb8, 0x03, 0x00, 0x00, 0x8b, 0x88,
    0xd0, 0x01, 0x00, 0x00, 0x41, 0x03, 0x8e, 0xfc, 0x06, 0x00, 0x00, 0x49, 0x8d, 0x86, 0xe0, 0x03,
    0x00, 0x00, 0x8b, 0x10, 0x80, 0xca, 0x5f, 0x20, 0x50, 0x08, 0x8b, 0x50, 0x08, 0xff, 0xc9, 0x74,
    0x10, 0xff, 0xc9, 0x75, 0x27, 0xf6, 0xc2, 0x10, 0x74, 0x22, 0x41, 0xc6, 0x42, 0x01, 0x02, 0xeb,
    0x16, 0x41, 0x0f, 0xb6, 0x4a, 0x01, 0xf6, 0xc2, 0x40, 0x74, 0x1d, 0xff, 0xc1, 0x80, 0xf9, 0x03,
    0x75, 0x21, 0x41, 0xc6, 0x42, 0x01, 0x00, 0xe8, 0x91, 0x00, 0x00, 0x00, 0x41, 0x8b, 0x86, 0xe0,
    0x03, 0x00, 0x00, 0xe9, 0x59, 0xf5, 0xff, 0xff, 0x85, 0xc9, 0x74, 0xf0, 0xf6, 0xc2, 0x10, 0x74,
    0x08, 0xff, 0xc9, 0x41, 0x88, 0x4a, 0x01, 0xeb, 0x3e, 0xf6, 0xc2, 0xa0, 0x74, 0xde, 0xc1, 0xea,
    0x05, 0x83, 0xe2, 0x01, 0x80, 0xf9, 0x01, 0x74, 0x16, 0x8d, 0x14, 0x55, 0xff, 0xff, 0xff, 0xff,
    0x41, 0x02, 0x52, 0x02, 0x80, 0xfa, 0x0a, 0x77, 0x3b, 0x41, 0x88, 0x52, 0x02, 0xeb, 0x18, 0x89,
    0xd6, 0x41, 0x38, 0x12, 0x74, 0x2e, 0x41, 0x88, 0x12, 0x48, 0x8d, 0x3d, 0x29, 0x00, 0x00, 0x00,
    0x31, 0xc0, 0xe8, 0x68, 0xd5, 0x49, 0x00, 0xe8, 0x31, 0x00, 0x00, 0x00, 0x49, 0x8b, 0x86, 0xb8,
    0x03, 0x00, 0x00, 0x8b, 0x90, 0xd0, 0x01, 0x00, 0x00, 0x89, 0x91, 0xd4, 0x01, 0x00, 0x00, 0xe9,
    0x2e, 0xfd, 0xff, 0xff, 0xe9, 0x7d, 0xf9, 0xff, 0xff, 0x5b, 0x47, 0x5a, 0x53, 0x54, 0x52, 0x45,
    0x41, 0x4d, 0x5d, 0x20, 0x6d, 0x6f, 0x64, 0x65, 0x3d, 0x25, 0x64, 0x0a, 0x00, 0x4c, 0x8d, 0x15,
    0xdb, 0x00, 0xaf, 0x00, 0x49, 0x8b, 0x8e, 0xd8, 0x03, 0x00, 0x00, 0x41, 0x0f, 0xb6, 0x52, 0x01,
    0x89, 0x91, 0x18, 0x02, 0x00, 0x00, 0x49, 0x8b, 0x86, 0xc8, 0x03, 0x00, 0x00, 0x89, 0x90, 0x1c,
    0x02, 0x00, 0x00, 0x41, 0x0f, 0xb6, 0x12, 0x89, 0x90, 0x18, 0x02, 0x00, 0x00, 0x41, 0x0f, 0xb6,
    0x52, 0x02, 0x89, 0x90, 0x20, 0x02, 0x00, 0x00, 0x89, 0x91, 0x1c, 0x02, 0x00, 0x00, 0xc3,
};
// In it, the places that name our settings: in the instruction that ends `after` behind it.
struct Reference {
    u32 at;
    u32 after;
    u32 setting;
};
constexpr std::array<Reference, 2> RowsReferences{{{104, 5, 1}, {368, 4, 0}}};

constexpr u64 InputSite = 0x44d5eb; // jumps into it
constexpr std::array<u8, 7> InputStock{0x41, 0x8b, 0x86, 0xe0, 0x03, 0x00, 0x00};
constexpr std::array<u8, 7> InputCode{0xe9, 0x43, 0x0a, 0x00, 0x00, 0x90, 0x90};

// lea rcx, [the list of the monsters' themes]
constexpr u64 ThemesSite = 0x532288;
constexpr std::array<u8, 7> ThemesStock{0x48, 0x8d, 0x0d, 0xa1, 0xb6, 0x3b, 0x00};
constexpr u64 ThemesList = 0x8ed930;
constexpr u32 ThemesCount = 64;

// What the game's code and ours share: Streamer Mode, the chosen row, the volume; then the themes.
constexpr u32 SettingsBytes = 16;

std::atomic<bool> g_on{false};
std::mutex g_mutex;

u64 Fnv(const u8* data, size_t size) {
    u64 hash = 0xcbf29ce484222325;
    for (size_t i = 0; i < size; ++i) {
        hash = (hash ^ data[i]) * 0x100000001b3;
    }
    return hash;
}

fs::path GameFile(std::string_view name) {
    return Common::Singleton<FileSys::MntPoints>::Instance()->GetHostPath("/app0/" +
                                                                          std::string(name));
}

bool Rel32(u8* at, const u8* end, const u8* target) {
    const s64 rel = target - end;
    if (rel < std::numeric_limits<s32>::min() || rel > std::numeric_limits<s32>::max()) {
        return false;
    }
    const s32 rel32 = s32(rel);
    std::memcpy(at, &rel32, 4);
    return true;
}

const Theme* ThemeOf(std::string_view name) {
    // chNNx_00.pac
    if (name.size() != 12 || !name.ends_with("_00.pac") || name[4] < 'a' || name[4] > 'z') {
        return nullptr;
    }
    const auto theme = std::ranges::find(Themes, name.substr(0, 4), &Theme::file);
    return theme == Themes.end() ? nullptr : &*theme;
}

} // namespace

bool Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, std::string* message) {
    const auto fail = [message](std::string_view why) {
        *message = fmt::format("no Weather Volume and Streamer Mode in the settings: {}", why);
        return false;
    };
    if (ThemesList - LinkBase + ThemesCount * 4 > size) {
        return fail("another version of the game");
    }
    u8* const rows = code + (RowsSite - LinkBase);
    u8* const input = code + (InputSite - LinkBase);
    u8* const themes = code + (ThemesSite - LinkBase);
    if (std::memcmp(input, InputCode.data(), InputCode.size()) == 0) {
        // The kit is installed. Its settings are registered with Skin Select's.
        if (!SkinSelect::Enabled()) {
            return fail("the kit for them is installed, but not as expected");
        }
    } else if (Fnv(rows, RowsCode.size()) != RowsStock ||
               std::memcmp(input, InputStock.data(), InputStock.size()) != 0 ||
               std::memcmp(themes, ThemesStock.data(), ThemesStock.size()) != 0) {
        return fail("the game's code is not as expected");
    }
    for (const char* name : {"mn_option.pac", "game_en.pac"}) {
        try {
            const auto pac = PacArchive::Open(GameFile(name));
            Check(pac.has_value(), "it cannot be read");
            MenuScripts(*pac);
        } catch (const std::exception& error) {
            return fail(fmt::format("{}: {}", name, error.what()));
        }
    }
    if (!SkinSelect::Enabled()) {
        u8* const settings = allocate(SettingsBytes + ThemesCount * 4);
        if (!settings) {
            return fail("no room for them");
        }
        std::memset(settings, 0, SettingsBytes);
        // Another mod may have changed this list.
        std::memcpy(settings + SettingsBytes, code + (ThemesList - LinkBase), ThemesCount * 4);
        auto made = RowsCode;
        for (const Reference& reference : RowsReferences) {
            if (!Rel32(&made[reference.at], rows + reference.at + reference.after,
                       settings + reference.setting)) {
                return fail("no room near the game for them");
            }
        }
        std::array<u8, 4> list;
        if (!Rel32(list.data(), themes + 7, settings + SettingsBytes)) {
            return fail("no room near the game for them");
        }
        std::memcpy(rows, made.data(), made.size());
        std::memcpy(input, InputCode.data(), InputCode.size());
        std::memcpy(themes + 3, list.data(), list.size());
        SkinSelect::RegisterOptions(settings);
    }
    g_on = true;
    *message = "Weather Volume and Streamer Mode are in the settings";
    return true;
}

std::optional<fs::path> OnOpen(std::string_view guest_path, const fs::path& host_path,
                               bool borrowed) {
    if (!g_on || !guest_path.starts_with("/app0/")) {
        return std::nullopt;
    }
    const std::string_view name = guest_path.substr(6);
    const bool menu = name == "mn_option.pac" ||
                      (name.size() == 11 && name.starts_with("game_") && name.ends_with(".pac"));
    const Theme* theme = ThemeOf(name);
    if (!menu && !theme) {
        return std::nullopt;
    }
    std::scoped_lock lock{g_mutex};
    static std::map<std::string, Music> seen;
    static std::set<std::string> failed;
    const std::string stamp = Stamp(host_path);
    std::optional<fs::path> copy;
    Music music = Music::None;
    try {
        if (menu) {
            if (!failed.contains(stamp)) {
                copy = Copy(host_path, stamp, MenuScripts);
            }
        } else if (!borrowed) {
            const auto known = seen.find(stamp);
            if (known != seen.end()) {
                music = known->second;
            } else {
                const auto pac = PacArchive::Open(host_path);
                Check(pac.has_value(), "it cannot be read");
                music = MusicOf(*pac, *theme);
                seen[stamp] = music;
            }
            if (music == Music::Listed && SkinSelect::Streaming()) {
                const fs::path system = GameFile("system.pac");
                copy = Copy(host_path, stamp + Stamp(system),
                            [&](const PacArchive& pac) { return GameMusic(pac, *theme, system); });
            }
        }
    } catch (const std::exception& error) {
        failed.insert(stamp);
        LOG_WARNING(Core, "Godzilla settings: {} stays as it is: {}", name, error.what());
        copy.reset();
        if (music == Music::Listed) {
            music = Music::None; // rather the game's theme than one that may not be heard
        }
    }
    if (theme) {
        const u32 monster = u32(name[2] - '0') * 10 + u32(name[3] - '0');
        SkinSelect::SetTheme(monster,
                             music == Music::Listed ? SkinSelect::ThemeChoice::OwnMusic
                             : music == Music::Own  ? SkinSelect::ThemeChoice::AsBefore
                                                    : SkinSelect::ThemeChoice::Game,
                             theme->slot);
    }
    return copy;
}

} // namespace Core::Godzilla::SettingsRows
