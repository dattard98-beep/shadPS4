// SPDX-FileCopyrightText: Copyright 2026 Minus Two contributors
// SPDX-License-Identifier: GPL-2.0-or-later

// The Minus Two in-game menu is not used: settings come from the graphics screen at game start.
// What it draws over the game frame is shadPS4's own layers: the game's message dialogs, the
// friends list, notifications and the debug menu.

#include "common/logging/log.h"
#include "common/singleton.h"
#include "core/devtools/layer.h"
#include "imgui/friends_layer.h"
#include "imgui/invitation_prompt_layer.h"
#include "imgui/renderer/imgui_core.h"
#include "imgui/shadnet_notifications_layer.h"
#include "imgui/split_screen_layer.h"
#include "imgui/weather_layer.h"
#include "mt_overlay.h"

namespace MtOverlay {

void Init(const Vulkan::Instance&, vk::Format, u32) {
    ImGui::Layer::AddLayer(Common::Singleton<Core::Devtools::Layer>::Instance());
    ImGui::WeatherOverlay::Register();
    ImGui::Friends::Register();
    ImGui::ShadNetNotify::Register();
    ImGui::InvitationPrompt::Register();
    ImGui::SplitScreenPrompt::Register();
    ImGui::PatchNotice::Register();
}
bool HandleEvent(const SDL_Event&) {
    return false;
}
void UpdateTextInput(SDL_Window*) {}
void SetLoading(bool, u32, u32) {}
void SetBackgroundLoading(u32, u32) {}
void SetShaderPrefetch(u32, u32) {}
void NoteShaderCompiles(u32, u32) {}
bool Visible() {
    return true;
}
void ShowNotice(const std::string& text, int) {
    LOG_INFO(Render_Vulkan, "{}", text);
}
void CycleEngineFps() {}
void Render(vk::CommandBuffer cmdbuf, vk::ImageView view, vk::Extent2D extent, bool reusing_frame) {
    ImGui::Core::NewFrame(reusing_frame);
    ImGui::Core::Render(cmdbuf, view, extent, false);
}
bool CapturesInput() {
    return false;
}
void SetTextEntry(bool, const std::string&, const std::string&) {}
void BeginChoice(const std::string&, const std::vector<std::string>&, std::vector<MtPng::Image>,
                 int, const std::string&, MtPng::Image) {}
int PollChoice() {
    return -2;
}

} // namespace MtOverlay
