// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

#include "common/logging/log.h"
#include "core/godzilla/mod_fighters.h"
#include "core/godzilla/pac.h"

namespace Core::Godzilla::ModFighters {

namespace {

// A texture of the body: its size unpacked, and the SHA-256 of a part of it. The rest has its
// name, which mod sync changes when both players have the same monster. It has to be one with
// something in it (many mods have an empty normal map) that stays when a mod is recolored.
struct Known {
    Who who;
    const char* name;
    u32 texture_size;
    u32 start;
    u32 size;
    std::string_view digest;
};
constexpr std::array KnownMods{
    Known{Who::Ultima, "Godzilla Ultima", 11191753, 0x100000, 0x400000, // normal map
          "0590bcc7eef94299cffdbd50a2e26edc7882f59f54f0dfddced819e86e26d158"},
    Known{Who::SnowGoji, "Snow Goji", 2803077, 0x40000, 0x200000, // ambient occlusion
          "a05d803599cc19c81fa98e471ac02b6fdb7188bfdc795783f68d2723a074c6c9"},
};

constexpr u32 LastMonster = 99;

struct Opened {
    u32 monster;
    Who who;
    Stay stay;
    bool old; // of the battle before
};

std::mutex g_mutex;
std::vector<Opened> g_opened;
StayFunction g_stay = nullptr;

std::string_view NameOf(std::string_view path) {
    return path.substr(path.find_last_of('/') + 1);
}

// Another file is loaded: those of the battle before that made room for it are gone.
void ForgetOld(Stay stay) {
    // With a new run everything is loaded again.
    std::erase_if(g_opened, [stay](const Opened& opened) {
        return opened.old && (stay == Stay::Run || opened.stay == Stay::Stage);
    });
}

// "chNNx_00.pac": the number of the monster, or 0.
u32 MonsterOf(std::string_view path) {
    const std::string_view name = NameOf(path);
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (name.size() != 12 || !name.starts_with("ch") || !name.ends_with("_00.pac") ||
        !digit(name[2]) || !digit(name[3]) || name[4] < 'a' || name[4] > 'z') {
        return 0;
    }
    return u32(name[2] - '0') * 10 + u32(name[3] - '0');
}

} // namespace

Who Identify(const std::filesystem::path& file) {
    const auto pac = PacArchive::Open(file);
    if (!pac) {
        return Who::Nobody;
    }
    std::ifstream in{file, std::ios::binary};
    for (const PacEntry& entry : pac->Entries()) {
        std::array<u8, 24> head{};
        if (entry.size < head.size()) {
            continue;
        }
        in.seekg(entry.offset);
        if (!in.read(reinterpret_cast<char*>(head.data()), head.size())) {
            return Who::Nobody;
        }
        u32 size;
        std::memcpy(&size, &head[16], sizeof(size));
        if (std::memcmp(head.data(), "LZS", 4) != 0 ||
            std::ranges::find(KnownMods, size, &Known::texture_size) == KnownMods.end()) {
            continue;
        }
        std::vector<u8> stored;
        std::vector<u8> raw;
        if (!pac->ReadEntry(entry, &stored) || !LzsUnpack(stored, &raw)) {
            continue;
        }
        for (const Known& mod : KnownMods) {
            if (mod.texture_size == size && raw.size() >= mod.start + mod.size &&
                DigestHex(Sha256(raw.data() + mod.start, mod.size)) == mod.digest) {
                return mod.who;
            }
        }
    }
    return Who::Nobody;
}

void OnFileOpened(std::string_view guest_path, const std::filesystem::path& file) {
    const std::string_view name = NameOf(guest_path);
    const u32 monster = MonsterOf(guest_path);
    if (monster == 0) {
        if (name.starts_with("map") && name.ends_with(".pac")) {
            std::scoped_lock lock{g_mutex};
            ForgetOld(Stay::Stage);
        }
        return;
    }
    // Looked at once, unless it is another file by now.
    struct Seen {
        u64 size;
        std::filesystem::file_time_type time;
        Who who;
    };
    static std::map<std::filesystem::path, Seen> seen;
    std::error_code error;
    const u64 size = std::filesystem::file_size(file, error);
    if (error) {
        return;
    }
    const auto time = std::filesystem::last_write_time(file, error);
    std::scoped_lock lock{g_mutex};
    auto it = seen.find(file);
    if (it == seen.end() || it->second.size != size || it->second.time != time) {
        it = seen.insert_or_assign(file, Seen{size, time, Identify(file)}).first;
        const auto mod = std::ranges::find(KnownMods, it->second.who, &Known::who);
        if (mod != KnownMods.end()) {
            LOG_INFO(Core, "{} is in {}", mod->name, guest_path);
        }
    }
    const Stay stay = g_stay ? g_stay(name) : Stay::Stage;
    ForgetOld(stay);
    if (g_opened.size() < 64) {
        g_opened.push_back({monster, it->second.who, stay, false});
    }
}

void OnBattleEnd() {
    std::scoped_lock lock{g_mutex};
    for (Opened& opened : g_opened) {
        opened.old = true;
    }
}

void SetStayFunction(StayFunction function) {
    std::scoped_lock lock{g_mutex};
    g_stay = function;
}

bool IsThere(Who who, const std::array<u32, 4>& fighters) {
    std::scoped_lock lock{g_mutex};
    const bool are_known = std::ranges::any_of(
        fighters, [](u32 number) { return number > 0 && number <= LastMonster; });
    return std::ranges::any_of(g_opened, [&](const Opened& opened) {
        return opened.who == who &&
               (!are_known || std::ranges::find(fighters, opened.monster) != fighters.end());
    });
}

} // namespace Core::Godzilla::ModFighters
