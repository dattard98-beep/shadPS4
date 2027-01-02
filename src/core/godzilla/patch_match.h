// SPDX-FileCopyrightText: Copyright 2027 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Godzilla PS4 online: do both players run the same patches?
//
// A patch changes the code of the game. When one player has a patch the other has not, the two
// games stop agreeing and the match falls apart (the other player turns into an AI). So when
// two players meet in a room, each tells the other which patches it runs: a name, a code that
// says what the patch is, and the kaiju it belongs to if it belongs to one. Nothing of a patch
// itself is sent. A patch that differs and belongs to a kaiju only matters when that kaiju was
// picked: then that player is asked to pick another one. A patch that differs and belongs to no
// kaiju cannot be played around.
//
// The list comes from the Mod Hub, which knows what each patch was before it was moved to make
// room for another, which version the core mods have and which skin brought which patch:
// <user>/godzilla_online.txt
//
//     check=on
//     patch=<16 hex digits> <name>
//     tie=<monster number> <skin letter or *> <name>
//
// Without that file, or when it does not list what is really loaded, nothing is compared.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Core::Godzilla::PatchMatch {

struct Tie {
    std::uint8_t monster = 0; // chNN
    char letter = '*';        // the skin (file letter), '*' for every skin of that monster

    bool operator==(const Tie&) const = default;
};

struct Patch {
    std::string name;
    std::uint64_t code = 0;
    std::vector<Tie> ties; // empty: it belongs to no kaiju
};

struct Pick {
    std::uint8_t monster = 0;
    char letter = 'a';
};

struct Result {
    std::vector<std::string> mine;   // differ and belong to the kaiju I picked
    std::vector<std::string> theirs; // differ and belong to the kaiju the other player picked
    std::vector<std::string> always; // differ and belong to no kaiju

    bool Fine() const {
        return mine.empty() && theirs.empty() && always.empty();
    }
};

// `a` and `my` are this player's, `b` and `their` the other one's.
Result Compare(const std::vector<Patch>& a, Pick my, const std::vector<Patch>& b, Pick their);

// What the player reads. `monster_name` and `their_monster_name` are the kaiju that were picked.
std::string Text(const Result& result, std::string_view their_name, std::string_view monster_name,
                 std::string_view their_monster_name);

std::vector<std::uint8_t> Encode(const std::vector<Patch>& patches);
bool Decode(const std::uint8_t* data, std::size_t size, std::vector<Patch>* patches);

struct File {
    bool check = true;
    std::vector<Patch> patches;
};
// The text of godzilla_online.txt.
File Parse(std::string_view text);

// The file lists exactly the patches that are loaded (`loaded` are their names).
bool Covers(const File& file, const std::vector<std::string>& loaded);

} // namespace Core::Godzilla::PatchMatch
