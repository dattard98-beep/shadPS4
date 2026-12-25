// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// How Godzilla's online matches connect: directly, or only through the relay ("Hide my IP"). Asked
// once before the game opens, then kept in graphics_boot.json of the user folder. The build with
// the graphics screen keeps it in the same place, so a player who changes builds is not asked
// again.

#pragma once

namespace Core::OnlineBoot {

enum class Connection { Unset = 0, Direct = 1, HideIp = 2 };

Connection Load();
void Save(Connection connection);

// Asks if online play is on and the player has not picked yet, and applies the choice to this run.
void AskAndApply();

} // namespace Core::OnlineBoot
