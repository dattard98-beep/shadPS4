// SPDX-FileCopyrightText: Copyright 2026 Minus Two contributors
// SPDX-License-Identifier: GPL-2.0-or-later

// The Minus Two in-game menu is not used: settings come from the graphics screen at game start.

#include "common/logging/log.h"
#include "mt_overlay.h"

namespace MtOverlay {

void Init(const Vulkan::Instance&, vk::Format, u32) {}
bool HandleEvent(const SDL_Event&) {
    return false;
}
void UpdateTextInput(SDL_Window*) {}
void SetLoading(bool, u32, u32) {}
void SetBackgroundLoading(u32, u32) {}
void SetShaderPrefetch(u32, u32) {}
void NoteShaderCompiles(u32, u32) {}
bool Visible() {
    return false;
}
void ShowNotice(const std::string& text, int) {
    LOG_INFO(Render_Vulkan, "{}", text);
}
void CycleEngineFps() {}
void Render(vk::CommandBuffer, vk::ImageView, vk::Extent2D) {}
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
