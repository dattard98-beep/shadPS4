// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/types.h"

// Godzilla: finds other players on the home network, PCs with this emulator and real PS4s with the
// crossplay patch, without any server or account. So far it finds them and says so in the VS MODE
// menu; matches come next.
//
// While that menu is open each side broadcasts a hello every second on UDP port 3667 and answers
// the hellos of others. Hello and answer, 64 bytes:
//    0  "GZLV"
//    4  u8  version of all this, 1
//    5  u8  0 = PC, 1 = PS4
//    6  u8  1 = hello, 2 = answer
//    7  u8  0
//    8  u64 number of this run of the game, to know one's own hello
//   16  char name[32], zero at the end
//   48  zeros, for later
namespace Core::Godzilla::LocalVersus {

constexpr u16 Port = 3667;
constexpr u8 Version = 1;
constexpr size_t HelloBytes = 64;

enum class Platform : u8 { PC = 0, PS4 = 1 };
enum class HelloType : u8 { Hello = 1, Answer = 2 };

struct Hello {
    u8 version = Version;
    Platform platform = Platform::PC;
    HelloType type = HelloType::Hello;
    u64 run = 0;
    std::string name;
};
std::array<u8, HelloBytes> Write(const Hello& hello);
std::optional<Hello> Read(std::span<const u8> packet);

enum class Status : u32 { Looking, FoundPC, FoundPS4, OtherVersion, NoNetwork, Count };
constexpr std::array<const char*, size_t(Status::Count)> StatusText{
    "Local Versus: looking for players", "Local Versus: found a PC", "Local Versus: found a PS4",
    "Local Versus: update one of you",   "Local Versus: no network",
};

// The VS MODE menu calls this every frame; the first call starts the search.
Status MenuOpen();

} // namespace Core::Godzilla::LocalVersus
