// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <string_view>

// Players post their logs in public, so public IPv4 addresses never reach the log. Each one is
// written as a tag such as "ip-A7F3" that stays the same for one run of the emulator and cannot be
// turned back into the address. Addresses that only mean something at home (192.168.x.x and so on)
// are kept.
namespace Common::Log {

// Dotted text of an address in network byte order. Log addresses with this, never as a number:
// VLog only recognizes dotted ones.
inline std::string IpText(std::uint32_t addr_nbo) {
    std::uint8_t b[4];
    std::memcpy(b, &addr_nbo, sizeof(b));
    char text[16];
    std::snprintf(text, sizeof(text), "%d.%d.%d.%d", b[0], b[1], b[2], b[3]);
    return text;
}

namespace IpScrub {

inline bool IsPrivate(std::uint32_t ip) {
    const std::uint32_t a = ip >> 24, b = (ip >> 16) & 0xff;
    return a == 0 || a == 10 || a == 127 || a >= 224 || (a == 192 && b == 168) ||
           (a == 172 && b >= 16 && b < 32) || (a == 169 && b == 254) || ip == 0x01010101 ||
           ip == 0x08080808; // the DNS servers our own advice names
}

inline std::string Tag(std::uint32_t ip) {
    static const std::uint64_t salt = [] {
        std::random_device rd;
        return (static_cast<std::uint64_t>(rd()) << 32) | rd();
    }();
    std::uint64_t x = salt ^ (static_cast<std::uint64_t>(ip) * 0x9E3779B97F4A7C15ull);
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    x ^= x >> 31;
    char text[8];
    std::snprintf(text, sizeof(text), "ip-%04X", static_cast<unsigned>(x & 0xffff));
    return text;
}

inline bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}

inline bool IsWord(char c) {
    return IsDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

// Length of the dotted address at the start of `text`, 0 if there is none.
inline std::size_t Parse(std::string_view text, std::uint32_t* ip) {
    std::size_t pos = 0;
    *ip = 0;
    for (int part = 0; part < 4; ++part) {
        if (part != 0) {
            if (pos >= text.size() || text[pos] != '.') {
                return 0;
            }
            ++pos;
        }
        std::uint32_t value = 0;
        const std::size_t begin = pos;
        while (pos < text.size() && IsDigit(text[pos]) && pos - begin < 4) {
            value = value * 10 + static_cast<std::uint32_t>(text[pos++] - '0');
        }
        if (pos == begin || value > 255) {
            return 0;
        }
        *ip = (*ip << 8) | value;
    }
    if (pos < text.size() && (IsWord(text[pos]) || (text[pos] == '.' && pos + 1 < text.size() &&
                                                    IsDigit(text[pos + 1])))) {
        return 0;
    }
    return pos;
}

} // namespace IpScrub

// Returns true and fills `out` if `text` had public addresses in it.
inline bool ScrubIps(std::string_view text, std::string* out) {
    using namespace IpScrub;
    if (std::ranges::count(text, '.') < 3) {
        return false;
    }
    bool changed = false;
    std::size_t copied = 0;
    for (std::size_t i = 0; i < text.size();) {
        const bool starts =
            IsDigit(text[i]) && (i == 0 || (!IsWord(text[i - 1]) && text[i - 1] != '.'));
        std::uint32_t ip = 0;
        const std::size_t length = starts ? Parse(text.substr(i), &ip) : 0;
        if (length == 0) {
            ++i;
            continue;
        }
        if (!IsPrivate(ip)) {
            if (!changed) {
                out->clear();
                changed = true;
            }
            out->append(text.substr(copied, i - copied));
            out->append(Tag(ip));
            copied = i + length;
        }
        i += length;
    }
    if (changed) {
        out->append(text.substr(copied));
    }
    return changed;
}

} // namespace Common::Log
