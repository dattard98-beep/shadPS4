// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/types.h"

// Godzilla's Local Versus: online matches with other players on the home network, PCs with this
// emulator and real PS4s with the crossplay patch, without the internet, a server or an account.
//
// Every machine that has it chosen runs a small ShadNet server (local/hall.h) and says so in a
// hello, broadcast once a second on UDP port 3667 while the VS MODE menu is open or a match goes
// on. All sign in to the same one: where somebody waits in a room already, or else that of the
// machine with the smallest number. From there on everything is as it is online.
//
// Hello and answer, 64 bytes:
//    0  "GZLV"
//    4  u8  version of all this, 1
//    5  u8  0 = PC, 1 = PS4
//    6  u8  1 = hello, 2 = answer
//    7  u8  1: my server runs, 2: somebody is in one of its rooms
//    8  u64 number of this run of the game, to know one's own hello
//   16  char name[32], zero at the end
//   48  zeros, for later
namespace Core::Godzilla::LocalVersus {

constexpr u16 Port = 3667;
constexpr u8 Version = 1;
constexpr size_t HelloBytes = 64;

enum class Platform : u8 { PC = 0, PS4 = 1 };
enum HelloFlags : u8 { HallRuns = 1, HallBusy = 2 };
enum class HelloType : u8 { Hello = 1, Answer = 2 };

struct Hello {
    u8 version = Version;
    Platform platform = Platform::PC;
    HelloType type = HelloType::Hello;
    u8 flags = 0;
    u64 run = 0;
    std::string name;
};
std::array<u8, HelloBytes> Write(const Hello& hello);
std::optional<Hello> Read(std::span<const u8> packet);

enum class Status : u32 { Online, Looking, FoundPC, FoundPS4, OtherVersion, NoNetwork, Count };
constexpr std::array<const char*, size_t(Status::Count)> StatusText{
    "Play (L1): ONLINE",
    "Play (L1): LOCAL, looking for players",
    "Play (L1): LOCAL, found a PC",
    "Play (L1): LOCAL, found a PS4",
    "Play (L1): LOCAL, update one of you",
    "Play (L1): LOCAL, no network",
};

// The VS MODE menu calls this every frame; the first call loads the choice.
Status MenuOpen();
// Online or local; the choice is kept.
void Toggle();

// ---- for the sign-in, while EmulatorSettings.IsLocalVersus()
// The address of the machine whose server we use.
std::optional<std::string> Server();
// That server has a player of our name: another one next time. NameSuffix is 0 until then.
void NameTaken();
u32 NameSuffix();
// The game is on its way online: waits some seconds for the sign-in.
void WaitUntilReady();

} // namespace Core::Godzilla::LocalVersus
