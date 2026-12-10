// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <thread>

#define VK_NO_PROTOTYPES
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_vulkan.h>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <vulkan/vulkan_core.h>

#include "common/logging/log.h"
#include "common/path_util.h"
#include "core/emulator_settings.h"
#include "core/graphics_boot.h"

namespace Core::GraphicsBoot {

namespace {

constexpr u32 VendorAmd = 0x1002;
constexpr u32 VendorNvidia = 0x10DE;

bool IsSteamDeckGpu(u32 vendor, u32 device) {
    return vendor == VendorAmd && (device == 0x163F || device == 0x1435);
}

void DetectGpu(HardwareInfo& hw) {
    if (!SDL_Vulkan_LoadLibrary(nullptr)) {
        LOG_WARNING(Loader, "Graphics auto: no Vulkan loader: {}", SDL_GetError());
        return;
    }
    const auto get_proc =
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
    const auto create_instance =
        get_proc ? reinterpret_cast<PFN_vkCreateInstance>(get_proc(nullptr, "vkCreateInstance"))
                 : nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "shadPS4 graphics auto";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    if (!create_instance || create_instance(&ci, nullptr, &instance) != VK_SUCCESS) {
        LOG_WARNING(Loader, "Graphics auto: could not create a Vulkan instance");
        SDL_Vulkan_UnloadLibrary();
        return;
    }
    const auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
        get_proc(instance, "vkEnumeratePhysicalDevices"));
    const auto get_props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
        get_proc(instance, "vkGetPhysicalDeviceProperties"));
    const auto get_mem = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
        get_proc(instance, "vkGetPhysicalDeviceMemoryProperties"));
    const auto destroy =
        reinterpret_cast<PFN_vkDestroyInstance>(get_proc(instance, "vkDestroyInstance"));

    u32 count = 0;
    std::vector<VkPhysicalDevice> devices;
    if (enumerate && get_props && get_mem && enumerate(instance, &count, nullptr) == VK_SUCCESS &&
        count > 0) {
        devices.resize(count);
        enumerate(instance, &count, devices.data());
        devices.resize(count);
    }

    const s32 wanted = EmulatorSettings.GetGpuId();
    s32 pick = -1;
    if (wanted >= 0 && wanted < static_cast<s32>(devices.size())) {
        pick = wanted;
    } else {
        for (s32 i = 0; i < static_cast<s32>(devices.size()); ++i) {
            VkPhysicalDeviceProperties p;
            get_props(devices[i], &p);
            if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
                pick = i;
                break;
            }
        }
        if (pick < 0 && !devices.empty()) {
            pick = 0;
        }
    }

    if (pick >= 0) {
        VkPhysicalDeviceProperties p;
        get_props(devices[pick], &p);
        VkPhysicalDeviceMemoryProperties mem;
        get_mem(devices[pick], &mem);
        hw.gpu_found = true;
        hw.gpu_name = p.deviceName;
        hw.vendor_id = p.vendorID;
        hw.device_id = p.deviceID;
        hw.gpu_discrete = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        hw.gpu_integrated = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
        for (u32 i = 0; i < mem.memoryHeapCount; ++i) {
            if (mem.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
                hw.vram_bytes = std::max<u64>(hw.vram_bytes, mem.memoryHeaps[i].size);
            }
        }
    }
    if (destroy) {
        destroy(instance, nullptr);
    }
    SDL_Vulkan_UnloadLibrary();
}

void DetectDisplay(HardwareInfo& hw) {
    const SDL_DisplayID display = SDL_GetPrimaryDisplay();
    const SDL_DisplayMode* mode = display ? SDL_GetDesktopDisplayMode(display) : nullptr;
    if (!mode) {
        LOG_WARNING(Loader, "Graphics auto: no display mode: {}", SDL_GetError());
        return;
    }
    const float density = mode->pixel_density > 0.0f ? mode->pixel_density : 1.0f;
    hw.display_width = static_cast<int>(mode->w * density + 0.5f);
    hw.display_height = static_cast<int>(mode->h * density + 0.5f);
    if (mode->refresh_rate > 0.0f) {
        hw.refresh_rate = mode->refresh_rate;
    }
}

const char* SharpeningName(int level) {
    static constexpr const char* names[] = {"no sharpening", "low sharpening", "medium sharpening",
                                            "high sharpening"};
    return names[std::clamp(level, 0, 3)];
}

int SharpeningAttenuation(int level) {
    static constexpr int attenuation[] = {0, 500, 250, 100};
    return attenuation[std::clamp(level, 0, 3)];
}

void ToJson(nlohmann::json& j, const Choice& c) {
    j = {{"display_mode", c.display_mode},
         {"width", c.width},
         {"height", c.height},
         {"game_output_height", c.game_output_height},
         {"present_mode", c.present_mode},
         {"fsr", c.fsr},
         {"sharpening", c.sharpening},
         {"hdr", c.hdr},
         {"fps_counter", c.fps_counter}};
}

void FromJson(const nlohmann::json& j, Choice& c) {
    c.display_mode = j.value("display_mode", c.display_mode);
    c.width = j.value("width", c.width);
    c.height = j.value("height", c.height);
    c.game_output_height = j.value("game_output_height", c.game_output_height);
    c.present_mode = j.value("present_mode", c.present_mode);
    c.fsr = j.value("fsr", c.fsr);
    c.sharpening = j.value("sharpening", c.sharpening);
    c.hdr = j.value("hdr", c.hdr);
    c.fps_counter = j.value("fps_counter", c.fps_counter);
}

} // namespace

HardwareInfo Detect() {
    HardwareInfo hw;
    hw.cpu_threads = static_cast<int>(std::thread::hardware_concurrency());
    DetectDisplay(hw);
    DetectGpu(hw);
    const char* deck_env = std::getenv("SteamDeck");
    hw.steam_deck = IsSteamDeckGpu(hw.vendor_id, hw.device_id) ||
                    (deck_env != nullptr && std::string(deck_env) == "1");
    LOG_INFO(Loader,
             "Graphics auto: GPU '{}' ({:#x}:{:#x}, {} MiB, {}), display {}x{} @ {:.1f} Hz, {} CPU "
             "threads{}",
             hw.gpu_name, hw.vendor_id, hw.device_id, hw.vram_bytes >> 20,
             hw.gpu_discrete ? "discrete" : (hw.gpu_integrated ? "integrated" : "other"),
             hw.display_width, hw.display_height, hw.refresh_rate, hw.cpu_threads,
             hw.steam_deck ? ", Steam Deck" : "");
    return hw;
}

Choice PickAuto(const HardwareInfo& hw, std::vector<std::string>* reasons) {
    auto note = [&](std::string line) {
        if (reasons) {
            reasons->push_back(std::move(line));
        }
    };
    Choice c;
    c.width = static_cast<u32>(hw.display_width);
    c.height = static_cast<u32>(hw.display_height);

    const bool weak_gpu =
        hw.steam_deck || hw.gpu_integrated || (hw.gpu_found && hw.vram_bytes < (3ull << 30));

    if (hw.steam_deck) {
        c.display_mode = "Fullscreen";
        note("Steam Deck: fullscreen on its built-in screen");
    } else {
        c.display_mode = "Fullscreen (Borderless)";
        note(fmt::format("Borderless fullscreen at your screen's {}x{}", c.width, c.height));
    }

    c.game_output_height = 1080;
    note("The game draws its full 1080p picture");

    if (c.height > 1080 && !weak_gpu) {
        c.fsr = true;
        c.sharpening = 2;
        note("FSR upscales the 1080p picture to your screen, with medium sharpening");
    } else if (c.height > 1080) {
        c.fsr = true;
        c.sharpening = 1;
        note("FSR upscales to your screen, light sharpening to save GPU time");
    } else {
        c.fsr = false;
        note("No upscaling needed at 1080p or below");
    }

    if (hw.refresh_rate <= 75.0f) {
        c.present_mode = "Fifo";
        note(fmt::format("VSync on: your screen runs at {:.0f} Hz", hw.refresh_rate));
    } else {
        c.present_mode = "Mailbox";
        note(fmt::format("VSync off without tearing: your screen runs at {:.0f} Hz",
                         hw.refresh_rate));
    }

    c.hdr = false;
    c.fps_counter = false;
    return c;
}

std::string Describe(const Choice& c) {
    std::string mode = c.display_mode == "Fullscreen (Borderless)" ? "Borderless"
                       : c.display_mode == "Fullscreen"            ? "Fullscreen"
                                                                   : "Window";
    std::string vsync = c.present_mode == "Fifo"      ? "VSync on"
                        : c.present_mode == "Mailbox" ? "VSync off (no tearing)"
                                                      : "VSync off";
    std::string upscale =
        c.fsr ? fmt::format("FSR + {}", SharpeningName(c.sharpening)) : std::string("no FSR");
    return fmt::format("{}x{} {}, game at {}p, {}, {}{}", c.width, c.height, mode,
                       c.game_output_height, upscale, vsync, c.hdr ? ", HDR" : "");
}

void Apply(const Choice& c) {
    const bool fullscreen = c.display_mode != "Windowed";
    EmulatorSettings.SetFullScreen(fullscreen, true);
    EmulatorSettings.SetFullScreenMode(c.display_mode, true);
    EmulatorSettings.SetWindowWidth(c.width, true);
    EmulatorSettings.SetWindowHeight(c.height, true);
    const bool hd = c.game_output_height >= 1080;
    EmulatorSettings.SetInternalScreenWidth(hd ? 1920u : 1280u, true);
    EmulatorSettings.SetInternalScreenHeight(hd ? 1080u : 720u, true);
    EmulatorSettings.SetPresentMode(c.present_mode, true);
    EmulatorSettings.SetFsrEnabled(c.fsr, true);
    EmulatorSettings.SetRcasEnabled(c.fsr && c.sharpening > 0, true);
    EmulatorSettings.SetRcasAttenuation(SharpeningAttenuation(c.sharpening), true);
    EmulatorSettings.SetHdrAllowed(c.hdr, true);
    EmulatorSettings.SetShowFpsCounter(c.fps_counter, true);
    LOG_INFO(Loader, "Graphics: {}", Describe(c));
}

std::filesystem::path ConfigPath() {
    return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "graphics_boot.json";
}

BootConfig LoadConfig() {
    BootConfig cfg;
    std::ifstream in(ConfigPath());
    if (!in) {
        return cfg;
    }
    const auto j = nlohmann::json::parse(in, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        LOG_WARNING(Loader, "Graphics: {} is not valid JSON, using defaults",
                    ConfigPath().string());
        return cfg;
    }
    cfg.show_screen = j.value("show_screen", cfg.show_screen);
    cfg.countdown_seconds = std::clamp(j.value("countdown_seconds", cfg.countdown_seconds), 0, 60);
    cfg.auto_mode = j.value("auto_mode", cfg.auto_mode);
    if (j.contains("custom") && j["custom"].is_object()) {
        FromJson(j["custom"], cfg.custom);
        cfg.have_custom = true;
    }
    return cfg;
}

void SaveConfig(const BootConfig& cfg) {
    nlohmann::json j = {{"show_screen", cfg.show_screen},
                        {"countdown_seconds", cfg.countdown_seconds},
                        {"auto_mode", cfg.auto_mode}};
    if (cfg.have_custom) {
        ToJson(j["custom"], cfg.custom);
    }
    std::ofstream out(ConfigPath(), std::ios::trunc);
    out << j.dump(4);
}

void ApplySaved(const BootConfig& cfg) {
    if (!cfg.auto_mode && cfg.have_custom) {
        Apply(cfg.custom);
        return;
    }
    const bool had_video = SDL_WasInit(SDL_INIT_VIDEO) != 0;
    if (!had_video && !SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        LOG_WARNING(Loader,
                    "Graphics auto: SDL video unavailable, keeping the configured settings");
        return;
    }
    Apply(PickAuto(Detect()));
    if (!had_video) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
}

} // namespace Core::GraphicsBoot
