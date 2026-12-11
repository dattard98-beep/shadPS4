// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <filesystem>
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

struct BootConfig {
    bool show_screen = true;
    int countdown_seconds = 10;
    bool auto_mode = true;
    bool have_custom = false;
    Choice custom;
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

std::filesystem::path ConfigPath();
BootConfig LoadConfig();
void SaveConfig(const BootConfig& cfg);
void ApplySaved(const BootConfig& cfg);

} // namespace Core::GraphicsBoot
