// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla weather: wet ground, puddles and snow that builds up, on everything of a stage.
//
// Like weather_sky.h it is written for any kind of number F and added to the game's own shaders.

#pragma once

#include <array>
#include <bit>

#include "common/types.h"
#include "core/godzilla/weather_sky.h"

namespace Core::Godzilla::Weather::Ground {

// The amounts travel in the lowest bits of two values every shader of a stage reads: too small
// to be seen in a color. The brightness has the wetness and the snow, 6 bits each; the first
// value of the distance fog has the time, the second one how much red mist there is.
constexpr u32 TagMask = 0xfff;
constexpr float TicksPerSecond = 30.0f;
constexpr u32 TickCount = 4000; // then from 0 again; the rings of raindrops fit in evenly

constexpr u32 MistMost = 63;

inline float Tag(float value, u32 tag) {
    return std::bit_cast<float>((std::bit_cast<u32>(value) & ~TagMask) | (tag & TagMask));
}
inline u32 Amounts(float wet, float snow) {
    const auto six = [](float v) {
        return u32((v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v) * 63.0f + 0.5f);
    };
    return six(wet) << 6 | six(snow);
}

template <typename F>
struct Surface {
    std::array<F, 3> color; // of the texture, changed
    F puddle;               // 0 to 1
};

// `color` is the stage's texture there, `position` the point in the world, `up` how much the
// surface faces the sky (-1 to 1) and `amounts` the brightness' lowest bits.
template <typename F>
Surface<F> Cover(const std::array<F, 3>& color, const std::array<F, 3>& position, const F& up,
                 const F& amounts) {
    using M = Sky::Math<F>;
    const F high = Floor(amounts * (1.0f / 64.0f));
    const F wet = high * (1.0f / 63.0f);
    const F snow = (amounts - high * 64.0f) * (1.0f / 63.0f);

    const F large = M::Noise(position[0] * 0.047f + 31.0f, position[2] * 0.047f + 17.0f);
    const F middle = M::Noise(position[0] * 0.137f + 5.0f, position[2] * 0.137f + 71.0f);
    const F small = M::Noise(position[0] * 0.53f + 11.0f, position[2] * 0.53f + 43.0f);

    const F faces = M::Smooth(up, 0.35f, 0.75f);
    const F level = M::Smooth(up, 0.93f, 0.985f);

    // Puddles stand in the low spots and spread with the rain.
    const F low = large * 0.6f + middle * 0.3f + small * 0.1f;
    const F shore = F(0.80f) - wet * 0.22f;
    const F filled = M::Saturate((low - shore) * 28.0f) * level * M::Saturate(wet * 5.0f);

    // Snow lies in patches first, then on everything that faces up.
    const F lies = middle * 0.45f + large * 0.3f + small * 0.25f + (up - 1.0f) * 0.4f;
    const F edge = F(0.90f) - snow;
    const F cover = M::Saturate((lies - edge) * 4.0f) * faces * M::Saturate(snow * 10.0f);

    const F damp = (F(1.0f) - wet * (F(0.16f) + faces * 0.26f)) * (F(1.0f) - filled * 0.5f);
    const F shade = F(0.64f) + small * 0.10f;
    const std::array<float, 3> tint{0.94f, 0.98f, 1.04f};
    Surface<F> out;
    for (u32 i = 0; i < 3; ++i) {
        out.color[i] = M::Mix(color[i] * damp, shade * tint[i], cover);
    }
    out.puddle = filled * (F(1.0f) - cover);
    return out;
}

// What a puddle mirrors, over the finished `color`. `fog` is the distance fog (color, density),
// `start` and `inverse` its range, `brightness` the one of the picture, `ticks` the time.
template <typename F>
std::array<F, 3> Mirror(const std::array<F, 3>& color, const F& puddle,
                        const std::array<F, 3>& position, const F& depth,
                        const std::array<F, 4>& fog, const F& start, const F& inverse,
                        const F& brightness, const F& ticks) {
    using M = Sky::Math<F>;
    const F seconds = ticks * (1.0f / TicksPerSecond);
    const F distance = Abs(depth);
    // Water mirrors more the flatter one looks at it.
    const F steep = M::Saturate(Rcp(Max(distance, F(1.0f))) * 30.0f);
    const F flat = F(1.0f) - steep;
    const F mirrors = F(0.24f) + flat * flat * 0.5f;

    // Rings of raindrops.
    const F x = position[0] * 0.42f;
    const F y = position[2] * 0.42f;
    const F cell_x = Floor(x);
    const F cell_y = Floor(y);
    const F chance = M::Hash(cell_x, cell_y);
    const F age = Fract(seconds * 1.2f + chance * 7.0f);
    const F dx = x - cell_x - 0.35f - chance * 0.3f;
    const F dy = y - cell_y - 0.65f + chance * 0.3f;
    const F ring = M::Saturate(F(1.0f) - Abs(Sqrt(dx * dx + dy * dy) - age * 0.33f) * 16.0f) *
                   (F(1.0f) - age) * M::Saturate(F(1.6f) - distance * 0.008f);

    const F sky =
        F(0.36f) + M::Noise(position[0] * 0.021f + 3.0f, position[2] * 0.021f + 9.0f) * 0.34f;
    const F hidden = M::Saturate((distance - start) * inverse) * fog[3];
    const F amount = puddle * mirrors * (F(1.0f) - hidden);
    std::array<F, 3> out;
    for (u32 i = 0; i < 3; ++i) {
        out[i] = M::Mix(color[i], fog[i] * (sky + ring * 0.35f) * brightness, amount);
    }
    return out;
}

// Ultima's mist, that drifts over the ground in banks, over the finished `color`. `amount` is the
// second fog value's lowest bits, the others are as above.
template <typename F>
std::array<F, 3> Drift(const std::array<F, 3>& color, const std::array<F, 3>& position,
                       const F& depth, const std::array<F, 4>& fog, const F& brightness,
                       const F& ticks, const F& amount) {
    using M = Sky::Math<F>;
    // The time starts over now and then: back and forth, so the banks never jump.
    const F half = ticks * (1.0f / float(TickCount));
    const F way = Abs(half - 0.5f) * 14.0f;
    const F x = position[0] * 0.017f + position[1] * 0.011f + way;
    const F y = position[2] * 0.017f - position[1] * 0.013f - way * 0.45f;
    const F large = M::Noise(x, y);
    const F banks = large * 0.55f +
                    M::Noise(x * 2.7f + large * 1.6f, y * 2.7f + way * 0.5f) * 0.3f +
                    M::Noise(x * 6.1f - way * 0.8f, y * 6.1f + large * 2.0f) * 0.15f;
    const F thick = M::Smooth(banks, 0.30f, 0.72f);

    // Up to the waist of a kaiju, and none right before the camera.
    const F height = Max(position[1], F(0.0f)) * (1.0f / 38.0f);
    const F low = Rcp(height * height + 1.0f);
    const F away = M::Saturate(Abs(depth) * (1.0f / 170.0f) - 0.12f);
    const F cover = thick * low * away * M::Saturate(amount * (1.0f / float(MistMost))) * 0.78f;
    const F shade = (F(0.34f) + banks * 0.52f) * brightness;
    std::array<F, 3> out;
    for (u32 i = 0; i < 3; ++i) {
        out[i] = M::Mix(color[i], fog[i] * shade, cover);
    }
    return out;
}

} // namespace Core::Godzilla::Weather::Ground
