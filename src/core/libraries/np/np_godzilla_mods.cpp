// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <sstream>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "common/logging/log.h"
#include "common/memory_patcher.h"
#include "common/path_util.h"
#include "common/singleton.h"
#include "core/emulator_settings.h"
#include "core/file_sys/fs.h"
#include "core/godzilla/mod_sync.h"
#include "core/godzilla/patch_match.h"
#include "core/libraries/net/net_p2p.h"
#include "core/libraries/np/np_godzilla_mods.h"
#include "core/libraries/np/np_handler/np_handler.h"
#include "core/libraries/np/np_matching2/np_matching2_internal.h"
#include "core/libraries/np/np_matching2/np_matching2_signaling.h"

namespace Libraries::Np::GodzillaMods {

namespace ModSync = Core::Godzilla::ModSync;
using namespace Libraries::Np::NpMatching2;

namespace {

constexpr OrbisNpMatching2AttributeId kMemberBinAttr = 0x59;
constexpr size_t kMonsterByte = 0x1f;
constexpr s32 kConnActive = 2;

struct Hello {
    u32 addr = 0;
    u16 port = 0;
    std::string name;
    std::chrono::steady_clock::time_point sent{};
    u32 tries = 0;
    bool heard = false; // we got his
    bool told = false;  // he got ours
    u8 platform = 0;
    u8 flags = 0;
};
constexpr std::array<u8, 5> kHelloTag{'S', 'H', 'A', 'D', ModSync::kChannelTag};
constexpr std::array<u8, 4> kHelloMagic{'G', 'Z', 'H', 'I'};
constexpr size_t kHelloSize = 13;
constexpr u32 kHelloTries = 120; // every 250 ms
std::mutex g_hello_mutex;
u64 g_hello_room = 0;
std::map<u16, Hello> g_hellos; // by member id

void SendHello(Hello& h) {
    std::array<u8, kHelloSize> p{};
    std::ranges::copy(kHelloTag, p.begin());
    std::ranges::copy(kHelloMagic, p.begin() + 5);
    p[9] = 1;
    p[10] = kPlatformEmulator;
    p[11] = kFlagOpenRudp | (EmulatorSettings.IsModSync() ? kFlagWholeFiles : 0);
    p[12] = h.heard ? 1 : 0;
    Net::P2PModSyncSendTo(p.data(), static_cast<u32>(p.size()), h.addr, h.port);
    h.sent = std::chrono::steady_clock::now();
}

void FollowHellos(u64 room_id, const std::vector<ModSync::PeerInfo>& peers) {
    std::scoped_lock lock{g_hello_mutex};
    if (g_hello_room != room_id) {
        g_hello_room = room_id;
        g_hellos.clear();
    }
    std::erase_if(g_hellos, [&](const auto& h) {
        return std::ranges::none_of(peers, [&](const auto& p) { return p.member_id == h.first; });
    });
    const auto now = std::chrono::steady_clock::now();
    for (const auto& p : peers) {
        Hello& h = g_hellos[p.member_id];
        h.name = p.name;
        if (!p.connected) {
            continue;
        }
        h.addr = p.addr;
        h.port = p.port;
        if (!(h.heard && h.told) && h.tries < kHelloTries &&
            now - h.sent >= std::chrono::milliseconds(200)) {
            ++h.tries;
            SendHello(h);
        }
    }
}

// True: the packet was a hello.
bool OnHello(u32 addr, u16 port, const u8* data, size_t len) {
    if (len != kHelloSize || !std::equal(kHelloMagic.begin(), kHelloMagic.end(), data + 5)) {
        return false;
    }
    std::scoped_lock lock{g_hello_mutex};
    for (auto& [member_id, h] : g_hellos) {
        if (h.addr != addr || h.port != port) {
            continue;
        }
        const bool first = !h.heard;
        h.heard = true;
        h.platform = data[10];
        h.flags = data[11];
        h.told = h.told || data[12] != 0;
        if (first) {
            LOG_INFO(Lib_NpMatching2, "'{}' plays on {}", h.name,
                     h.platform == kPlatformPs4 ? "a PS4" : "an emulator");
        }
        if (data[12] == 0) {
            SendHello(h);
        }
        if (first && h.platform == kPlatformPs4) {
            if ((h.flags & kFlagWholeFiles) != 0) {
                ModSync::Instance().WholeFiles(member_id);
            } else {
                ModSync::Instance().NoMods(member_id);
            }
        }
        break;
    }
    return true;
}

std::once_flag g_init;
bool g_active = false;

std::string OnlineIdString(const Libraries::Np::OrbisNpOnlineId& id) {
    return std::string(id.data, strnlen(id.data, sizeof(id.data)));
}

std::string LanguageFileFromSettings() {
    switch (EmulatorSettings.GetConsoleLanguage()) {
    case 2:  // French
    case 22: // French (Canada)
        return "game_fr.pac";
    case 17: // Portuguese (Brazil)
        return "game_bp.pac";
    default:
        return "game_en.pac";
    }
}

void Init() {
    auto& m = ModSync::Instance();
    ModSync::Hooks hooks;
    hooks.send = [](u32 addr, u16 port, const u8* data, size_t len) {
        Net::P2PModSyncSendTo(data, static_cast<u32>(len), addr, port);
    };
    hooks.log = [](ModSync::LogLevel level, const std::string& text) {
        switch (level) {
        case ModSync::LogLevel::Info:
            LOG_INFO(Lib_NpMatching2, "{}", text);
            break;
        case ModSync::LogLevel::Warning:
            LOG_WARNING(Lib_NpMatching2, "{}", text);
            break;
        case ModSync::LogLevel::Error:
            LOG_ERROR(Lib_NpMatching2, "{}", text);
            break;
        }
    };
    m.SetHooks(std::move(hooks));
    const auto game_dir =
        Common::Singleton<Core::FileSys::MntPoints>::Instance()->GetHostPath("/app0");
    const auto cache_dir = Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "mod_cache";
    m.Configure(game_dir, cache_dir);
    m.SetLanguageFile(LanguageFileFromSettings());
    m.SetEnabled(EmulatorSettings.IsModSync());
    LOG_INFO(Lib_NpMatching2, "ModSync: {} (game folder {}, cache {})",
             EmulatorSettings.IsModSync() ? "on" : "off (mod_sync is false)", game_dir.string(),
             cache_dir.string());

    // The patches this game runs, as the Mod Hub listed them, for comparing with the other
    // player's. Without the list, or when it is not about what is really loaded, nothing is
    // compared.
    namespace PatchMatch = Core::Godzilla::PatchMatch;
    const auto list_path =
        Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "godzilla_online.txt";
    std::ifstream in{list_path, std::ios::binary};
    if (!in) {
        LOG_INFO(Lib_NpMatching2,
                 "Patch check: off, there is no godzilla_online.txt (the Mod Hub writes it)");
        return;
    }
    std::stringstream text;
    text << in.rdbuf();
    PatchMatch::File file = PatchMatch::Parse(text.str());
    const auto loaded = MemoryPatcher::XmlPatchNames();
    if (!file.check) {
        LOG_INFO(Lib_NpMatching2, "Patch check: switched off in godzilla_online.txt");
    } else if (!PatchMatch::Covers(file, loaded)) {
        LOG_WARNING(Lib_NpMatching2,
                    "Patch check: off, godzilla_online.txt lists {} patches but {} are loaded. "
                    "Open the Mod Hub once (it writes the list again), then start the game.",
                    file.patches.size(), loaded.size());
    } else {
        LOG_INFO(Lib_NpMatching2, "Patch check: on, {} patches", file.patches.size());
        m.SetPatches(std::move(file.patches), true);
    }
}

void PollRoom() {
    auto& manager = ModSync::Instance();
    auto& handler = NpHandler::GetInstance();
    for (OrbisNpMatching2ContextId ctx_id = 1; ctx_id <= ContextManager::kMaxContexts; ++ctx_id) {
        const auto ctx = handler.GetMatching2ContextManager().Get(ctx_id);
        if (!ctx || ctx->room_id == 0) {
            continue;
        }
        std::vector<ModSync::PeerInfo> peers;
        u8 my_monster = 0;
        {
            auto cache = handler.LockMatching2Cache(ctx_id);
            const auto room_it = cache->rooms.find(ctx->room_id);
            if (room_it == cache->rooms.end()) {
                continue;
            }
            for (const auto& [member_id, member] : room_it->second.members) {
                u8 monster = 0;
                if (const auto bin = member.bins.find(kMemberBinAttr);
                    bin != member.bins.end() && bin->second.data.size() > kMonsterByte) {
                    monster = bin->second.data[kMonsterByte];
                }
                if (member_id == ctx->my_member_id) {
                    my_monster = monster;
                    continue;
                }
                ModSync::PeerInfo info;
                info.member_id = member_id;
                info.name = OnlineIdString(member.np_id.handle);
                info.monster = monster;
                if (const auto peer = cache->peers.find(member_id);
                    peer != cache->peers.end() && peer->second.status == kConnActive &&
                    peer->second.addr != 0) {
                    info.connected = true;
                    info.addr = peer->second.addr;
                    info.port = peer->second.port;
                }
                peers.push_back(std::move(info));
            }
        }
        manager.SetRoom(ctx->room_id, ctx->my_member_id, my_monster, peers);
        FollowHellos(ctx->room_id, peers);
        return;
    }
    manager.ClearRoom();
    FollowHellos(0, {});
}

} // namespace

void Tick() {
    if (!OpenHostMatchingActive()) {
        return;
    }
    std::call_once(g_init, Init);
    g_active = true;
    static auto last_poll = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (now - last_poll >= std::chrono::milliseconds(200)) {
        last_poll = now;
        PollRoom();
    }
    auto& manager = ModSync::Instance();
    std::array<u8, 2048> buf;
    for (int i = 0; i < 2048; ++i) {
        u32 addr = 0;
        u16 port = 0;
        const int n =
            Net::P2PModSyncRecvFrom(buf.data(), static_cast<u32>(buf.size()), &addr, &port);
        if (n <= 0) {
            break;
        }
        if (!OnHello(addr, port, buf.data(), static_cast<size_t>(n))) {
            manager.OnPacket(addr, port, buf.data(), static_cast<size_t>(n));
        }
    }
    manager.Tick();
}

bool EverybodySpeaksOpenRudp() {
    std::scoped_lock lock{g_hello_mutex};
    return !g_hellos.empty() && std::ranges::all_of(g_hellos, [](const auto& h) {
        return h.second.heard && (h.second.flags & kFlagOpenRudp) != 0;
    });
}

bool HoldReady() {
    return g_active && ModSync::Instance().HoldReady();
}

std::string PatchNotice() {
    return g_active ? ModSync::Instance().Notice() : std::string{};
}

void OnMatchStart() {
    if (g_active) {
        ModSync::Instance().OnMatchStart();
    }
}

std::optional<std::filesystem::path> Redirect(const std::string& guest_path) {
    if (!g_active || !guest_path.starts_with("/app0/") || !guest_path.ends_with(".pac")) {
        return std::nullopt;
    }
    return ModSync::Instance().Redirect(guest_path);
}

std::optional<std::filesystem::path> PeekRedirect(const std::string& guest_path) {
    if (!g_active || !guest_path.starts_with("/app0/") || !guest_path.ends_with(".pac")) {
        return std::nullopt;
    }
    return ModSync::Instance().Redirect(guest_path, true);
}

} // namespace Libraries::Np::GodzillaMods
