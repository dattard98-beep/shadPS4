// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Emulator side of Godzilla mod sharing (see core/godzilla/mod_sync.h).

#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "common/types.h"

namespace Libraries::Np::GodzillaMods {

// What another player told us about himself ("GZHI" on the mod-sync channel). Older builds say
// nothing.
//   u8 version (1), u8 platform (1 emulator, 4 a real PS4), u8 flags (1: understands the packets of
//   our own sceRudp), u8 heard (1: got ours)
constexpr u8 kPlatformEmulator = 1;
constexpr u8 kPlatformPs4 = 4;
constexpr u8 kFlagOpenRudp = 1;
// Shares monster files with a PS4 the way of core/godzilla/local/share.h.
constexpr u8 kFlagWholeFiles = 2;
// True when everybody else in the room said that he understands the packets of our own sceRudp.
bool EverybodySpeaksOpenRudp();

// Called from the signaling thread loop: moves packets and follows the current room.
void Tick();
// True while our ready flag should wait for downloads.
bool HoldReady();
// What to show the player while the match is held because the two players' patches differ
// (core/godzilla/patch_match.h); empty when there is nothing to show.
std::string PatchNotice();
// The match is loading (room data update after everyone is ready).
void OnMatchStart();
// Host file to read instead of the game's own, for a guest path being opened.
std::optional<std::filesystem::path> Redirect(const std::string& guest_path);
// Same, without counting it as an open (for stat).
std::optional<std::filesystem::path> PeekRedirect(const std::string& guest_path);

} // namespace Libraries::Np::GodzillaMods
