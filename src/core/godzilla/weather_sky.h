// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla weather: clouds and lightning in the sky.
//
// Written once for any kind of number F: the shader recompiler adds it to the game's sky shader
// with F as a value of its program, a test draws it with F as a float. F has + - * with F and
// float, and Fract, Floor, Min, Max, Abs, Sqrt, Rcp and SinCos in its namespace.

#pragma once

#include <array>

#include "common/types.h"

namespace Core::Godzilla::Weather::Sky {

// The game's sky shader. All stages use the same one.
constexpr u64 ShaderHash = 0x5a88d7e8;

// Where in its constants the four SkyFogParam values are. The weather writes {seconds, 0, strike,
// least amount of fog}; a second value of 0 never comes from the game's own stages, which all
// have a length there, and gives the stock part of the shader nothing but the least amount.
constexpr u32 ParamsOffset = 24;

// The third value: cover * 4096 + strike + flash + 1.
constexpr u32 CoverRain = 0;
constexpr u32 CoverStorm = 1;
constexpr u32 CoverSnow = 2;
constexpr u32 StrikeBolt = 8; // in the shape: a bolt, not only light in the clouds

struct Strike {
    float angle = 0.0f; // around the sky, 0 to 1
    u32 shape = 0;      // 0 to 15
    float flash = 0.0f; // 0 to 1
};

inline float Pack(u32 cover, const Strike& strike) {
    const float turns = strike.angle - float(s32(strike.angle)) + 1.0f;
    const u32 angle = u32(turns * 256.0f) & 255;
    const float flash = strike.flash < 0.0f ? 0.0f : strike.flash > 0.99f ? 0.99f : strike.flash;
    return float(cover * 4096 + angle * 16 + (strike.shape & 15) + 1) + flash;
}

template <typename F>
struct Math {
    static F Saturate(const F& v) {
        return Min(Max(v, F(0.0f)), F(1.0f));
    }
    static F Mix(const F& a, const F& b, const F& t) {
        return a + (b - a) * t;
    }
    static F Smooth(const F& v, float from, float to) {
        const F t = Saturate((v - from) * (1.0f / (to - from)));
        return t * t * (F(3.0f) - t * 2.0f);
    }

    static F Hash(const F& x, const F& y) { // 0 to 1
        const F a = Fract(x * 0.1031f);
        const F b = Fract(y * 0.1031f);
        const F d = a * (b + 33.33f) + b * (a + 33.33f) + a * (a + 33.33f);
        return Fract((a + b + d * 2.0f) * (a + d));
    }
    static F Noise(const F& x, const F& y) { // 0 to 1
        const F ix = Floor(x);
        const F iy = Floor(y);
        const F fx = x - ix;
        const F fy = y - iy;
        const F ux = fx * fx * (F(3.0f) - fx * 2.0f);
        const F uy = fy * fy * (F(3.0f) - fy * 2.0f);
        return Mix(Mix(Hash(ix, iy), Hash(ix + 1.0f, iy), ux),
                   Mix(Hash(ix, iy + 1.0f), Hash(ix + 1.0f, iy + 1.0f), ux), uy);
    }
    static F Clouds(F x, F y, u32 octaves) { // 0 to 1
        F sum(0.0f);
        float size = 0.5f;
        float total = 0.0f;
        for (u32 i = 0; i < octaves; ++i) {
            sum = sum + Noise(x, y) * size;
            total += size;
            size *= 0.5f;
            const F turned = x * 1.62f + y * 1.18f + 19.7f;
            y = y * 1.62f - x * 1.18f + 7.3f;
            x = turned;
        }
        return sum * (1.0f / total);
    }
    // Sideways way of a bolt at height y.
    static F Path(const F& y, const F& seed) {
        return (Noise(y * 9.0f, seed) - 0.5f) * 0.12f +
               (Noise(y * 27.0f, seed + 3.7f) - 0.5f) * 0.065f +
               (Noise(y * 80.0f, seed + 8.1f) - 0.5f) * 0.022f;
    }
    static F Line(const F& distance, float width, float halo) {
        const F away = Abs(distance);
        const F core = Saturate(F(1.6f) - away * (1.0f / width));
        const F glow = Rcp(away * (1.0f / halo) + 1.0f);
        return core + glow * glow * 0.5f;
    }
};

// `color` is what the sky shader puts out, `position` the point of the sky in the world and
// `params` the four values above.
template <typename F>
std::array<F, 3> Draw(const std::array<F, 3>& color, const std::array<F, 3>& position,
                      const std::array<F, 4>& params) {
    using M = Math<F>;
    // The packed values.
    const F packed = params[2] - 1.0f;
    const F flash = Fract(packed);
    const F number = packed - flash;
    const F cover = Floor(number * (1.0f / 4096.0f));
    const F strike = number - cover * 4096.0f;
    const F angle_number = Floor(strike * (1.0f / 16.0f));
    const F shape = strike - angle_number * 16.0f;
    const F is_bolt = M::Saturate(shape - 6.5f);
    const F storm = M::Saturate(F(1.0f) - Abs(cover - 1.0f));
    const F snow = M::Saturate(cover - 1.0f);
    const F time = params[0];

    // The direction, from the middle of the stage.
    const F inverse = Rcp(Sqrt(position[0] * position[0] + position[1] * position[1] +
                               position[2] * position[2] + 1.0f));
    const F dx = position[0] * inverse;
    const F dy = position[1] * inverse;
    const F dz = position[2] * inverse;
    const F height = Max(dy, F(0.0f));

    // A flat layer of clouds, blown over the stage.
    const F spread = Rcp(height + 0.16f);
    const F x = dx * spread * 1.15f + time * 0.011f;
    const F y = dz * spread * 1.15f + time * 0.006f;
    const F large = M::Clouds(x, y, 4);
    const F fine = M::Clouds(x * 2.3f + large * 2.2f + time * 0.009f, y * 2.3f - large * 1.7f, 4);
    const F thick = M::Smooth(large * 0.62f + fine * 0.38f, 0.33f, 0.68f);
    const F edge = M::Smooth(fine, 0.35f, 0.75f);

    // Dark where thick, light between; near the horizon it goes over to the haze of the stage.
    const F dark = M::Mix(M::Mix(F(0.62f), F(0.80f), snow), F(0.36f), storm);
    const F bright = M::Mix(F(1.22f), F(1.45f), storm);
    const F shade = M::Mix(bright, dark, thick) * (F(0.86f) + edge * 0.28f);
    const F above = M::Smooth(height, 0.02f, 0.22f);
    const F clouds = M::Mix(F(1.0f), shade, above);

    // Lightning: towards it, across it, and the height on a wall that stands there.
    const auto [sine, cosine] = SinCos((angle_number + 0.5f) * (6.2831853f / 256.0f));
    const F towards = dx * sine + dz * cosine;
    const F across = dx * cosine - dz * sine;
    const F wall = Rcp(Max(towards, F(0.05f)));
    const F wx = across * wall;
    const F wy = dy * wall;
    const F front = M::Smooth(towards, 0.1f, 0.4f);

    // Light in the clouds around it, more where they are thin.
    const F gx = wx * 1.5f;
    const F gy = (wy - 0.42f) * 2.1f;
    const F near = Rcp((gx * gx + gy * gy) * 5.0f + 1.0f);
    const F glow =
        flash * front * near * near * (F(0.25f) + (F(1.0f) - thick) * 1.5f + edge * 0.5f) * above;

    // The bolt, from the clouds to the ground, with two branches.
    const F seed = shape * 5.3f + angle_number * 0.77f;
    const F middle = M::Path(wy, seed);
    const F top = M::Smooth(wy, 0.62f, 0.36f);
    F bolt = M::Line(wx - middle, 0.0024f, 0.011f) * top;
    const F side = Floor(Fract(seed * 0.37f) * 2.0f) * 2.0f - 1.0f;
    for (u32 i = 0; i < 2; ++i) {
        const F from =
            F(0.34f - 0.13f * float(i)) + Fract(seed * (0.71f + 0.2f * float(i))) * 0.07f;
        const F below = from - wy;
        const F turn = i == 0 ? side : F(0.0f) - side;
        const F way = M::Path(from, seed) + below * turn * (0.75f - 0.2f * float(i)) +
                      (M::Noise(wy * 31.0f, seed + 11.0f + float(i)) - 0.5f) * 0.05f *
                          M::Saturate(below * 20.0f);
        const F length = M::Smooth(below, 0.0f, 0.004f) * M::Saturate(F(1.0f) - below * 5.0f);
        bolt = bolt + M::Line(wx - way, 0.0015f, 0.005f) * length * 0.6f;
    }
    const F lit = M::Saturate(flash * 1.7f) * front * is_bolt;
    const F light = glow * 0.55f + bolt * lit * 1.5f;

    const F on = Floor(M::Saturate(F(1.0f) - Abs(params[1]) * 1.0e6f)) *
                 M::Saturate(time * 1.0e6f); // {seconds, 0, ...} is ours
    const std::array<float, 3> tint{0.80f, 0.88f, 1.10f};
    std::array<F, 3> out = color;
    for (u32 i = 0; i < 3; ++i) {
        out[i] = color[i] * M::Mix(F(1.0f), clouds, on) + light * on * tint[i];
    }
    return out;
}

} // namespace Core::Godzilla::Weather::Sky
