// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cmath>

#include <imgui.h>

#include "core/godzilla/weather.h"
#include "imgui/imgui_layer.h"
#include "imgui/weather_layer.h"

namespace ImGui::WeatherOverlay {

namespace {

using Core::Godzilla::Weather::Kind;
using Core::Godzilla::Weather::View;
using Vec3 = std::array<float, 3>;

// Drops fill a box that stays before the camera and wraps around, so they stand still in the
// world while the camera moves through them.
struct Fall {
    u32 count;
    float box;      // side, in the game's units (about meters)
    Vec3 speed;     // per second
    float exposure; // seconds of its way a drop is drawn along
    float opacity;
};

constexpr Fall RainFall{2600, 130.0f, {22.0f, -150.0f, 9.0f}, 0.030f, 0.34f};
constexpr Fall StormFall{3600, 130.0f, {62.0f, -165.0f, 24.0f}, 0.034f, 0.40f};
constexpr Fall SnowFall{1700, 120.0f, {3.5f, -9.0f, 2.0f}, 0.0f, 0.85f};
constexpr Fall SnowstormFall{5200, 120.0f, {74.0f, -24.0f, 30.0f}, 0.022f, 0.80f};
constexpr float NearPlane = 3.0f;

float Random(u32 n) { // 0 to 1
    n += 0x9e3779b9u;
    n = (n ^ (n >> 16)) * 0x85ebca6bu;
    n = (n ^ (n >> 13)) * 0xc2b2ae35u;
    n ^= n >> 16;
    return float(n >> 8) / 16777216.0f;
}

float Wrap(float v, float size) { // to -size / 2 .. size / 2
    v = std::fmod(v, size);
    if (v < 0.0f) {
        v += size;
    }
    return v - size * 0.5f;
}

struct Picture {
    ImVec2 min;
    ImVec2 max;
};

struct Point {
    ImVec2 at;
    float distance;
};

// `rel` is relative to the camera's position.
bool Project(const View& view, const Picture& picture, const Vec3& rel, Point& out) {
    std::array<float, 3> v{};
    for (u32 c = 0; c < 3; ++c) {
        v[c] = rel[0] * view.view[c] + rel[1] * view.view[4 + c] + rel[2] * view.view[8 + c];
    }
    if (v[2] > -NearPlane) {
        return false;
    }
    const auto clip = [&](u32 c) {
        return v[0] * view.projection[c] + v[1] * view.projection[4 + c] +
               v[2] * view.projection[8 + c] + view.projection[12 + c];
    };
    const float w = clip(3);
    if (!(w > 0.0f)) {
        return false;
    }
    const float x = clip(0) / w * 0.5f + 0.5f;
    const float y = 0.5f - clip(1) / w * 0.5f;
    out.at = {picture.min.x + x * (picture.max.x - picture.min.x),
              picture.min.y + y * (picture.max.y - picture.min.y)};
    out.distance = -v[2];
    return x > -0.2f && x < 1.2f && y > -0.3f && y < 1.3f;
}

void DrawFall(ImDrawList& list, const View& view, const Picture& picture) {
    const bool snow = view.kind == Kind::Snow || view.kind == Kind::Snowstorm;
    const Fall& fall = view.kind == Kind::Snow        ? SnowFall
                       : view.kind == Kind::Snowstorm ? SnowstormFall
                       : view.kind == Kind::Storm     ? StormFall
                                                      : RainFall;
    const float scale = (picture.max.y - picture.min.y) / 1080.0f;
    const float light = std::clamp(view.light, 0.55f, 1.3f);
    const auto channel = [light](float v) { return int(std::min(v * light, 255.0f)); };
    const int r = channel(snow ? 238.0f : 186.0f);
    const int g = channel(snow ? 243.0f : 200.0f);
    const int b = channel(snow ? 250.0f : 216.0f);

    // The middle of the box; the camera looks along its negative z.
    const float ahead = fall.box * 0.45f;
    const Vec3 middle{-view.view[2] * ahead, -view.view[6] * ahead, -view.view[10] * ahead};

    const u32 count = u32(float(fall.count) * view.strength);
    for (u32 i = 0; i < count; ++i) {
        Vec3 rel;
        const float hurry = 0.85f + 0.3f * Random(i * 4 + 3);
        for (u32 c = 0; c < 3; ++c) {
            float at = Random(i * 4 + c) * fall.box;
            at += std::fmod(fall.speed[c] * hurry * view.seconds, fall.box);
            if (snow && c != 1) {
                const float phase = Random(i * 4 + c) * 40.0f;
                at += 1.6f * std::sin(view.seconds * (0.6f + hurry * 0.5f) + phase);
            }
            rel[c] = Wrap(at - view.eye[c] - middle[c], fall.box) + middle[c];
        }
        Point head;
        if (!Project(view, picture, rel, head)) {
            continue;
        }
        // Fades out where the box ends and right before the camera.
        const float end = fall.box * 0.9f;
        const float far_fade = std::clamp((end - head.distance) / (end * 0.4f), 0.0f, 1.0f);
        const float near_fade =
            std::clamp((head.distance - NearPlane) / (NearPlane * 3.0f), 0.0f, 1.0f);
        const float alpha = fall.opacity * far_fade * near_fade;
        if (alpha < 0.02f) {
            continue;
        }
        const ImU32 color = IM_COL32(r, g, b, int(alpha * 255.0f));
        const float radius =
            std::clamp(150.0f * (0.6f + 0.8f * Random(i * 4 + 1)) / head.distance, 1.3f, 9.0f);
        if (view.kind == Kind::Snow) {
            list.AddCircleFilled(head.at, radius * scale, color, radius > 3.0f ? 10 : 6);
            continue;
        }
        Vec3 behind = rel;
        for (u32 c = 0; c < 3; ++c) {
            behind[c] -= fall.speed[c] * hurry * fall.exposure;
        }
        Point tail;
        if (!Project(view, picture, behind, tail)) {
            continue;
        }
        const float width = snow ? radius * 1.5f : std::clamp(26.0f / head.distance, 0.9f, 2.2f);
        list.AddLine(tail.at, head.at, color, width * scale);
    }
}

class WeatherLayer final : public Layer {
public:
    void Draw() override {
        View view;
        if (!Core::Godzilla::Weather::GetView(view)) {
            return;
        }
        const ImVec2 screen = GetIO().DisplaySize;
        if (screen.x <= 0.0f || screen.y <= 0.0f || view.projection[0] == 0.0f) {
            return;
        }
        // The picture is centered in the window, in the camera's own shape.
        const float aspect =
            std::clamp(std::abs(view.projection[5] / view.projection[0]), 0.5f, 5.0f);
        ImVec2 size = screen;
        if (screen.x / screen.y > aspect) {
            size.x = screen.y * aspect;
        } else {
            size.y = screen.x / aspect;
        }
        const Picture picture{{(screen.x - size.x) * 0.5f, (screen.y - size.y) * 0.5f},
                              {(screen.x + size.x) * 0.5f, (screen.y + size.y) * 0.5f}};
        SetNextWindowPos({0.0f, 0.0f});
        SetNextWindowSize(screen);
        PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
        PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        if (Begin("##godzilla_weather", nullptr,
                  ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking |
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus)) {
            ImDrawList& list = *GetWindowDrawList();
            list.PushClipRect(picture.min, picture.max, true);
            DrawFall(list, view, picture);
            list.PopClipRect();
        }
        End();
        PopStyleVar(2);
    }

    bool ShouldKeepDrawing() override {
        return false; // only over frames the game draws
    }
};

WeatherLayer g_layer;

} // namespace

void Register() {
    Layer::AddLayer(&g_layer);
}

void Unregister() {
    Layer::RemoveLayer(&g_layer);
}

} // namespace ImGui::WeatherOverlay
