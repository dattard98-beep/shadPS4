// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <atomic>
#include <fstream>
#include <mutex>
#include "common/logging/log.h"
#include "common/path_util.h"
#include "core/godzilla/weather_thunder.h"

#include "core/godzilla/skin_select.h"

namespace Core::Godzilla::SkinSelect {

namespace {
std::atomic<const volatile u8*> g_table{nullptr};
std::atomic<u8> g_table_size{0};
} // namespace

void SetTable(const volatile u8* table, u8 size) {
    g_table_size = size;
    g_table = table;
}

char Letter(u8 monster) {
    const volatile u8* table = g_table;
    if (!table || monster >= g_table_size) {
        return 'a';
    }
    const u8 skin = table[monster];
    return skin < 25 ? static_cast<char>('a' + skin) : 'a';
}

namespace {
std::atomic<u8*> options{nullptr};
std::atomic<int> last_mode{-1};
std::atomic<int> last_volume{-1};
std::mutex volume_mutex;
auto VolumePath() {
    return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "weather_volume.txt";
}
} // namespace
void RegisterOptions(u8* data) {
    int mode = 0;
    if (std::ifstream{VolumePath().parent_path() / "streamer_mode.txt"} >> mode && mode == 1)
        data[0] = 1;
    last_mode = data[0];
    int level = 10;
    int saved{};
    if (std::ifstream{VolumePath()} >> saved && saved >= 0 && saved <= 10)
        level = saved;
    data[2] = u8(level);
    last_volume = level;
    Weather::Thunder::SetVolume(level * 10);
    options.store(data);
}
bool Enabled() {
    return options.load() != nullptr;
}
bool Streaming() {
    auto* data = options.load();
    return data && std::atomic_ref<u8>(data[0]).load(std::memory_order_relaxed) == 1;
}
void CheckWeatherVolume() {
    auto* data = options.load();
    if (!data)
        return;
    const int mode = Streaming() ? 1 : 0;
    if (last_mode.exchange(mode) != mode) {
        if (!(std::ofstream{VolumePath().parent_path() / "streamer_mode.txt"} << mode << '\n'))
            LOG_WARNING(Core, "Unable to save Streamer Mode");
        LOG_INFO(Core, "Streamer Mode {}", mode);
    }
    const int level = std::atomic_ref<u8>(data[2]).load(std::memory_order_relaxed);
    if (level > 10 || level == last_volume.load())
        return;
    std::scoped_lock lock{volume_mutex};
    if (level == last_volume.exchange(level))
        return;
    Weather::Thunder::SetVolume(level * 10);
    if (!(std::ofstream{VolumePath()} << level << '\n'))
        LOG_WARNING(Core, "Unable to save weather volume");
}
void CharacterOpened(std::string_view path, bool supported) {
    auto* data = options.load();
    if (!data || path.size() != 18 || !path.starts_with("/app0/ch") || !path.ends_with("_00.pac"))
        return;
    const int id = (path[8] - '0') * 10 + path[9] - '0';
    struct Theme {
        int id;
        u32 slot;
    };
    constexpr Theme themes[]{{4, 11}, {5, 12}, {13, 24}, {14, 13}, {19, 30}};
    for (const auto& theme : themes) {
        if (theme.id != id)
            continue;
        const u32 cue =
            supported ? 0x20000000u | (u32(id) << 21) | theme.slot : 0x20000000u | u32(id + 5);
        auto& entry = reinterpret_cast<u32*>(data + 16)[id];
        std::atomic_ref<u32>(entry).store(cue);
        LOG_INFO(Core, "Godzilla music: {} theme {:#x}", path, cue);
    }
}
} // namespace Core::Godzilla::SkinSelect
