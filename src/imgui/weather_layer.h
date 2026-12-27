// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

struct ImVec2;

// Godzilla weather: rain and snow falling, over the game's picture.
namespace ImGui::WeatherOverlay {

void Register();

// Rain and snow over the game's picture, in the window that shows it.
void DrawOver(const ImVec2& min, const ImVec2& max);

void Unregister();

} // namespace ImGui::WeatherOverlay
