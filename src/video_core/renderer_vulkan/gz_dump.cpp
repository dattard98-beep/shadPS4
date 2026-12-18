// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>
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
        Put<u32>(f, static_cast<u32>(b.data.size()));
        Put<u32>(f, b.flags);
        Put<u64>(f, b.hash);
        f.write(reinterpret_cast<const char*>(b.data.data()),
                static_cast<std::streamsize>(b.data.size()));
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
        if (--frames_left == 0) {
            g_capturing.store(false);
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
    {
        std::ifstream t(trigger);
        int v = 0;
        if (t >> v && v >= 1 && v <= 8) {
            n = static_cast<u32>(v);
        }
    }
    std::filesystem::remove(trigger, ec);
    Clear();
    frames_left = n;
    g_capturing.store(true);
    LOG_INFO(Render, "GzDump: capture armed for {} frame(s)", n);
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
