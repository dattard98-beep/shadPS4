// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Godzilla frame dump: records what the game really hands the GPU for one frame (skin matrices,
// vertex buffers, index buffers, shader user data) so an external model viewer can be checked
// against the game number by number.
//
// Trigger: create an (optionally non-empty) file named "gzdump.trigger" in the shadPS4 user
// folder. The first word may be the number of frames to capture (default 1) or "all"/"0" to keep
// capturing every presented frame until a file named "gzdump.stop" appears in the same folder. Each
// captured frame is written to <user folder>/gzdump/gzdump_<n>.bin and the trigger file is removed.
// Big buffers that repeat from frame to frame are stored once per capture (blob flag bit1 set =
// data omitted, look it up by hash in an earlier file). Nothing is recorded or allocated while no capture is armed.
//
// File layout (little endian):
//   char[4] "GZD1"; u32 version(=1); u32 frame_number; u32 blob_count; u32 draw_count;
//   blob_count x { u32 size; u32 flags(bit0 truncated, bit1 data omitted); u64 hash; u8 data[size unless bit1]; }   (id = index)
//   draw_count x {
//       u32 draw_index; u32 kind(0 draw,1 indexed,2 indirect,3 indirect indexed);
//       u64 vs_hash; u64 ps_hash; u32 num_indices; u32 num_instances; u32 index_offset;
//       u32 index_type(0 u16,1 u32); u32 base_vertex; u32 base_instance;
//       u32 ud_count;   ud_count   x { u32 stage; u64 pgm_hash; u32 dword_count; u32 dwords[] }
//       u32 buf_count;  buf_count  x { u32 kind(0 shader buf,1 vertex,2 index); u32 stage; u32 slot;
//                                      u64 address; u32 size; u32 stride; u32 num_records;
//                                      u32 dst_sel_fmt; u32 blob(0xFFFFFFFF = none) }
//       u32 attr_count; attr_count x { u32 location; u32 binding; u32 format; u32 offset }
//   }

#pragma once

#include <atomic>

#include "common/types.h"

namespace GzDump {

extern std::atomic<bool> g_capturing;

[[nodiscard]] inline bool IsCapturing() noexcept {
    return g_capturing.load(std::memory_order_relaxed);
}

/// Call once per presented game frame. Polls for the trigger and finishes a running capture.
void OnFlip();

struct DrawInfo {
    u32 kind{};
    u64 vs_hash{};
    u64 ps_hash{};
    u32 num_indices{};
    u32 num_instances{};
    u32 index_offset{};
    u32 index_type{};
    u32 base_vertex{};
    u32 base_instance{};
};

void BeginDraw(const DrawInfo& info);
void AddUserData(u32 stage, u64 pgm_hash, const u32* dwords, u32 dword_count);
/// data may be null (only the descriptor is recorded). The bytes are copied immediately.
void AddBuffer(u32 kind, u32 stage, u32 slot, u64 address, u32 size, u32 stride, u32 num_records,
               u32 dst_sel_fmt, const u8* data, u32 data_size);
void AddAttribute(u32 location, u32 binding, u32 format, u32 offset);
void EndDraw();

} // namespace GzDump
