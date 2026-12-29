// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

#include "common/types.h"

// Shader replacements of mods: shader/patch/<stage>_0x<hash>_<permutation>.spv
namespace Vulkan::ShaderPatch {

/// The (descriptor binding) numbers a SPIR-V module uses, sorted.
inline std::vector<u32> Bindings(std::span<const u32> spv) {
    constexpr u32 HeaderWords = 5;
    constexpr u32 OpDecorate = 71;
    constexpr u32 OpFunction = 54;
    constexpr u32 DecorationBinding = 33;
    std::vector<u32> bindings;
    for (size_t at = HeaderWords; at < spv.size();) {
        const u32 opcode = spv[at] & 0xffff;
        const u32 words = spv[at] >> 16;
        if (words == 0 || words > spv.size() - at || opcode == OpFunction) {
            break;
        }
        if (opcode == OpDecorate && words == 4 && spv[at + 2] == DecorationBinding) {
            bindings.push_back(spv[at + 3]);
        }
        at += words;
    }
    std::ranges::sort(bindings);
    const auto [first, last] = std::ranges::unique(bindings);
    bindings.erase(first, last);
    return bindings;
}

/// Whether the replacement only reads descriptors that the emulator binds for its own version.
inline bool Fits(std::span<const u32> patch, std::span<const u32> generated) {
    return std::ranges::includes(Bindings(generated), Bindings(patch));
}

/// The replacements that were in the folder at the start.
class Index {
public:
    void Scan(const std::filesystem::path& directory) {
        std::error_code error;
        for (std::filesystem::directory_iterator it{directory, error}, end; !error && it != end;
             it.increment(error)) {
            if (it->path().extension() != ".spv") {
                continue;
            }
            // "<stage>_0x<hash>_<permutation>"
            const std::string stem = it->path().stem().string();
            const size_t last = stem.rfind('_');
            if (last == std::string::npos || last + 1 == stem.size() ||
                stem.find_first_not_of("0123456789", last + 1) != std::string::npos) {
                continue;
            }
            const std::string name = stem.substr(0, last);
            const size_t hash = name.rfind("_0x");
            if (hash == std::string::npos) {
                continue;
            }
            files[name].emplace_back(std::strtoul(stem.c_str() + last + 1, nullptr, 10),
                                     it->path());
            hashes.insert(std::strtoull(name.c_str() + hash + 1, nullptr, 16));
        }
        for (auto& [name, list] : files) {
            std::ranges::sort(list);
        }
    }

    /// Whether any stage of this program has a replacement.
    [[nodiscard]] bool Contains(u64 hash) const {
        return hashes.contains(hash);
    }

    using File = std::pair<size_t, std::filesystem::path>;

    /// The files to try, best first. Permutations are numbered by first use, which can differ from
    /// the session the files were made in: with several files the others are tried as well.
    [[nodiscard]] std::vector<File> Candidates(const std::string& name, size_t permutation) const {
        const auto it = files.find(name);
        if (it == files.end()) {
            return {};
        }
        std::vector<File> list = it->second;
        if (list.size() == 1) {
            return list.front().first == permutation ? list : std::vector<File>{};
        }
        std::ranges::stable_partition(
            list, [permutation](const File& file) { return file.first == permutation; });
        return list;
    }

private:
    std::map<std::string, std::vector<File>> files; ///< "<stage>_0x<hash>" -> its files
    std::unordered_set<u64> hashes;
};

} // namespace Vulkan::ShaderPatch
