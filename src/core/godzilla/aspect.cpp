// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-FileCopyrightText: Copyright 2026 Minus Two contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/godzilla/aspect.h"
#include "mt_graphics.h"
#include "mt_settings.h"

namespace Core::Godzilla::Aspect {

namespace {

constexpr std::array<u8, 4> SixteenNinths = {0x39, 0x8e, 0xe3, 0x3f};

// Layout cameras' projection update; the aspect load (vbroadcastss xmm11, [rbx + 0x29c]) is at 36.
constexpr std::array<u8, 45> LayoutProjection = {
    0x55, 0x48, 0x89, 0xe5, 0x53, 0x50, 0x48, 0x89, 0xfb, 0xc4, 0x62, 0x79, 0x18, 0x8b, 0xa0,
    0x02, 0x00, 0x00, 0xc4, 0x62, 0x79, 0x18, 0x93, 0xa4, 0x02, 0x00, 0x00, 0xc4, 0xe2, 0x79,
    0x18, 0x93, 0x98, 0x02, 0x00, 0x00, 0xc4, 0x62, 0x79, 0x18, 0x9b, 0x9c, 0x02, 0x00, 0x00};
constexpr u64 SiteOffset = 36;
constexpr u64 SiteBytes = 9;
constexpr u64 StubBytes = 64;

float Parse(const char* text) {
    unsigned width = 0, height = 0;
    char separator = 0;
    if (!text || std::sscanf(text, "%u%c%u", &width, &separator, &height) != 3 ||
        (separator != 'x' && separator != ':') || !width || !height) {
        return 0.0f;
    }
    return float(width) / float(height);
}

bool CameraImmediate(const u8* p) {
    if (p[-1] >= 0xb8 && p[-1] <= 0xbf) {
        return true;
    }
    const u32 disp8 = p[-2];
    const u32 disp32 = p[-5];
    if (p[-3] == 0xc7 && disp8 >> 6 == 1 && (disp8 >> 3 & 7) == 0 && (disp8 & 7) != 4) {
        return true;
    }
    return p[-6] == 0xc7 && disp32 >> 6 == 2 && (disp32 >> 3 & 7) == 0 && (disp32 & 7) != 4;
}

u32 SetCameras(u8* code, u64 size, float screen) {
    u32 count = 0;
    for (u64 at = 8; at + 4 <= size; ++at) {
        if (code[at] != SixteenNinths[0] ||
            std::memcmp(code + at, SixteenNinths.data(), SixteenNinths.size()) != 0 ||
            !CameraImmediate(code + at)) {
            continue;
        }
        std::memcpy(code + at, &screen, sizeof(screen));
        ++count;
    }
    return count;
}

void EmitLayoutStub(u8* code, const u8* site, float screen) {
    static constexpr u8 load[] = {0x8b, 0x83, 0x9c, 0x02, 0x00, 0x00};
    u64 n = 0;
    const auto put = [&](std::initializer_list<u8> bytes) {
        for (const u8 b : bytes) {
            code[n++] = b;
        }
    };
    std::memcpy(code + n, load, sizeof(load));
    n += sizeof(load);
    put({0x2d, 0x20, 0x8e, 0xe3, 0x3f});
    put({0x83, 0xf8, 0x40});
    put({0x73, 0x07});
    put({0xb8});
    std::memcpy(code + n, &screen, sizeof(screen));
    n += sizeof(screen);
    put({0xeb, u8(sizeof(load))});
    std::memcpy(code + n, load, sizeof(load));
    n += sizeof(load);
    put({0xc5, 0x79, 0x6e, 0xd8});
    put({0xc4, 0x41, 0x79, 0x70, 0xdb, 0x00});
    const s32 back = s32((site + SiteBytes) - (code + n + 5));
    put({0xe9});
    std::memcpy(code + n, &back, sizeof(back));
}

bool HookLayouts(u8* code, u64 size, const ExactMath::Allocator& allocate, float screen) {
    if (size < LayoutProjection.size()) {
        return false;
    }
    for (u64 at = 0; at + LayoutProjection.size() <= size; ++at) {
        if (std::memcmp(code + at, LayoutProjection.data(), LayoutProjection.size()) != 0) {
            continue;
        }
        u8* site = code + at + SiteOffset;
        u8* stub = allocate(StubBytes);
        if (!stub) {
            return false;
        }
        const s64 distance = stub - (site + 5);
        const s64 back = (site + SiteBytes) - (stub + StubBytes);
        if (distance != s32(distance) || back != s32(back)) {
            return false;
        }
        EmitLayoutStub(stub, site, screen);
        const s32 rel = s32(distance);
        site[0] = 0xe9;
        std::memcpy(site + 1, &rel, sizeof(rel));
        std::memset(site + 5, 0xcc, SiteBytes - 5);
        return true;
    }
    return false;
}

} // namespace

float ScreenAspect() {
    if (const char* scene = std::getenv("MT_SCENE_SIZE"); scene && scene[0]) {
        return Parse(scene);
    }
    const auto names = MtGraphics::ResolutionNames();
    const int index =
        std::clamp(MtSettings::Get().render_resolution.load(), 0, int(names.size()) - 1);
    if (!MtGraphics::WiderThan16x9(names[index])) {
        return 0.0f;
    }
    const auto [width, height] = MtGraphics::ResolutionSize(names[index]);
    return float(width) / float(height);
}

Report Apply(u8* code, u64 size, const ExactMath::Allocator& allocate, float screen) {
    if (screen <= 16.0f / 9.0f + 0.01f) {
        return {};
    }
    return {SetCameras(code, size, screen), HookLayouts(code, size, allocate, screen)};
}

} // namespace Core::Godzilla::Aspect
