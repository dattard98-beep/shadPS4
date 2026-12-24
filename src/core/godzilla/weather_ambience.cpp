// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <thread>

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>

#include "common/logging/log.h"
#include "core/godzilla/weather_ambience.h"
#include "core/godzilla/weather_ambience_synth.h"
#include "core/godzilla/weather_thunder.h"

namespace Core::Godzilla::Weather::Ambience {

namespace {

std::atomic<Kind> g_kind{Kind::Clear};
std::atomic<float> g_level{0.0f};
std::atomic<s64> g_set_at{0}; // milliseconds
std::atomic<bool> g_opened{false};

s64 Now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// On SDL's audio thread.
void SDLCALL Fill(void*, SDL_AudioStream* stream, int additional, int) {
    static Synth synth;
    static const Mix* mix = &Silence;
    static float gain = 0.0f;
    float level = Now() - g_set_at.load() < 300 ? g_level.load() : 0.0f;
    switch (g_kind.load()) {
    case Kind::Rain:
        mix = &RainMix;
        break;
    case Kind::Storm:
        mix = &StormMix;
        break;
    case Kind::Snow:
        mix = &SnowMix;
        break;
    case Kind::Snowstorm:
        mix = &SnowstormMix;
        break;
    default:
        level = 0.0f; // fades out as what it was
        break;
    }
    constexpr u32 Frames = 256;
    std::array<float, Frames * 2> sound;
    for (s32 left = additional; left > 0; left -= s32(sizeof(sound))) {
        sound.fill(0.0f);
        if (level > 0.0f || !synth.IsSilent()) {
            synth.Add(sound.data(), Frames, *mix, level);
            const float to = Thunder::Gain();
            for (u32 i = 0; i < Frames; ++i) {
                gain += (to - gain) * 0.002f;
                for (u32 side = 0; side < 2; ++side) {
                    float& value = sound[i * 2 + side];
                    value = std::clamp(value * gain, -1.0f, 1.0f);
                }
            }
        }
        SDL_PutAudioStreamData(stream, sound.data(), s32(sizeof(sound)));
    }
}

void Open() {
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, s32(Thunder::SampleRate)};
    SDL_InitSubSystem(SDL_INIT_AUDIO);
    SDL_AudioStream* stream =
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Fill, nullptr);
    if (!stream || !SDL_ResumeAudioStreamDevice(stream)) {
        LOG_WARNING(Core, "Godzilla weather: no rain and wind to hear, {}", SDL_GetError());
        return;
    }
    LOG_INFO(Core, "Godzilla weather: rain and wind can be heard");
}

} // namespace

void Set(Kind kind, float level) {
    g_kind = kind;
    g_level = std::clamp(level, 0.0f, 1.0f);
    g_set_at = Now();
    if (level > 0.0f && kind != Kind::Clear && kind != Kind::Fog && !g_opened.exchange(true)) {
        std::thread{Open}.detach(); // may take a while
    }
}

} // namespace Core::Godzilla::Weather::Ambience
