// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "common/types.h"

namespace Core::GraphicsBoot {

struct HardwareInfo {
    std::string gpu_name = "Unknown GPU";
    u32 vendor_id = 0;
    u32 device_id = 0;
    bool gpu_found = false;
    bool gpu_discrete = false;
    bool gpu_integrated = false;
    u64 vram_bytes = 0;
    u64 ram_bytes = 0;
    bool dlss_possible = false;
    int display_width = 1920;
    int display_height = 1080;
    float refresh_rate = 60.0f;
    int cpu_threads = 0;
    bool steam_deck = false;
};

struct Choice {
    std::string display_mode = "Fullscreen (Borderless)";
    u32 width = 1920;
    u32 height = 1080;
    std::string resolution = "native";
    int upscaler = 0;
    int preset = 1;
    bool vsync = true;
    int fps_limit = 60;
    int frames_ahead = 1;
    bool match_refresh = true;
    bool fsr = true;
    int sharpening = 2;
    int anisotropy = 16;
    bool hdr = false;
    bool fps_counter = false;
};

// How online matches connect. Unset until the player picks one, then never asked again.
enum class Connection { Unset = 0, Direct = 1, HideIp = 2 };

struct Online {
    Connection connection = Connection::Unset;
    // Only set once changed on the screen; until then the emulator's own settings apply.
    std::optional<bool> open_port;
    std::optional<bool> share_mods;
};

struct BootConfig {
    bool show_screen = true;
    int countdown_seconds = 10;
    bool auto_mode = true;
    bool have_custom = false;
    Choice custom;
    Online online;
};

// Needs SDL video to be initialized.
HardwareInfo Detect();
Choice PickAuto(const HardwareInfo& hw, std::vector<std::string>* reasons = nullptr);
std::string Describe(const Choice& c);

// Render resolutions, upscalers and quality presets as the screen lists them.
std::vector<std::string> Resolutions();
std::string ResolutionLabel(const std::string& name);
bool UpscalerFits(const std::string& resolution, int upscaler);
const char* UpscalerLabel(int upscaler);
const char* PresetLabel(int preset);

// Applied as game-specific values so the launcher's saved config is left untouched.
void Apply(const Choice& c);

void ApplyOnline(const Online& online);
// True if online play is on and the player has not picked a connection yet.
bool AskConnection(const Online& online);

std::filesystem::path ConfigPath();
BootConfig LoadConfig();
void SaveConfig(const BootConfig& cfg);
void ApplySaved(const BootConfig& cfg);

} // namespace Core::GraphicsBoot
