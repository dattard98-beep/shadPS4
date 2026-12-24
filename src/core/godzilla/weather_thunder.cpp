// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <random>
#include <thread>

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>

#include "common/logging/log.h"
#include "core/emulator_settings.h"
#include "core/godzilla/weather_thunder.h"

namespace Core::Godzilla::Weather::Thunder {

std::vector<float> Make(u32 seed, float near) {
    std::mt19937 random{seed};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    const float seconds = 5.5f + 2.0f * unit(random);
    const u32 frames = u32(seconds * SampleRate);

    // Thunder is the same crack from every part of a long bolt, one after the other.
    struct Clap {
        float start;
        float rise;
        float fall;
        float size;
        float pan;
    };
    std::vector<Clap> claps;
    const u32 count = 9 + random() % 6;
    for (u32 i = 0; i < count; ++i) {
        const float at = i == 0 ? 0.0f : std::pow(unit(random), 1.4f) * 3.2f;
        const float fade = std::exp(-at * 0.75f);
        claps.push_back({at, 0.012f + (1.0f - near) * 0.12f, 0.25f + 0.75f * unit(random),
                         (i == 0 ? 1.0f : 0.35f + 0.6f * unit(random)) * fade,
                         0.3f + 0.4f * unit(random)});
    }
    std::array<float, 14> cracks{};
    for (float& at : cracks) {
        at = std::pow(unit(random), 1.6f) * 0.45f;
    }

    std::vector<float> out(size_t(frames) * 2);
    const auto pole = [](float hertz) {
        return 1.0f - std::exp(-2.0f * 3.14159265f * hertz / float(SampleRate));
    };
    const float bright = 420.0f + near * near * 2600.0f;
    float peak = 0.0f;
    for (u32 side = 0; side < 2; ++side) {
        float brown = 0.0f;
        float low1 = 0.0f;
        float low2 = 0.0f;
        float deep = 0.0f;
        float snap = 0.0f;
        std::array<float, 2> under{};
        for (u32 i = 0; i < frames; ++i) {
            const float t = float(i) / float(SampleRate);
            const float white = unit(random) * 2.0f - 1.0f;
            brown = brown * 0.996f + white * 0.07f;
            float loud = 0.0f;
            for (const Clap& clap : claps) {
                const float since = t - clap.start;
                if (since <= 0.0f) {
                    continue;
                }
                const float pan = side == 0 ? 1.0f - clap.pan : clap.pan;
                loud += clap.size * (0.5f + pan) * std::min(since / clap.rise, 1.0f) *
                        std::exp(-since / clap.fall);
            }
            // The far end of it dulls as it goes on.
            const float cut = pole(bright * std::exp(-t * 0.9f) + 90.0f);
            low1 += (brown * 1.2f + white * 0.10f * near - low1) * cut;
            low2 += (low1 - low2) * cut;
            deep += (brown - deep) * pole(110.0f);
            float value = low2 * 2.2f + deep * 0.9f;
            for (float& low : under) { // most speakers have nothing below
                low += (value - low) * pole(55.0f);
                value -= low;
            }
            value *= loud;
            if (near > 0.45f && t < 0.7f) {
                float sharp = 0.0f;
                for (const float at : cracks) {
                    const float since = t - at;
                    if (since > 0.0f && since < 0.2f) {
                        sharp += std::exp(-since / 0.016f);
                    }
                }
                snap += (white - snap) * pole(700.0f);
                value += (white - snap) * sharp * 0.30f * (near - 0.45f);
            }
            value *= std::min((seconds - t) / 0.8f, 1.0f);
            out[size_t(i) * 2 + side] = value;
            peak = std::max(peak, std::abs(value));
        }
    }
    // Near ones are loud; soft edges in place of clipping.
    const float gain = (0.30f + 0.85f * near) / std::max(peak, 0.001f);
    for (float& value : out) {
        value = std::tanh(value * gain * 1.25f) * 0.9f;
    }
    return out;
}

namespace {
std::mutex mutex;
SDL_AudioDeviceID device = 0;
std::vector<SDL_AudioStream*> playing;
std::atomic<int> volume{100};
} // namespace

float Gain() {
    return float(EmulatorSettings.GetVolumeSlider()) * 0.01f * (float(volume.load()) * 0.01f);
}

void SetVolume(int percent) {
    std::scoped_lock lock{mutex};
    volume = std::clamp(percent, 0, 100);
    for (auto* stream : playing)
        SDL_SetAudioStreamGain(stream, Gain());
    LOG_INFO(Core, "Godzilla weather: volume {}%", volume.load());
}

void Play(u32 seed, float near, float delay) {
    std::thread{[seed, near, delay] {
        auto sound = Make(seed, near);
        const u32 silence = u32(std::max(delay, 0.0f) * SampleRate) * 2;
        sound.insert(sound.begin(), silence, 0.0f);

        std::scoped_lock lock{mutex};
        std::erase_if(playing, [](SDL_AudioStream* stream) {
            if (SDL_GetAudioStreamQueued(stream) > 0) {
                return false;
            }
            SDL_DestroyAudioStream(stream);
            return true;
        });
        const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, s32(SampleRate)};
        if (device == 0) {
            SDL_InitSubSystem(SDL_INIT_AUDIO);
            device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
            if (device == 0) {
                LOG_WARNING(Core, "Godzilla weather: no thunder, {}", SDL_GetError());
                return;
            }
        }
        SDL_AudioStream* stream = SDL_CreateAudioStream(&spec, nullptr);
        if (!stream) {
            return;
        }
        SDL_SetAudioStreamGain(stream, Gain());
        SDL_BindAudioStream(device, stream);
        SDL_PutAudioStreamData(stream, sound.data(), s32(sound.size() * sizeof(float)));
        SDL_FlushAudioStream(stream);
        playing.push_back(stream);
    }}.detach();
}

} // namespace Core::Godzilla::Weather::Thunder
