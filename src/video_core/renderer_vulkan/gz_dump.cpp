// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <vector>

#include "common/logging/log.h"
#include "common/path_util.h"
#include "video_core/renderer_vulkan/gz_dump.h"

namespace GzDump {

std::atomic<bool> g_capturing{false};

namespace {

constexpr u32 NoBlob = 0xFFFFFFFFu;
constexpr u32 MaxBlobBytes = 16u << 20;
constexpr u64 MaxTotalBytes = 384ull << 20;

struct UserData {
    u32 stage;
    u64 pgm_hash;
    std::vector<u32> dwords;
};
struct BufRec {
    u32 kind, stage, slot;
    u64 address;
    u32 size, stride, num_records, dst_sel_fmt, blob;
};
struct AttrRec {
    u32 location, binding, format, offset;
};
struct Draw {
    DrawInfo info;
    u32 index;
    std::vector<UserData> ud;
    std::vector<BufRec> bufs;
    std::vector<AttrRec> attrs;
};
struct Blob {
    std::vector<u8> data;
    u32 flags;
    u64 hash;
};

std::mutex mtx;
std::vector<Draw> draws;
std::vector<Blob> blobs;
std::unordered_map<u64, std::vector<u32>> blob_by_hash;
u64 total_bytes = 0;
u32 frames_left = 0;
bool unlimited = false;
std::unordered_set<u64> written_keys; // big blobs already saved in an earlier file of this capture
u32 stop_poll = 0;
u32 file_counter = 0;
u32 flip_counter = 0;
u32 poll_counter = 0;
Draw current{};
bool in_draw = false;

u64 Hash(const u8* p, u32 n) {
    u64 h = 1469598103934665603ull;
    for (u32 i = 0; i < n; ++i) {
        h = (h ^ p[i]) * 1099511628211ull;
    }
    return h ^ n;
}

u32 AddBlob(const u8* data, u32 size) {
    const bool truncated = size > MaxBlobBytes;
    const u32 stored = truncated ? MaxBlobBytes : size;
    const u64 h = Hash(data, stored);
    auto& bucket = blob_by_hash[h];
    for (const u32 id : bucket) {
        if (blobs[id].data.size() == stored &&
            std::memcmp(blobs[id].data.data(), data, stored) == 0) {
            return id;
        }
    }
    if (total_bytes + stored > MaxTotalBytes) {
        return NoBlob;
    }
    total_bytes += stored;
    blobs.push_back({std::vector<u8>(data, data + stored), truncated ? 1u : 0u, h});
    bucket.push_back(static_cast<u32>(blobs.size() - 1));
    return static_cast<u32>(blobs.size() - 1);
}

template <typename T>
void Put(std::ofstream& f, const T& v) {
    f.write(reinterpret_cast<const char*>(&v), sizeof(T));
}

void WriteFile() {
    const auto dir = Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "gzdump";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto path = dir / ("gzdump_" + std::to_string(file_counter++) + ".bin");
    std::ofstream f(path, std::ios::binary);
    if (!f) {
        LOG_ERROR(Render, "GzDump: cannot write {}", path.string());
        return;
    }
    f.write("GZD1", 4);
    Put<u32>(f, 1);
    Put<u32>(f, flip_counter);
    Put<u32>(f, static_cast<u32>(blobs.size()));
    Put<u32>(f, static_cast<u32>(draws.size()));
    for (const auto& b : blobs) {
        // Big buffers that repeat from frame to frame (vertex/index data) are written once per
        // capture; later files keep only the hash (flag bit1 = data is in an earlier file).
        const u64 key = b.hash ^ (u64(b.data.size()) << 40);
        const bool omit = b.data.size() >= 1024 && !(b.flags & 1) && written_keys.count(key) != 0;
        if (!omit && b.data.size() >= 1024) {
            written_keys.insert(key);
        }
        Put<u32>(f, static_cast<u32>(b.data.size()));
        Put<u32>(f, b.flags | (omit ? 2u : 0u));
        Put<u64>(f, b.hash);
        if (!omit) {
            f.write(reinterpret_cast<const char*>(b.data.data()),
                    static_cast<std::streamsize>(b.data.size()));
        }
    }
    for (const auto& d : draws) {
        Put<u32>(f, d.index);
        Put<u32>(f, d.info.kind);
        Put<u64>(f, d.info.vs_hash);
        Put<u64>(f, d.info.ps_hash);
        Put<u32>(f, d.info.num_indices);
        Put<u32>(f, d.info.num_instances);
        Put<u32>(f, d.info.index_offset);
        Put<u32>(f, d.info.index_type);
        Put<u32>(f, d.info.base_vertex);
        Put<u32>(f, d.info.base_instance);
        Put<u32>(f, static_cast<u32>(d.ud.size()));
        for (const auto& u : d.ud) {
            Put<u32>(f, u.stage);
            Put<u64>(f, u.pgm_hash);
            Put<u32>(f, static_cast<u32>(u.dwords.size()));
            f.write(reinterpret_cast<const char*>(u.dwords.data()),
                    static_cast<std::streamsize>(u.dwords.size() * 4));
        }
        Put<u32>(f, static_cast<u32>(d.bufs.size()));
        for (const auto& b : d.bufs) {
            Put<u32>(f, b.kind);
            Put<u32>(f, b.stage);
            Put<u32>(f, b.slot);
            Put<u64>(f, b.address);
            Put<u32>(f, b.size);
            Put<u32>(f, b.stride);
            Put<u32>(f, b.num_records);
            Put<u32>(f, b.dst_sel_fmt);
            Put<u32>(f, b.blob);
        }
        Put<u32>(f, static_cast<u32>(d.attrs.size()));
        for (const auto& a : d.attrs) {
            Put<u32>(f, a.location);
            Put<u32>(f, a.binding);
            Put<u32>(f, a.format);
            Put<u32>(f, a.offset);
        }
    }
    LOG_INFO(Render, "GzDump: wrote {} ({} draws, {} blobs, {} MiB)", path.string(), draws.size(),
             blobs.size(), total_bytes >> 20);
}

void Clear() {
    draws.clear();
    blobs.clear();
    blob_by_hash.clear();
    total_bytes = 0;
    in_draw = false;
}

} // namespace

void OnFlip() {
    std::scoped_lock lk{mtx};
    ++flip_counter;
    if (g_capturing.load()) {
        // The frame that just finished is the captured one.
        WriteFile();
        Clear();
        bool stop = false;
        if (unlimited) {
            if (++stop_poll >= 5) {
                stop_poll = 0;
                const auto stop_file =
                    Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "gzdump.stop";
                std::error_code sec;
                if (std::filesystem::exists(stop_file, sec)) {
                    std::filesystem::remove(stop_file, sec);
                    stop = true;
                }
            }
        } else if (--frames_left == 0) {
            stop = true;
        }
        if (stop) {
            g_capturing.store(false);
            LOG_INFO(Render, "GzDump: capture finished ({} files)", file_counter);
        }
        return;
    }
    if (++poll_counter < 15) {
        return;
    }
    poll_counter = 0;
    const auto trigger = Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "gzdump.trigger";
    std::error_code ec;
    if (!std::filesystem::exists(trigger, ec)) {
        return;
    }
    u32 n = 1;
    unlimited = false;
    {
        std::ifstream t(trigger);
        std::string word;
        if (t >> word) {
            if (word == "all" || word == "0") {
                unlimited = true;
            } else {
                const long v = std::strtol(word.c_str(), nullptr, 10);
                if (v >= 1) {
                    n = static_cast<u32>(std::min<long>(v, 100000));
                }
            }
        }
    }
    std::filesystem::remove(trigger, ec);
    Clear();
    written_keys.clear();
    stop_poll = 0;
    frames_left = n;
    g_capturing.store(true);
    if (unlimited) {
        LOG_INFO(Render, "GzDump: capture armed until gzdump.stop appears");
    } else {
        LOG_INFO(Render, "GzDump: capture armed for {} frame(s)", n);
    }
}

void BeginDraw(const DrawInfo& info) {
    std::scoped_lock lk{mtx};
    if (!g_capturing.load()) {
        return;
    }
    current = {};
    current.info = info;
    current.index = static_cast<u32>(draws.size());
    in_draw = true;
}

void AddUserData(u32 stage, u64 pgm_hash, const u32* dwords, u32 dword_count) {
    std::scoped_lock lk{mtx};
    if (!in_draw) {
        return;
    }
    current.ud.push_back({stage, pgm_hash, std::vector<u32>(dwords, dwords + dword_count)});
}

void AddBuffer(u32 kind, u32 stage, u32 slot, u64 address, u32 size, u32 stride, u32 num_records,
               u32 dst_sel_fmt, const u8* data, u32 data_size) {
    std::scoped_lock lk{mtx};
    if (!in_draw) {
        return;
    }
    const u32 blob = (data && data_size) ? AddBlob(data, data_size) : NoBlob;
    current.bufs.push_back({kind, stage, slot, address, size, stride, num_records, dst_sel_fmt, blob});
}

void AddAttribute(u32 location, u32 binding, u32 format, u32 offset) {
    std::scoped_lock lk{mtx};
    if (in_draw) {
        current.attrs.push_back({location, binding, format, offset});
    }
}

void EndDraw() {
    std::scoped_lock lk{mtx};
    if (!in_draw) {
        return;
    }
    in_draw = false;
    draws.push_back(std::move(current));
    current = {};
}

} // namespace GzDump
