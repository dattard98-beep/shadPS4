// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstdio>
#include <string>

#include <imgui.h>

#include "core/godzilla/split_screen.h"
#include "core/libraries/np/np_godzilla_mods.h"
#include "imgui/imgui_layer.h"
#include "imgui/split_screen_layer.h"

namespace ImGui::SplitScreenPrompt {

namespace {

using Core::Godzilla::SplitScreen::Prompt;

constexpr ImVec4 PlayerColor[2]{{0.45f, 0.75f, 1.00f, 1.0f}, {1.00f, 0.55f, 0.35f, 1.0f}};
constexpr ImVec4 Dim{0.70f, 0.70f, 0.72f, 1.0f};
constexpr ImGuiWindowFlags Flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize;

void Centered(const char* text, const ImVec4& color, float width) {
    SetCursorPosX(std::max(GetCursorPosX(), (width - CalcTextSize(text).x) * 0.5f));
    TextColored(color, "%s", text);
}

void DrawJoin(const Prompt& prompt) {
    const ImVec2 screen = GetIO().DisplaySize;
    const float width = std::min(screen.x * 0.6f, screen.y * 0.95f);
    SetNextWindowPos({screen.x * 0.5f, screen.y * 0.5f}, ImGuiCond_Always, {0.5f, 0.5f});
    SetNextWindowSizeConstraints({width, 0.0f}, {width, screen.y});
    SetNextWindowBgAlpha(0.88f);
    if (Begin("##split_screen_join", nullptr, Flags)) {
        const float scale = screen.y / 1080.0f;
        SetWindowFontScale(2.6f * scale);
        Centered("SPLIT SCREEN", {1.0f, 1.0f, 1.0f, 1.0f}, width);
        SetWindowFontScale(1.8f * scale);
        Spacing();
        for (int player = 0; player < 2; ++player) {
            const bool missing = player == 1 && !prompt.controller2;
            const char* text =
                player == 0 ? "PLAYER 1   -   press X to join" : "PLAYER 2   -   press X to join";
            if (missing) {
                text = "PLAYER 2   -   connect a second controller";
            } else if (prompt.joined[player]) {
                text = player == 0 ? "PLAYER 1   -   READY" : "PLAYER 2   -   READY";
            }
            Centered(text, prompt.joined[player] && !missing ? PlayerColor[player] : Dim, width);
        }
        SetWindowFontScale(1.3f * scale);
        Spacing();
        Centered("Player 1: Circle to go back", Dim, width);
    }
    End();
}

void DrawPick(const Prompt& prompt) {
    const ImVec2 screen = GetIO().DisplaySize;
    const int player = prompt.kind == Prompt::Kind::Pick && prompt.picks == 1 ? 1 : 0;
    const char* text =
        prompt.solo ? "DESTRUCTION: choose your kaiju" : "PLAYER 1: choose your kaiju";
    if (prompt.kind == Prompt::Kind::Stage) {
        text = prompt.solo ? "DESTRUCTION: choose the map" : "PLAYER 1: choose the map";
    } else if (prompt.picks == 1) {
        text = "PLAYER 2: choose your kaiju";
    }
    SetNextWindowPos({screen.x * 0.5f, screen.y * 0.03f}, ImGuiCond_Always, {0.5f, 0.0f});
    SetNextWindowBgAlpha(0.80f);
    if (Begin("##split_screen_pick", nullptr, Flags)) {
        SetWindowFontScale(1.6f * screen.y / 1080.0f);
        TextColored(PlayerColor[player], "%s", text);
    }
    End();
}

void DrawResult(const Prompt& prompt) {
    const ImVec2 screen = GetIO().DisplaySize;
    SetNextWindowPos({screen.x * 0.5f, screen.y * 0.4f}, ImGuiCond_Always, {0.5f, 0.5f});
    SetNextWindowBgAlpha(0.80f);
    if (Begin("##split_screen_result", nullptr, Flags)) {
        SetWindowFontScale(4.0f * screen.y / 1080.0f);
        if (prompt.winner == 0) {
            TextUnformatted("DRAW");
        } else {
            TextColored(PlayerColor[prompt.winner - 1], "PLAYER %u WINS!", prompt.winner);
        }
    }
    End();
}

constexpr ImVec4 White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr ImVec4 Gold{1.00f, 0.82f, 0.30f, 1.0f};
constexpr ImVec4 Red{1.00f, 0.40f, 0.35f, 1.0f};
constexpr const char* TierNames[3]{"EASY", "MEDIUM", "HARD"};

void Clock(char* text, size_t size, float seconds) {
    const int whole = std::max(0, static_cast<int>(seconds + 0.999f));
    snprintf(text, size, "%d:%02d", whole / 60, whole % 60);
}

// Destruction: how much time, before the stage list.
void DrawTier(const Prompt& prompt) {
    const ImVec2 screen = GetIO().DisplaySize;
    const float width = std::min(screen.x * 0.6f, screen.y * 0.95f);
    SetNextWindowPos({screen.x * 0.5f, screen.y * 0.5f}, ImGuiCond_Always, {0.5f, 0.5f});
    SetNextWindowSizeConstraints({width, 0.0f}, {width, screen.y});
    SetNextWindowBgAlpha(0.88f);
    if (Begin("##destruction_tier", nullptr, Flags)) {
        const float scale = screen.y / 1080.0f;
        SetWindowFontScale(2.6f * scale);
        Centered("DESTRUCTION", White, width);
        SetWindowFontScale(1.4f * scale);
        Centered("Destroy as much of the map as you can before the time is up.", Dim, width);
        Spacing();
        SetWindowFontScale(1.9f * scale);
        for (u32 tier = 0; tier < 3; ++tier) {
            char clock[16];
            Clock(clock, sizeof(clock), Core::Godzilla::SplitScreen::TierSeconds[tier]);
            char line[64];
            snprintf(line, sizeof(line), "%s %-6s   %s %s", tier == prompt.tier ? ">" : " ",
                     TierNames[tier], clock, tier == prompt.tier ? "<" : " ");
            Centered(line, tier == prompt.tier ? Gold : Dim, width);
        }
        SetWindowFontScale(1.3f * scale);
        Spacing();
        Centered("D-pad: choose     X: go on     Circle: back", Dim, width);
    }
    End();
}

// Destruction: over the list of kaiju while the opponent that is not used is picked.
void DrawStarting(const Prompt& prompt) {
    const ImVec2 screen = GetIO().DisplaySize;
    SetNextWindowPos({0.0f, 0.0f});
    SetNextWindowSize(screen);
    SetNextWindowBgAlpha(1.0f);
    PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.0f, 0.0f, 0.0f, 1.0f});
    PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    if (Begin("##destruction_starting", nullptr, Flags & ~ImGuiWindowFlags_AlwaysAutoResize)) {
        const float scale = screen.y / 1080.0f;
        char clock[16];
        Clock(clock, sizeof(clock), prompt.seconds);
        char line[64];
        snprintf(line, sizeof(line), "%s  %s", TierNames[prompt.tier % 3], clock);
        SetCursorPosY(screen.y * 0.42f);
        SetWindowFontScale(3.0f * scale);
        Centered("DESTRUCTION", White, screen.x);
        SetWindowFontScale(1.8f * scale);
        Centered(line, Gold, screen.x);
    }
    End();
    PopStyleVar(2);
    PopStyleColor();
}

// Destruction: the time left and the score, while the battle runs.
void DrawRun(const Prompt& prompt) {
    const ImVec2 screen = GetIO().DisplaySize;
    SetNextWindowPos({screen.x * 0.5f, screen.y * 0.02f}, ImGuiCond_Always, {0.5f, 0.0f});
    SetNextWindowBgAlpha(0.55f);
    if (Begin("##destruction_run", nullptr, Flags)) {
        const float scale = screen.y / 1080.0f;
        char clock[16];
        Clock(clock, sizeof(clock), prompt.seconds);
        SetWindowFontScale(3.0f * scale);
        const float width = GetWindowSize().x;
        Centered(clock, prompt.seconds <= 10.0f ? Red : White, width);
        SetWindowFontScale(1.5f * scale);
        char line[64];
        snprintf(line, sizeof(line), "%.1f%% destroyed     %u pts", prompt.percent, prompt.points);
        TextColored(Gold, "%s", line);
    }
    End();
}

// Destruction: how the run went.
void DrawScore(const Prompt& prompt) {
    const ImVec2 screen = GetIO().DisplaySize;
    const float width = std::min(screen.x * 0.6f, screen.y * 0.95f);
    SetNextWindowPos({screen.x * 0.5f, screen.y * 0.45f}, ImGuiCond_Always, {0.5f, 0.5f});
    SetNextWindowSizeConstraints({width, 0.0f}, {width, screen.y});
    SetNextWindowBgAlpha(0.88f);
    if (Begin("##destruction_score", nullptr, Flags)) {
        const float scale = screen.y / 1080.0f;
        SetWindowFontScale(3.0f * scale);
        Centered(prompt.defeated  ? "DEFEATED"
                 : prompt.cleared ? "ALL DESTROYED!"
                                  : "TIME UP",
                 prompt.defeated  ? Red
                 : prompt.cleared ? Gold
                                  : White,
                 width);
        SetWindowFontScale(1.4f * scale);
        char clock[16];
        Clock(clock, sizeof(clock), prompt.seconds);
        char line[96];
        snprintf(line, sizeof(line), "DESTRUCTION  -  %s  %s", TierNames[prompt.tier % 3], clock);
        Centered(line, Dim, width);
        Spacing();
        SetWindowFontScale(2.4f * scale);
        snprintf(line, sizeof(line), "%.1f%% destroyed", prompt.percent);
        Centered(line, Gold, width);
        snprintf(line, sizeof(line), "%u points", prompt.points);
        Centered(line, Gold, width);
        if (prompt.cleared) {
            char left[16];
            Clock(left, sizeof(left), prompt.left);
            snprintf(line, sizeof(line), "%s left", left);
            Centered(line, White, width);
        }
        SetWindowFontScale(1.6f * scale);
        Spacing();
        if (prompt.new_best) {
            Centered("NEW BEST for this map!", White, width);
        }
        if (prompt.has_best) {
            snprintf(line, sizeof(line), "%s best: %.1f%%, %u points",
                     prompt.new_best ? "Old" : "Your", prompt.best_percent, prompt.best_points);
            Centered(line, Dim, width);
        }
        SetWindowFontScale(1.3f * scale);
        Spacing();
        Centered("X: go on", Dim, width);
    }
    End();
}

class PromptLayer final : public Layer {
public:
    void Draw() override {
        if (GetIO().DisplaySize.x <= 0.0f || GetIO().DisplaySize.y <= 0.0f) {
            return; // the window is minimized; text of size 0 stops the emulator
        }
        const Prompt prompt = Core::Godzilla::SplitScreen::GetPrompt();
        if (prompt.kind == Prompt::Kind::Join) {
            DrawJoin(prompt);
        } else if (prompt.kind == Prompt::Kind::Tier) {
            DrawTier(prompt);
        } else if (prompt.kind == Prompt::Kind::Run) {
            DrawRun(prompt);
        } else if (prompt.kind == Prompt::Kind::Score) {
            DrawScore(prompt);
        } else if (prompt.kind == Prompt::Kind::Starting) {
            DrawStarting(prompt);
        } else if (prompt.kind == Prompt::Kind::Result) {
            DrawResult(prompt);
        } else if (prompt.kind != Prompt::Kind::None) {
            DrawPick(prompt);
        }
    }

    bool ShouldKeepDrawing() override {
        return Core::Godzilla::SplitScreen::GetPrompt().kind != Prompt::Kind::None;
    }
};

PromptLayer g_layer;

} // namespace

void Register() {
    Layer::AddLayer(&g_layer);
}

void Unregister() {
    Layer::RemoveLayer(&g_layer);
}

} // namespace ImGui::SplitScreenPrompt

namespace ImGui::PatchNotice {

namespace {

constexpr ImGuiWindowFlags Flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                   ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize;

class NoticeLayer final : public Layer {
public:
    void Draw() override {
        const ImVec2 screen = GetIO().DisplaySize;
        if (screen.x <= 0.0f || screen.y <= 0.0f) {
            return; // the window is minimized; text of size 0 stops the emulator
        }
        const std::string text = Libraries::Np::GodzillaMods::PatchNotice();
        if (text.empty()) {
            return;
        }
        const size_t head = text.find('\n');
        const std::string title = text.substr(0, head);
        const std::string body = head == std::string::npos ? std::string{} : text.substr(head + 1);
        const float width = std::min(screen.x * 0.7f, screen.y * 1.2f);
        const float scale = screen.y / 1080.0f;
        SetNextWindowPos({screen.x * 0.5f, screen.y * 0.5f}, ImGuiCond_Always, {0.5f, 0.5f});
        SetNextWindowSizeConstraints({width, 0.0f}, {width, screen.y});
        SetNextWindowBgAlpha(0.92f);
        if (Begin("##godzilla_patch_notice", nullptr, Flags)) {
            SetWindowFontScale(2.4f * scale);
            SetCursorPosX(std::max(GetCursorPosX(), (width - CalcTextSize(title.c_str()).x) * 0.5f));
            TextColored({1.00f, 0.55f, 0.35f, 1.0f}, "%s", title.c_str());
            SetWindowFontScale(1.5f * scale);
            PushTextWrapPos(width - 24.0f * scale);
            TextUnformatted(body.c_str());
            PopTextWrapPos();
        }
        End();
    }

    bool ShouldKeepDrawing() override {
        return !Libraries::Np::GodzillaMods::PatchNotice().empty();
    }
};

NoticeLayer g_layer;

} // namespace

void Register() {
    Layer::AddLayer(&g_layer);
}

void Unregister() {
    Layer::RemoveLayer(&g_layer);
}

} // namespace ImGui::PatchNotice
