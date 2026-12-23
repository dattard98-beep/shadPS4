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
#include "core/godzilla/pac.h"
#include "core/godzilla/ultima.h"

namespace Core::Godzilla::Ultima {

namespace {

// The normal map of his body: its size unpacked, and the SHA-256 of a part of it. The rest has
// its name, which mod sync changes when both players have the same monster.
constexpr u32 TextureSize = 11191753;
constexpr u32 PartStart = 0x100000;
constexpr u32 PartSize = 0x400000;
constexpr std::string_view PartDigest =
    "0590bcc7eef94299cffdbd50a2e26edc7882f59f54f0dfddced819e86e26d158";

constexpr u32 LastMonster = 99;

struct Opened {
    u32 monster;
    bool his;
};

std::mutex g_mutex;
std::vector<Opened> g_opened;
bool g_done = false; // with the battle they were for

// "chNNx_00.pac": the number of the monster, or 0.
u32 MonsterOf(std::string_view path) {
    const std::string_view name = path.substr(path.find_last_of('/') + 1);
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (name.size() != 12 || !name.starts_with("ch") || !name.ends_with("_00.pac") ||
        !digit(name[2]) || !digit(name[3]) || name[4] < 'a' || name[4] > 'z') {
        return 0;
    }
    return u32(name[2] - '0') * 10 + u32(name[3] - '0');
}

} // namespace

bool IsHis(const std::filesystem::path& file) {
    const auto pac = PacArchive::Open(file);
    if (!pac) {
        return false;
    }
    std::ifstream in{file, std::ios::binary};
    for (const PacEntry& entry : pac->Entries()) {
        std::array<u8, 24> head{};
        if (entry.size < head.size()) {
            continue;
        }
        in.seekg(entry.offset);
        if (!in.read(reinterpret_cast<char*>(head.data()), head.size())) {
            return false;
        }
        u32 size;
        std::memcpy(&size, &head[16], sizeof(size));
        if (std::memcmp(head.data(), "LZS", 4) != 0 || size != TextureSize) {
            continue;
        }
        std::vector<u8> stored;
        std::vector<u8> raw;
        if (pac->ReadEntry(entry, &stored) && LzsUnpack(stored, &raw) &&
            raw.size() >= PartStart + PartSize &&
            DigestHex(Sha256(raw.data() + PartStart, PartSize)) == PartDigest) {
            return true;
        }
    }
    return false;
}

void OnFileOpened(std::string_view guest_path, const std::filesystem::path& file) {
    const u32 monster = MonsterOf(guest_path);
    if (monster == 0) {
        return;
    }
    // Looked at once, unless it is another file by now.
    struct Known {
        u64 size;
        std::filesystem::file_time_type time;
        bool his;
    };
    static std::map<std::filesystem::path, Known> known;
    std::error_code error;
    const u64 size = std::filesystem::file_size(file, error);
    if (error) {
        return;
    }
    const auto time = std::filesystem::last_write_time(file, error);
    std::scoped_lock lock{g_mutex};
    auto it = known.find(file);
    if (it == known.end() || it->second.size != size || it->second.time != time) {
        it = known.insert_or_assign(file, Known{size, time, IsHis(file)}).first;
        if (it->second.his) {
            LOG_INFO(Core, "Godzilla Ultima is in {}", guest_path);
        }
    }
    if (g_done) {
        g_opened.clear();
        g_done = false;
    }
    if (g_opened.size() < 64) {
        g_opened.push_back({monster, it->second.his});
    }
}

void OnBattleEnd() {
    std::scoped_lock lock{g_mutex};
    g_done = true;
}

bool IsThere(const std::array<u32, 4>& fighters) {
    std::scoped_lock lock{g_mutex};
    const bool are_known = std::ranges::any_of(
        fighters, [](u32 number) { return number > 0 && number <= LastMonster; });
    return std::ranges::any_of(g_opened, [&](const Opened& opened) {
        return opened.his &&
               (!are_known || std::ranges::find(fighters, opened.monster) != fighters.end());
    });
}

} // namespace Core::Godzilla::Ultima
