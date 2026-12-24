// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// The sound of rain, wind and snow, made while it plays. It never repeats. No library functions in
// here: the PS4 patch uses the same file.

#pragma once

namespace Core::Godzilla::Weather::Ambience {

// What is heard. 0 to about 1 each, but for the drops.
struct Mix {
    float hiss;  // of many drops far away
    float body;  // the lower part of it, in heavy rain
    float drops; // single drops near by, in a second
    float wind;
    float height;  // of the wind's tone, in hertz
    float gust;    // how much the wind comes and goes
    float whistle; // of strong wind
};
constexpr Mix Silence{0.0f, 0.0f, 0.0f, 0.0f, 260.0f, 0.4f, 0.0f};
constexpr Mix RainMix{0.48f, 0.08f, 70.0f, 0.0f, 260.0f, 0.4f, 0.0f};
constexpr Mix StormMix{0.62f, 0.55f, 260.0f, 0.38f, 230.0f, 0.7f, 0.0f};
constexpr Mix SnowMix{0.0f, 0.0f, 0.0f, 0.34f, 270.0f, 0.5f, 0.02f};
constexpr Mix SnowstormMix{0.03f, 0.0f, 0.0f, 0.90f, 360.0f, 0.62f, 0.20f};

class Synth {
public:
    // Adds `frames` of it to `out`, two channels at 48000 Hz. Goes over to `to` at `level` (0 to 1)
    // in about a second.
    void Add(float* out, unsigned frames, const Mix& to, float level) {
        constexpr unsigned Slice = 32;
        while (frames) {
            const unsigned count = frames < Slice ? frames : Slice;
            Go(to, level);
            Render(out, count);
            out += count * 2;
            frames -= count;
        }
    }
    bool IsSilent() const {
        return level < 0.0005f;
    }

private:
    struct Band { // a resonance that can be moved
        float low = 0.0f;
        float band = 0.0f;
        float Step(float in, float f, float damp) {
            low += f * band;
            band += f * (in - low - damp * band);
            return band;
        }
    };
    struct Drop {
        float value = 0.0f;
        float before = 0.0f;
        float turn = 0.0f;
        float fall = 0.0f;
        float pan = 0.5f;
    };
    struct Side {
        float low1 = 0.0f, low2 = 0.0f, body1 = 0.0f, body2 = 0.0f, air = 0.0f;
        Band wind, wind2, whistle;
    };
    // Wanders slowly between 0 and 1.
    struct Drift {
        float value = 0.5f, near = 0.5f, target = 0.5f;
        unsigned left = 0;
    };

    unsigned random = 0x6d2b79f5;
    float level = 0.0f;
    Mix now = Silence;
    Drift gust, tone, side_drift, shower;
    Drop drops[12];
    unsigned next_drop = 0;
    Side sides[2];

    float Unit() {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return float(random >> 8) * (1.0f / 16777216.0f);
    }
    void Move(Drift& d, float shortest, float longest) {
        constexpr float SlicesPerSecond = 1500.0f;
        if (d.left == 0) {
            d.target = Unit();
            d.left = unsigned((shortest + (longest - shortest) * Unit()) * SlicesPerSecond) + 1;
        }
        --d.left;
        d.near += (d.target - d.near) * 0.0011f; // twice, so that it has no corners
        d.value += (d.near - d.value) * 0.0022f;
    }
    void Go(const Mix& to, float to_level) {
        // Quicker away than there.
        level += (to_level - level) * (to_level < level ? 0.0030f : 0.0012f);
        const float* from = &to.hiss;
        float* value = &now.hiss;
        for (unsigned i = 0; i < sizeof(Mix) / sizeof(float); ++i) {
            value[i] += (from[i] - value[i]) * 0.0015f;
        }
        Move(gust, 0.8f, 3.5f);
        Move(tone, 1.0f, 4.0f);
        Move(side_drift, 1.5f, 5.0f);
        Move(shower, 1.0f, 3.0f);
    }
    void Render(float* out, unsigned count) {
        constexpr float PerHertz = 2.0f * 3.14159265f / 48000.0f;
        const float strong = 1.0f - now.gust + now.gust * 2.0f * gust.value * gust.value * 1.6f;
        const float height = now.height * (0.70f + 0.75f * tone.value * 0.5f + 0.45f * gust.value);
        const float f1 = height * PerHertz;
        const float f2 = height * 2.3f * PerHertz;
        const float f3 = height * (2.4f + 0.9f * tone.value) * PerHertz;
        const float wind = now.wind * strong * level;
        const float whistle = now.whistle * strong * gust.value * level;
        const float rain = level * (0.85f + 0.30f * shower.value);
        const float hiss = now.hiss * rain * 0.105f;
        const float body = now.body * rain * 0.42f;
        if (Unit() < now.drops * float(count) / 48000.0f) {
            Drop& d = drops[next_drop++ % 12];
            const float r = Unit();
            const float x = (900.0f + 3600.0f * Unit()) * PerHertz;
            d.fall = 0.9905f + 0.0045f * Unit();
            const float x2 = x * x;
            d.turn = 2.0f * (1.0f - x2 * 0.5f + x2 * x2 * (1.0f / 24.0f)); // of a cosine
            d.value = 0.0f;
            d.before = -(0.010f + 0.075f * r * r * r) * x * level * 1.6f;
            d.pan = Unit();
        }
        for (unsigned i = 0; i < count; ++i) {
            float one[2] = {};
            for (Drop& d : drops) {
                const float v = d.fall * (d.turn * d.value - d.fall * d.before);
                d.before = d.value;
                d.value = v;
                one[0] += v * (1.0f - d.pan);
                one[1] += v * d.pan;
            }
            for (unsigned c = 0; c < 2; ++c) {
                Side& s = sides[c];
                const float white = Unit() * 2.0f - 1.0f;
                const float lean =
                    c ? 0.75f + 0.5f * side_drift.value : 1.25f - 0.5f * side_drift.value;
                // Rain: noise without its lowest and its sharpest part.
                s.low1 += (white - s.low1) * 0.52f;
                s.low2 += (s.low1 - s.low2) * 0.13f;
                float v = (s.low1 - s.low2) * hiss;
                s.body1 += (white - s.body1) * 0.095f;
                s.body2 += (s.body1 - s.body2) * 0.022f;
                v += (s.body1 - s.body2) * body;
                // Wind: noise through moving resonances.
                s.air += (white - s.air) * 0.06f;
                v += (s.wind.Step(s.air, f1, 0.55f) * 0.62f +
                      s.wind2.Step(s.air, f2, 0.9f) * 0.38f) *
                     wind * lean;
                v += s.whistle.Step(s.air, f3, 0.035f) * whistle * lean * 0.35f;
                out[i * 2 + c] += v + one[c];
            }
        }
    }
};

} // namespace Core::Godzilla::Weather::Ambience
