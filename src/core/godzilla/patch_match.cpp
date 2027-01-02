// SPDX-FileCopyrightText: Copyright 2027 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <map>
#include <set>

#include "core/godzilla/patch_match.h"

namespace Core::Godzilla::PatchMatch {

namespace {

constexpr std::size_t kMaxPatches = 300; // with the longest names still one message (64 KB)
constexpr std::size_t kMaxName = 100;
constexpr std::size_t kMaxTies = 16;
constexpr std::size_t kShown = 4;

bool Fits(const Tie& tie, Pick pick) {
    return pick.monster != 0 && tie.monster == pick.monster &&
           (tie.letter == '*' || tie.letter == pick.letter);
}

void Add(std::vector<std::string>& list, const std::string& name) {
    if (std::ranges::find(list, name) == list.end()) {
        list.push_back(name);
    }
}

std::string Names(const std::vector<std::string>& names) {
    std::string out;
    for (std::size_t i = 0; i < names.size() && i < kShown; ++i) {
        out += "\n    " + names[i];
    }
    if (names.size() > kShown) {
        out += "\n    and " + std::to_string(names.size() - kShown) + " more";
    }
    return out;
}

std::string_view Trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

bool Hex64(std::string_view s, std::uint64_t* out) {
    if (s.size() != 16) {
        return false;
    }
    std::uint64_t v = 0;
    for (const char c : s) {
        const int d = c >= '0' && c <= '9'   ? c - '0'
                      : c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                             : -1;
        if (d < 0) {
            return false;
        }
        v = v << 4 | static_cast<std::uint64_t>(d);
    }
    *out = v;
    return true;
}

} // namespace

Result Compare(const std::vector<Patch>& a, Pick my, const std::vector<Patch>& b, Pick their) {
    std::map<std::string, const Patch*> mine, other;
    for (const auto& p : a) {
        mine.emplace(p.name, &p);
    }
    for (const auto& p : b) {
        other.emplace(p.name, &p);
    }
    std::set<std::string> names;
    for (const auto& [name, p] : mine) {
        names.insert(name);
    }
    for (const auto& [name, p] : other) {
        names.insert(name);
    }
    Result result;
    for (const auto& name : names) {
        const auto m = mine.find(name);
        const auto o = other.find(name);
        if (m != mine.end() && o != other.end() && m->second->code == o->second->code) {
            continue;
        }
        // Whoever has it says which kaiju it belongs to. It belongs to none as soon as one
        // side that has it says so.
        bool tied = true;
        bool hit_mine = false;
        bool hit_theirs = false;
        for (const Patch* p : {m != mine.end() ? m->second : nullptr,
                               o != other.end() ? o->second : nullptr}) {
            if (!p) {
                continue;
            }
            if (p->ties.empty()) {
                tied = false;
            }
            for (const Tie& tie : p->ties) {
                hit_mine |= Fits(tie, my);
                hit_theirs |= Fits(tie, their);
            }
        }
        if (!tied) {
            Add(result.always, name);
            continue;
        }
        if (hit_mine) {
            Add(result.mine, name);
        }
        if (hit_theirs) {
            Add(result.theirs, name);
        }
    }
    return result;
}

std::string Text(const Result& result, std::string_view their_name, std::string_view monster_name,
                 std::string_view their_monster_name) {
    if (result.Fine()) {
        return {};
    }
    const std::string them = their_name.empty() ? "The other player" : std::string(their_name);
    std::string out;
    if (!result.always.empty()) {
        out = "THIS MATCH CANNOT START\n\nYou and " + them +
              " do not have the same patches. With different patches the match falls apart." +
              "\n\nDifferent:" + Names(result.always) +
              "\n\nLeave the room. In the Mod Hub, press \"Compare with a friend\" to see what to "
              "change.";
        return out;
    }
    if (!result.mine.empty()) {
        out = "PICK ANOTHER KAIJU\n\n" + them + " does not have a patch that " +
              std::string(monster_name) + " needs, or has another version of it:" +
              Names(result.mine) + "\n\nLeave the room and pick another kaiju.";
        if (!result.theirs.empty()) {
            out += "\n" + them + " has to pick another one too.";
        }
        return out;
    }
    out = "WAITING FOR " + them + "\n\n" + them + " picked " + std::string(their_monster_name) +
          ", which needs a patch that you do not have, or have in another version:" +
          Names(result.theirs) + "\n\n" + them +
          " is asked to pick another kaiju. You can leave the room too.";
    return out;
}

std::vector<std::uint8_t> Encode(const std::vector<Patch>& patches) {
    std::vector<std::uint8_t> out;
    const std::size_t count = std::min(patches.size(), kMaxPatches);
    out.push_back(static_cast<std::uint8_t>(count & 0xff));
    out.push_back(static_cast<std::uint8_t>(count >> 8));
    for (std::size_t i = 0; i < count; ++i) {
        const Patch& p = patches[i];
        for (int k = 0; k < 8; ++k) {
            out.push_back(static_cast<std::uint8_t>(p.code >> (8 * k)));
        }
        const std::size_t len = std::min(p.name.size(), kMaxName);
        out.push_back(static_cast<std::uint8_t>(len));
        out.insert(out.end(), p.name.begin(), p.name.begin() + static_cast<std::ptrdiff_t>(len));
        const std::size_t ties = std::min(p.ties.size(), kMaxTies);
        out.push_back(static_cast<std::uint8_t>(ties));
        for (std::size_t t = 0; t < ties; ++t) {
            out.push_back(p.ties[t].monster);
            out.push_back(static_cast<std::uint8_t>(p.ties[t].letter));
        }
    }
    return out;
}

bool Decode(const std::uint8_t* data, std::size_t size, std::vector<Patch>* patches) {
    patches->clear();
    std::size_t pos = 0;
    const auto need = [&](std::size_t n) { return size - pos >= n; };
    if (!need(2)) {
        return false;
    }
    const std::size_t count = data[0] | static_cast<std::size_t>(data[1]) << 8;
    pos = 2;
    if (count > kMaxPatches) {
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        Patch p;
        if (!need(9)) {
            return false;
        }
        for (int k = 0; k < 8; ++k) {
            p.code |= static_cast<std::uint64_t>(data[pos + k]) << (8 * k);
        }
        pos += 8;
        const std::size_t len = data[pos++];
        if (len == 0 || len > kMaxName || !need(len + 1)) {
            return false;
        }
        p.name.assign(reinterpret_cast<const char*>(data + pos), len);
        for (char& c : p.name) { // it is shown on the screen: plain signs only
            if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7e) {
                c = '?';
            }
        }
        pos += len;
        const std::size_t ties = data[pos++];
        if (ties > kMaxTies || !need(ties * 2)) {
            return false;
        }
        for (std::size_t t = 0; t < ties; ++t) {
            Tie tie;
            tie.monster = data[pos++];
            tie.letter = static_cast<char>(data[pos++]);
            if (tie.monster == 0 || !(tie.letter == '*' || (tie.letter >= 'a' && tie.letter <= 'z'))) {
                return false;
            }
            p.ties.push_back(tie);
        }
        patches->push_back(std::move(p));
    }
    return pos == size;
}

File Parse(std::string_view text) {
    File file;
    std::map<std::string, std::size_t> at;
    std::vector<std::pair<std::string, Tie>> ties;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string_view line = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string_view key = Trim(line.substr(0, eq));
        std::string_view value = Trim(line.substr(eq + 1));
        if (key == "check") {
            file.check = value != "off";
        } else if (key == "patch") {
            std::uint64_t code = 0;
            if (value.size() < 18 || value[16] != ' ' || !Hex64(value.substr(0, 16), &code)) {
                continue;
            }
            const std::string name{Trim(value.substr(17)).substr(0, kMaxName)};
            if (name.empty() || at.contains(name) || file.patches.size() >= kMaxPatches) {
                continue;
            }
            at[name] = file.patches.size();
            file.patches.push_back({name, code, {}});
        } else if (key == "tie") {
            const std::size_t a = value.find(' ');
            if (a == std::string_view::npos || a == 0 || a > 3) {
                continue;
            }
            int monster = 0;
            bool digits = true;
            for (const char c : value.substr(0, a)) {
                digits &= c >= '0' && c <= '9';
                monster = monster * 10 + (c - '0');
            }
            value = Trim(value.substr(a + 1));
            if (!digits || monster < 1 || monster > 255 || value.size() < 3 || value[1] != ' ') {
                continue;
            }
            const char letter = value[0];
            if (!(letter == '*' || (letter >= 'a' && letter <= 'z'))) {
                continue;
            }
            ties.emplace_back(std::string{Trim(value.substr(2)).substr(0, kMaxName)},
                              Tie{static_cast<std::uint8_t>(monster), letter});
        }
    }
    for (const auto& [name, tie] : ties) {
        if (const auto it = at.find(name); it != at.end()) {
            auto& list = file.patches[it->second].ties;
            if (list.size() < kMaxTies && std::ranges::find(list, tie) == list.end()) {
                list.push_back(tie);
            }
        }
    }
    return file;
}

bool Covers(const File& file, const std::vector<std::string>& loaded) {
    std::set<std::string> have, want;
    for (const auto& p : file.patches) {
        have.insert(p.name);
    }
    for (const auto& name : loaded) {
        want.insert(std::string{Trim(name).substr(0, kMaxName)});
    }
    return have == want;
}

} // namespace Core::Godzilla::PatchMatch
