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
    u32 game_output_height = 1080;
    std::string present_mode = "Fifo";
    bool fsr = false;
    int sharpening = 2;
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

// Applied as game-specific values so the launcher's saved config is left untouched.
void Apply(const Choice& c);

std::filesystem::path ConfigPath();
BootConfig LoadConfig();
void SaveConfig(const BootConfig& cfg);
void ApplySaved(const BootConfig& cfg);

} // namespace Core::GraphicsBoot
