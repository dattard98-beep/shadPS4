// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <thread>

#define VK_NO_PROTOTYPES
#include <SDL3/SDL_cpuinfo.h>
#include <SDL3/SDL_filesystem.h>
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
#include "mt_graphics.h"
#include "mt_settings.h"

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

bool DlssPossible(const HardwareInfo& hw) {
#ifdef _WIN32
    if (hw.vendor_id != VendorNvidia || hw.gpu_name.find("RTX") == std::string::npos) {
        return false;
    }
    const char* base = SDL_GetBasePath();
    if (!base) {
        return false;
    }
    const std::filesystem::path directory = std::filesystem::path(base);
    std::error_code ec;
    return std::filesystem::exists(directory / "mt_dlss.dll", ec) &&
           std::filesystem::exists(directory / "nvngx_dlss.dll", ec);
#else
    (void)hw;
    return false;
#endif
}

enum class GpuTier { Low, Mid, High };

bool StrongIntegrated(const HardwareInfo& hw) {
    static constexpr const char* names[] = {"780M", "880M", "890M", "8050S", "8060S"};
    return std::any_of(std::begin(names), std::end(names), [&](const char* name) {
        return hw.gpu_name.find(name) != std::string::npos;
    });
}

GpuTier ClassifyGpu(const HardwareInfo& hw) {
    const bool little_ram = hw.ram_bytes != 0 && hw.ram_bytes < (6ull << 30);
    if (!hw.gpu_found || hw.gpu_integrated || !hw.gpu_discrete) {
        return GpuTier::Low;
    }
    if (hw.vram_bytes < (4ull << 30)) {
        return GpuTier::Low;
    }
    if (hw.vram_bytes < (8ull << 30) || little_ram) {
        return GpuTier::Mid;
    }
    return GpuTier::High;
}

const char* SharpeningName(int level) {
    static constexpr const char* names[] = {"no sharpening", "low sharpening", "medium sharpening",
                                            "high sharpening"};
    return names[std::clamp(level, 0, 3)];
}

int SharpeningStrength(int level) {
    static constexpr int strength[] = {0, 50, 75, 90};
    return strength[std::clamp(level, 0, 3)];
}

int OutputIndex(const std::string& resolution) {
    const auto [w, h] = MtGraphics::ResolutionSize(resolution);
    for (int i = 0; i < MtSettings::OutputCount; ++i) {
        if (MtSettings::OutputWidths[i] == w && MtSettings::OutputHeights[i] == h) {
            return i;
        }
    }
    return -1;
}

std::string ResolutionFor(int width, int height) {
    for (const auto& name : MtGraphics::ResolutionNames()) {
        if (MtGraphics::ResolutionSize(name) == std::pair{width, height}) {
            return name;
        }
    }
    return {};
}

void ToJson(nlohmann::json& j, const Choice& c) {
    j = {{"display_mode", c.display_mode},
         {"width", c.width},
         {"height", c.height},
         {"resolution", c.resolution},
         {"upscaler", c.upscaler},
         {"preset", c.preset},
         {"vsync", c.vsync},
         {"fps_limit", c.fps_limit},
         {"frames_ahead", c.frames_ahead},
         {"match_refresh", c.match_refresh},
         {"fsr", c.fsr},
         {"sharpening", c.sharpening},
         {"anisotropy", c.anisotropy},
         {"hdr", c.hdr},
         {"fps_counter", c.fps_counter}};
}

void FromJson(const nlohmann::json& j, Choice& c) {
    c.display_mode = j.value("display_mode", c.display_mode);
    c.width = j.value("width", c.width);
    c.height = j.value("height", c.height);
    c.resolution = j.value("resolution", c.resolution);
    c.upscaler = std::clamp(j.value("upscaler", c.upscaler), 0, MtSettings::UpscalerCount - 1);
    c.preset = std::clamp(j.value("preset", c.preset), 0, MtSettings::PresetCount - 1);
    c.vsync = j.value("vsync", c.vsync);
    c.fps_limit = j.value("fps_limit", c.fps_limit);
    c.frames_ahead = std::clamp(j.value("frames_ahead", c.frames_ahead), 0, 2);
    c.match_refresh = j.value("match_refresh", c.match_refresh);
    c.fsr = j.value("fsr", c.fsr);
    c.sharpening = std::clamp(j.value("sharpening", c.sharpening), 0, 3);
    c.anisotropy = MtGraphics::ParseAnisotropy(j.value("anisotropy", c.anisotropy));
    c.hdr = j.value("hdr", c.hdr);
    c.fps_counter = j.value("fps_counter", c.fps_counter);
}

} // namespace

HardwareInfo Detect() {
    HardwareInfo hw;
    hw.cpu_threads = static_cast<int>(std::thread::hardware_concurrency());
    DetectDisplay(hw);
    DetectGpu(hw);
    hw.ram_bytes = static_cast<u64>(std::max(0, SDL_GetSystemRAM())) << 20;
    hw.dlss_possible = DlssPossible(hw);
    const char* deck_env = std::getenv("SteamDeck");
    hw.steam_deck = IsSteamDeckGpu(hw.vendor_id, hw.device_id) ||
                    (deck_env != nullptr && std::string(deck_env) == "1");
    LOG_INFO(Loader,
             "Graphics auto: GPU '{}' ({:#x}:{:#x}, {} MiB, {}), {} MiB RAM, display {}x{} @ "
             "{:.1f} Hz, {} CPU threads{}{}",
             hw.gpu_name, hw.vendor_id, hw.device_id, hw.vram_bytes >> 20,
             hw.gpu_discrete ? "discrete" : (hw.gpu_integrated ? "integrated" : "other"),
             hw.ram_bytes >> 20, hw.display_width, hw.display_height, hw.refresh_rate,
             hw.cpu_threads, hw.steam_deck ? ", Steam Deck" : "",
             hw.dlss_possible ? ", DLSS files present" : "");
    return hw;
}

std::vector<std::string> Resolutions() {
    return MtGraphics::ResolutionNames();
}

std::string ResolutionLabel(const std::string& name) {
    const auto [w, h] = MtGraphics::ResolutionSize(name);
    std::string label = fmt::format("{}x{}", w, h);
    if (name == "native") {
        label += " (the game's own)";
    } else if (MtGraphics::WiderThan16x9(name)) {
        label += " (ultrawide)";
    } else if (w * 9 != h * 16) {
        label += w * 10 == h * 16 ? " (16:10)" : " (4:3)";
    }
    return label;
}

bool UpscalerFits(const std::string& resolution, int upscaler) {
    if (upscaler == MtSettings::UpscalerOff || upscaler == MtSettings::UpscalerTaa) {
        return true;
    }
    return OutputIndex(resolution) >= 0;
}

const char* UpscalerLabel(int upscaler) {
    static constexpr const char* names[MtSettings::UpscalerCount] = {
        "Off",        "AMD FSR 3.1", "AMD FSR 4", "AMD FSR 4.1", "TAA (anti-aliasing only)",
        "NVIDIA DLSS"};
    return names[std::clamp(upscaler, 0, MtSettings::UpscalerCount - 1)];
}

const char* PresetLabel(int preset) {
    return MtSettings::PresetName(preset);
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

    const GpuTier tier = ClassifyGpu(hw);
    const bool strong_igpu = hw.gpu_integrated && StrongIntegrated(hw);
    const int anti_aliasing =
        hw.dlss_possible ? MtSettings::UpscalerDlss : MtSettings::UpscalerFsr3;

    if (hw.steam_deck) {
        c.display_mode = "Fullscreen";
        note("Steam Deck: fullscreen on its built-in screen");
    } else {
        c.display_mode = "Fullscreen (Borderless)";
        note(fmt::format("Borderless fullscreen at your screen's {}x{}", c.width, c.height));
    }

    const int screen_h = hw.display_height;
    const bool ultrawide = hw.display_width * 9 > hw.display_height * 16 + hw.display_height / 8;
    const std::string exact = ResolutionFor(hw.display_width, hw.display_height);
    if (hw.steam_deck) {
        c.resolution = "1280x800";
        c.upscaler = MtSettings::UpscalerOff;
        note("The game draws at the Deck's 1280x800");
    } else if (ultrawide && !exact.empty()) {
        c.resolution = exact;
        c.upscaler = MtSettings::UpscalerOff;
        note(fmt::format("Ultrawide: the game's view widens to your {}x{} screen", hw.display_width,
                         hw.display_height));
    } else if (screen_h > 1200) {
        const char* target = screen_h >= 2160 ? "4K" : "1440p";
        if (tier == GpuTier::High) {
            c.resolution = target;
            c.upscaler = anti_aliasing;
            c.preset = screen_h < 2160                  ? MtSettings::Quality
                       : hw.vram_bytes >= (16ull << 30) ? MtSettings::Quality
                                                        : MtSettings::Balanced;
            note(fmt::format("{} upscales to {} ({} mode)", UpscalerLabel(c.upscaler),
                             ResolutionLabel(c.resolution), PresetLabel(c.preset)));
        } else if (tier == GpuTier::Mid) {
            c.resolution = target;
            c.upscaler = MtSettings::UpscalerFsr3;
            c.preset = screen_h < 2160 ? MtSettings::Performance : MtSettings::UltraPerformance;
            note(fmt::format("Mid-range graphics card: {} upscales to {} ({} mode)",
                             UpscalerLabel(c.upscaler), ResolutionLabel(c.resolution),
                             PresetLabel(c.preset)));
        } else {
            c.resolution = "native";
            c.upscaler = MtSettings::UpscalerFsr3;
            c.preset = strong_igpu ? MtSettings::Quality : MtSettings::Balanced;
            note(fmt::format("Light graphics hardware: {} ({} mode) draws fewer pixels, then the "
                             "1080p picture is scaled to your screen",
                             UpscalerLabel(c.upscaler), PresetLabel(c.preset)));
        }
    } else if (tier == GpuTier::Low) {
        c.resolution = screen_h < 900 ? "720p" : "native";
        c.upscaler = MtSettings::UpscalerFsr3;
        const bool very_weak = (hw.gpu_discrete && hw.vram_bytes < (2ull << 30)) ||
                               (hw.ram_bytes != 0 && hw.ram_bytes < (5ull << 30));
        c.preset = very_weak ? MtSettings::Performance
                             : (strong_igpu ? MtSettings::Quality : MtSettings::Balanced);
        note(fmt::format("Light graphics hardware: {} ({} mode) draws fewer pixels and shows "
                         "the picture at {}",
                         UpscalerLabel(c.upscaler), PresetLabel(c.preset),
                         ResolutionLabel(c.resolution)));
    } else {
        c.resolution = "native";
        c.upscaler = tier == GpuTier::High ? anti_aliasing : MtSettings::UpscalerOff;
        c.preset = MtSettings::NativeAA;
        note(c.upscaler != MtSettings::UpscalerOff
                 ? fmt::format("The game draws at 1080p with {} as anti-aliasing",
                               UpscalerLabel(c.upscaler))
                 : "The game draws at its own 1080p");
    }

    c.fsr = true;
    c.sharpening = tier == GpuTier::Low && c.upscaler == MtSettings::UpscalerOff ? 1 : 2;
    c.anisotropy = tier == GpuTier::Low ? 4 : (tier == GpuTier::Mid ? 8 : 16);
    note(fmt::format("{}x texture filtering, {}", c.anisotropy, SharpeningName(c.sharpening)));

    c.vsync = true;
    c.match_refresh = true;
    c.fps_limit = 60;
    c.frames_ahead = 1;
    note(fmt::format("VSync on, 60 FPS with even frame pacing on your {:.0f} Hz screen",
                     hw.refresh_rate));

    c.hdr = false;
    c.fps_counter = false;
    return c;
}

std::string Describe(const Choice& c) {
    std::string mode = c.display_mode == "Fullscreen (Borderless)" ? "Borderless"
                       : c.display_mode == "Fullscreen"            ? "Fullscreen"
                                                                   : "Window";
    std::string upscale =
        c.upscaler == MtSettings::UpscalerOff
            ? std::string("no upscaler")
            : fmt::format("{} {}", UpscalerLabel(c.upscaler), PresetLabel(c.preset));
    return fmt::format("{}x{} {}, game at {}, {}, {}, {}x AF{}", c.width, c.height, mode,
                       ResolutionLabel(c.resolution), upscale, c.vsync ? "VSync on" : "VSync off",
                       c.anisotropy, c.hdr ? ", HDR" : "");
}

void Apply(const Choice& c) {
    MtSettings::Load();
    auto& mt = MtSettings::Get();
    const bool fullscreen = c.display_mode != "Windowed";
    EmulatorSettings.SetFullScreen(fullscreen, true);
    EmulatorSettings.SetFullScreenMode(c.display_mode, true);
    EmulatorSettings.SetWindowWidth(c.width, true);
    EmulatorSettings.SetWindowHeight(c.height, true);
    EmulatorSettings.SetInternalScreenWidth(1920u, true);
    EmulatorSettings.SetInternalScreenHeight(1080u, true);
    EmulatorSettings.SetPresentMode(c.vsync ? "Fifo" : "Mailbox", true);
    EmulatorSettings.SetFsrEnabled(c.fsr, true);
    EmulatorSettings.SetRcasEnabled(c.fsr && c.sharpening > 0, true);
    EmulatorSettings.SetHdrAllowed(c.hdr, true);
    EmulatorSettings.SetShowFpsCounter(c.fps_counter, true);
    EmulatorSettings.SetReadbacksMode(GpuReadbacksMode::Relaxed, true);
    EmulatorSettings.SetPipelineCacheEnabled(true, true);

    const auto names = MtGraphics::ResolutionNames();
    const auto find = [&](const std::string& name) {
        const auto it = std::ranges::find(names, name);
        return it == names.end() ? 0 : int(it - names.begin());
    };
    const int upscaler =
        UpscalerFits(c.resolution, c.upscaler) ? c.upscaler : MtSettings::UpscalerOff;
    const bool temporal =
        upscaler != MtSettings::UpscalerOff && upscaler != MtSettings::UpscalerTaa;
    mt.upscaler = upscaler;
    mt.preset = upscaler == MtSettings::UpscalerTaa ? MtSettings::NativeAA : c.preset;
    mt.render_resolution = temporal ? 0 : find(c.resolution);
    mt.output_res = temporal ? OutputIndex(c.resolution) : MtSettings::OutputDefault;
    mt.vsync = c.vsync;
    mt.match_refresh = c.match_refresh;
    mt.fps_limit = c.fps_limit;
    mt.frames_queued = c.frames_ahead;
    mt.fsr1 = c.fsr;
    mt.rcas = c.sharpening > 0;
    mt.rcas_strength = SharpeningStrength(c.sharpening);
    mt.sharpen = c.sharpening > 0;
    mt.anisotropy = MtGraphics::ParseAnisotropy(c.anisotropy);
    mt.hdr = c.hdr;
    mt.show_fps = c.fps_counter;
    mt.startup_preset = mt.preset;
    mt.startup_upscaler = mt.upscaler;
    mt.startup_output_res = mt.output_res;
    mt.startup_render_resolution = mt.render_resolution;
    mt.startup_anisotropy = mt.anisotropy;
    mt.startup_hdr = mt.hdr;
    LOG_INFO(Loader, "Graphics: {}", Describe(c));
}

void ApplyOnline(const Online& online) {
    if (online.connection != Connection::Unset) {
        EmulatorSettings.SetHideIp(online.connection == Connection::HideIp, true);
    }
    if (online.open_port) {
        EmulatorSettings.SetUPnPEnabled(*online.open_port, true);
    }
    if (online.share_mods) {
        EmulatorSettings.SetModSync(*online.share_mods, true);
    }
}

bool AskConnection(const Online& online) {
    return online.connection == Connection::Unset && EmulatorSettings.IsConnectedToNetwork() &&
           EmulatorSettings.IsShadNetEnabled();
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
    if (const auto it = j.find("online"); it != j.end() && it->is_object()) {
        const auto connection = it->value("connection", std::string{});
        cfg.online.connection = connection == "direct"    ? Connection::Direct
                                : connection == "hide_ip" ? Connection::HideIp
                                                          : Connection::Unset;
        if (it->contains("open_port")) {
            cfg.online.open_port = it->value("open_port", true);
        }
        if (it->contains("share_mods")) {
            cfg.online.share_mods = it->value("share_mods", true);
        }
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
    auto& online = j["online"] = nlohmann::json::object();
    if (cfg.online.connection != Connection::Unset) {
        online["connection"] = cfg.online.connection == Connection::HideIp ? "hide_ip" : "direct";
    }
    if (cfg.online.open_port) {
        online["open_port"] = *cfg.online.open_port;
    }
    if (cfg.online.share_mods) {
        online["share_mods"] = *cfg.online.share_mods;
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
