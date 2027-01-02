// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// Godzilla split screen: the join screen and whose turn it is, over the game's menus.
namespace ImGui::SplitScreenPrompt {

void Register();
void Unregister();

} // namespace ImGui::SplitScreenPrompt

// Godzilla online: why a match does not start (the two players' patches differ).
namespace ImGui::PatchNotice {

void Register();
void Unregister();

} // namespace ImGui::PatchNotice
