// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <set>
#include <SDL3/SDL.h>
#include <fmt/format.h>
#include <imgui.h>
#include <stb_image.h>

#include "common/logging/log.h"
#include "core/emulator_settings.h"
#include "core/graphics_boot.h"
#include "imgui/big_picture/imgui_impl_sdl3_big_picture.h"
#include "imgui/big_picture/imgui_impl_sdlrenderer3.h"
#include "imgui/boot_screen/boot_screen.h"
#include "imgui/imgui_std.h"
#include "imgui/renderer/font_stack.h"
#include "sdl_window.h"

namespace BootScreen {

namespace {

using namespace Core::GraphicsBoot;

struct Option {
    std::string label;
    std::string value;
};

const std::vector<Option> DisplayModes = {
    {"Borderless fullscreen", "Fullscreen (Borderless)"},
    {"Fullscreen", "Fullscreen"},
    {"Window", "Windowed"},
};

const std::vector<std::string> VsyncModes = {"On (no tearing)", "Off (lowest delay)"};
const std::vector<std::string> SharpeningLevels = {"Off", "Low", "Medium", "High"};
const std::vector<int> FpsLimits = {30, 60, 120, 0};
const std::vector<std::string> FpsLimitLabels = {"30", "60 (the game's own)", "120", "No limit"};
const std::vector<std::string> FramesAheadLabels = {"Unlimited", "1 (lowest delay)",
                                                    "2 (smoothest)"};
const std::vector<int> Anisotropies = {0, 2, 4, 8, 16};
const std::vector<std::string> AnisotropyLabels = {"Game's own", "2x", "4x", "8x", "16x"};
const std::vector<int> UpscalerOrder = {0, 1, 2, 5, 4};

SDL_Texture* LoadIcon(SDL_Renderer* renderer, const std::vector<u8>& png) {
    if (png.empty()) {
        return nullptr;
    }
    int w = 0, h = 0;
    unsigned char* pixels =
        stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &w, &h, nullptr, 4);
    if (!pixels) {
        return nullptr;
    }
    SDL_Surface* surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, pixels, w * 4);
    SDL_Texture* texture = surface ? SDL_CreateTextureFromSurface(renderer, surface) : nullptr;
    SDL_DestroySurface(surface);
    stbi_image_free(pixels);
    return texture;
}

std::vector<std::pair<u32, u32>> ScreenSizes(const Choice& current) {
    std::set<std::pair<u32, u32>, std::greater<>> sizes;
    const SDL_DisplayID display = SDL_GetPrimaryDisplay();
    int count = 0;
    if (SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display, &count)) {
        for (int i = 0; i < count; ++i) {
            const float density = modes[i]->pixel_density > 0.0f ? modes[i]->pixel_density : 1.0f;
            const u32 w = static_cast<u32>(modes[i]->w * density + 0.5f);
            const u32 h = static_cast<u32>(modes[i]->h * density + 0.5f);
            if (h >= 720) {
                sizes.insert({w, h});
            }
        }
        SDL_free(modes);
    }
    sizes.insert({current.width, current.height});
    return {sizes.begin(), sizes.end()};
}

int IndexOf(const std::vector<Option>& options, const std::string& value) {
    for (int i = 0; i < static_cast<int>(options.size()); ++i) {
        if (options[i].value == value) {
            return i;
        }
    }
    return 0;
}

void Help(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.62f, 0.66f, 0.74f, 1.0f));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

template <typename Labels>
bool Combo(const char* id, int& index, const Labels& labels) {
    bool changed = false;
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::BeginCombo(id, labels[index].c_str())) {
        for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
            if (ImGui::Selectable(labels[i].c_str(), i == index)) {
                index = i;
                changed = true;
            }
            if (i == index) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

void Row(const char* name, const char* help) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(name);
    Help(help);
    ImGui::TableNextColumn();
}

std::vector<std::string> Labels(const std::vector<Option>& options) {
    std::vector<std::string> out;
    for (const auto& o : options) {
        out.push_back(o.label);
    }
    return out;
}

void DrawManual(Choice& c, const std::vector<std::pair<u32, u32>>& sizes) {
    if (!ImGui::BeginTable("manual", 2, ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 0.55f);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.45f);

    Row("Display", "Borderless switches apps instantly; fullscreen can be a little faster.");
    int mode = IndexOf(DisplayModes, c.display_mode);
    if (Combo("##display", mode, Labels(DisplayModes))) {
        c.display_mode = DisplayModes[mode].value;
    }

    Row("Resolution", "The size of the game's window or screen.");
    std::vector<std::string> size_labels;
    int size_index = 0;
    for (int i = 0; i < static_cast<int>(sizes.size()); ++i) {
        size_labels.push_back(fmt::format("{} x {}", sizes[i].first, sizes[i].second));
        if (sizes[i].first == c.width && sizes[i].second == c.height) {
            size_index = i;
        }
    }
    if (Combo("##size", size_index, size_labels)) {
        c.width = sizes[size_index].first;
        c.height = sizes[size_index].second;
    }

    Row("Game resolution",
        "What the game draws at. Higher is sharper but needs a faster GPU. Ultrawide sizes "
        "widen the view.");
    const auto resolutions = Resolutions();
    std::vector<std::string> resolution_labels;
    int resolution_index = 0;
    for (int i = 0; i < static_cast<int>(resolutions.size()); ++i) {
        resolution_labels.push_back(ResolutionLabel(resolutions[i]));
        if (resolutions[i] == c.resolution) {
            resolution_index = i;
        }
    }
    if (Combo("##resolution", resolution_index, resolution_labels)) {
        c.resolution = resolutions[resolution_index];
    }

    Row("Upscaler",
        "Draws fewer pixels and rebuilds a sharp picture at the game resolution: faster at "
        "1440p and 4K. FSR 4 needs a recent AMD GPU, DLSS an NVIDIA RTX GPU; FSR 3.1 runs "
        "on any GPU.");
    std::vector<std::string> upscaler_labels;
    std::vector<int> upscalers;
    int upscaler_index = 0;
    for (const int u : UpscalerOrder) {
        if (!UpscalerFits(c.resolution, u)) {
            continue;
        }
        if (u == c.upscaler) {
            upscaler_index = static_cast<int>(upscalers.size());
        }
        upscalers.push_back(u);
        upscaler_labels.push_back(UpscalerLabel(u));
    }
    if (!UpscalerFits(c.resolution, c.upscaler)) {
        c.upscaler = 0;
    }
    if (Combo("##upscaler", upscaler_index, upscaler_labels)) {
        c.upscaler = upscalers[upscaler_index];
    }

    if (c.upscaler != 0 && c.upscaler != 4) {
        Row("Upscaler quality", "Quality looks best; Performance is fastest.");
        std::vector<std::string> presets;
        for (int p = 0; p < 5; ++p) {
            presets.emplace_back(PresetLabel(p));
        }
        Combo("##preset", c.preset, presets);
    }

    Row("VSync", "On keeps motion smooth without tearing. Off lowers input delay.");
    int vsync = c.vsync ? 0 : 1;
    if (Combo("##vsync", vsync, VsyncModes)) {
        c.vsync = vsync == 0;
    }

    Row("Frame rate limit", "The game is made for 60.");
    int fps = 1;
    for (int i = 0; i < static_cast<int>(FpsLimits.size()); ++i) {
        if (FpsLimits[i] == c.fps_limit) {
            fps = i;
        }
    }
    if (Combo("##fps_limit", fps, FpsLimitLabels)) {
        c.fps_limit = FpsLimits[fps];
    }

    Row("Frames ahead", "Frames the GPU may queue. Fewer lowers delay, more evens out pacing.");
    Combo("##frames_ahead", c.frames_ahead, FramesAheadLabels);

    Row("Match refresh rate",
        "On 144 Hz and similar screens, runs the screen at 120 Hz so every frame lasts the "
        "same.");
    ImGui::Checkbox("##match_refresh", &c.match_refresh);

    Row("Texture filtering", "Sharper ground and walls at an angle. Costs little.");
    int aniso = 4;
    for (int i = 0; i < static_cast<int>(Anisotropies.size()); ++i) {
        if (Anisotropies[i] == c.anisotropy) {
            aniso = i;
        }
    }
    if (Combo("##aniso", aniso, AnisotropyLabels)) {
        c.anisotropy = Anisotropies[aniso];
    }

    Row("Screen scaling (FSR 1)", "Sharper picture when your screen is bigger than the game's.");
    ImGui::Checkbox("##fsr", &c.fsr);

    Row("Sharpening", "How crisp edges look. Too high can look grainy.");
    Combo("##sharpening", c.sharpening, SharpeningLevels);

    Row("HDR", "Only for HDR screens with HDR turned on in Windows.");
    ImGui::Checkbox("##hdr", &c.hdr);

    Row("FPS counter", "Shows the frame rate in the corner.");
    ImGui::Checkbox("##fps", &c.fps_counter);

    ImGui::EndTable();
}

// Returns true if something was changed.
bool DrawOnline(Online& online, bool ask, float scale) {
    bool changed = false;
    ImGui::Spacing();
    ImGui::SeparatorText("Online");
    if (ask) {
        ImGui::TextWrapped("How should online matches connect? You are only asked once and can "
                           "change it here any time.");
    }
    if (ImGui::RadioButton("Faster: connect directly", online.connection == Connection::Direct)) {
        online.connection = Connection::Direct;
        changed = true;
    }
    ImGui::Indent(30.0f * scale);
    Help("Lowest delay. Your opponent's PC can see your IP address, as in most online games. The "
         "relay is only used when a direct connection does not work.");
    ImGui::Unindent(30.0f * scale);
    if (ImGui::RadioButton("Hide my IP: play through the relay",
                           online.connection == Connection::HideIp)) {
        online.connection = Connection::HideIp;
        changed = true;
    }
    ImGui::Indent(30.0f * scale);
    Help("Your PC never sends anything straight to opponents. This can add delay, and matches "
         "need the relay to be running. Matchmaking still knows your address, so somebody very "
         "determined could find it there.");
    if (online.connection == Connection::HideIp && EmulatorSettings.GetRelayServer().empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f),
                           "No relay is set, so online matches will not connect.");
    }
    ImGui::Unindent(30.0f * scale);

    ImGui::BeginDisabled(online.connection == Connection::HideIp);
    bool open_port = online.connection != Connection::HideIp &&
                     online.open_port.value_or(EmulatorSettings.IsUPnPEnabled());
    if (ImGui::Checkbox("Let the game open its port on my router", &open_port)) {
        online.open_port = open_port;
        changed = true;
    }
    ImGui::EndDisabled();
    ImGui::Indent(30.0f * scale);
    Help("Makes direct connections work more often. The port closes again after you quit.");
    ImGui::Unindent(30.0f * scale);

    bool share_mods = online.share_mods.value_or(EmulatorSettings.IsModSync());
    if (ImGui::Checkbox("Share modded monsters with opponents", &share_mods)) {
        online.share_mods = share_mods;
        changed = true;
    }
    ImGui::Spacing();
    return changed;
}

bool IsInput(const SDL_Event& e, float& mouse_travel) {
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        return true;
    case SDL_EVENT_MOUSE_MOTION:
        mouse_travel += std::abs(e.motion.xrel) + std::abs(e.motion.yrel);
        return mouse_travel > 12.0f;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return std::abs(e.gaxis.value) > 16000;
    default:
        return false;
    }
}

} // namespace

bool Show(const std::string& game_title, const std::vector<u8>& icon_png, bool online) {
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        LOG_ERROR(ImGui, "Boot screen: SDL init failed: {}", SDL_GetError());
        ApplySaved(LoadConfig());
        return true;
    }

    BootConfig cfg = LoadConfig();
    const HardwareInfo hw = Detect();
    std::vector<std::string> reasons;
    const Choice auto_choice = PickAuto(hw, &reasons);
    Choice manual = cfg.have_custom ? cfg.custom : auto_choice;
    const auto sizes = ScreenSizes(manual);

    SDL_Window* window = SDL_CreateWindow(fmt::format("{} - Graphics", game_title).c_str(), 1100,
                                          760, SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) {
        LOG_ERROR(ImGui, "Boot screen: no window: {}", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD);
        ApplySaved(cfg);
        return true;
    }
    Frontend::SetDefaultWindowIcon(window);
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    SDL_Texture* icon = LoadIcon(renderer, icon_png);

    IMGUI_CHECKVERSION();
    ImGuiContext* context = ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
    const float scale = std::max(1.0f, SDL_GetWindowDisplayScale(window));
    ImFontConfig font_cfg;
    font_cfg.OversampleH = 2;
    font_cfg.OversampleV = 1;
    io.FontDefault = ImGui::FontStack::AddPrimaryUiFont(
        io.Fonts, 40.0f * scale, EmulatorSettings.GetConsoleLanguage(), font_cfg, true);
    io.FontGlobalScale = 0.5f;
    const auto max_dim = SDL_GetNumberProperty(SDL_GetRendererProperties(renderer),
                                               SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 8192);
    const int atlas_max =
        static_cast<int>(std::bit_floor(static_cast<u64>(std::max<s64>(max_dim, 512))));
    io.Fonts->TexMaxWidth = atlas_max;
    io.Fonts->TexMaxHeight = atlas_max;
    ImGui::GetStyle().ScaleAllSizes(scale);
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    bool play = false;
    bool quit = false;
    // The question waits for the player; the screen does not start the game over it.
    const bool ask = online && AskConnection(cfg.online);
    bool counting = cfg.countdown_seconds > 0 && !ask;
    float mouse_travel = 0.0f;
    const auto start = std::chrono::steady_clock::now();

    while (!play && !quit) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                quit = true;
            }
            if (counting && IsInput(event, mouse_travel)) {
                counting = false;
            }
        }
        const double elapsed =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        const int remaining = static_cast<int>(std::ceil(cfg.countdown_seconds - elapsed));
        if (counting && remaining <= 0) {
            play = true;
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(28.0f * scale, 22.0f * scale));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f * scale, 7.0f * scale));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f * scale, 9.0f * scale));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 5.0f * scale);
        ImGui::Begin("boot", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        ImGui::DrawPrettyBackground();

        if (icon) {
            ImGui::Image(ImTextureID(icon), ImVec2(72.0f * scale, 72.0f * scale));
            ImGui::SameLine();
        }
        ImGui::BeginGroup();
        ImGui::SetWindowFontScale(1.45f);
        ImGui::TextUnformatted(game_title.c_str());
        ImGui::SetWindowFontScale(1.0f);
        Help(fmt::format("Your PC: {}{}, {}x{} screen at {:.0f} Hz", hw.gpu_name,
                         hw.vram_bytes
                             ? fmt::format(" ({} GB)", (hw.vram_bytes + (512ull << 20)) >> 30)
                             : std::string(),
                         hw.display_width, hw.display_height, hw.refresh_rate)
                 .c_str());
        ImGui::EndGroup();
        ImGui::Separator();

        const float footer = ImGui::GetFrameHeightWithSpacing() * 2.6f;
        ImGui::BeginChild("choices", ImVec2(0, -footer), ImGuiChildFlags_NavFlattened);
        if (ask) {
            DrawOnline(cfg.online, true, scale);
            ImGui::SeparatorText("Graphics");
        }
        if (ImGui::RadioButton("Auto (recommended)", cfg.auto_mode)) {
            cfg.auto_mode = true;
            counting = false;
        }
        if (cfg.auto_mode) {
            ImGui::Indent(30.0f * scale);
            ImGui::TextWrapped("Auto picked: %s", Describe(auto_choice).c_str());
            for (const auto& reason : reasons) {
                Help(fmt::format("- {}", reason).c_str());
            }
            ImGui::Unindent(30.0f * scale);
        }
        ImGui::Spacing();
        if (ImGui::RadioButton("Choose my own", !cfg.auto_mode)) {
            cfg.auto_mode = false;
            counting = false;
        }
        if (!cfg.auto_mode) {
            ImGui::Indent(30.0f * scale);
            DrawManual(manual, sizes);
            ImGui::Unindent(30.0f * scale);
        }
        if (online && !ask && DrawOnline(cfg.online, false, scale)) {
            counting = false;
        }
        ImGui::EndChild();

        ImGui::Separator();
        ImGui::Checkbox("Show this screen when a game starts", &cfg.show_screen);
        Help(cfg.show_screen
                 ? "You can also turn it off and on in the in-game settings (F3)."
                 : "Your choice will be used every time. Turn this back on in the in-game "
                   "settings (F3) > Graphics.");
        const float button_w = 150.0f * scale;
        if (counting) {
            ImGui::TextUnformatted(
                fmt::format("Starting in {}... press any key to change settings", remaining)
                    .c_str());
            ImGui::SameLine();
        }
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - button_w * 2 -
                             ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::Button("Quit", ImVec2(button_w, 0))) {
            quit = true;
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.85f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.55f, 0.95f, 1.0f));
        if (ImGui::Button("Play", ImVec2(button_w, 0))) {
            play = true;
        }
        if (ImGui::IsWindowAppearing()) {
            ImGui::SetItemDefaultFocus();
            ImGui::SetKeyboardFocusHere(-1);
        }
        ImGui::PopStyleColor(2);

        ImGui::End();
        ImGui::PopStyleVar(4);
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 10, 10, 14, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext(context);
    if (icon) {
        SDL_DestroyTexture(icon);
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD);

    if (!play) {
        return false;
    }
    if (!cfg.auto_mode) {
        cfg.custom = manual;
        cfg.have_custom = true;
    }
    SaveConfig(cfg);
    Apply(cfg.auto_mode ? auto_choice : manual);
    return true;
}

} // namespace BootScreen
