// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>

#include "core/net/p2p_relay.h"

#ifndef _WIN32
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#endif

namespace Core::Net::P2P::Relay {

namespace {

using Clock = std::chrono::steady_clock;

std::function<void(LogLevel, const std::string&)>& Sink() {
    static std::function<void(LogLevel, const std::string&)> sink;
    return sink;
}

void Log(LogLevel level, const std::string& text) {
    if (Sink()) {
        Sink()(level, text);
    }
}

std::string Hex(u64 value) {
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

std::string Quoted(std::string_view name) {
    return "'" + std::string(name) + "'";
}

constexpr auto kBindInterval = std::chrono::seconds{2};
constexpr auto kAckWarnAfter = std::chrono::seconds{6};

// Direct path test: every probe carries a number, and a probe that is not answered in time counts
// as lost. A path must lose next to nothing over a whole window before a match moves to it, and a
// path that starts losing packets sends the match back to the relay, with a growing wait before
// the next try so a poor connection does not switch back and forth.
constexpr auto kProbeInterval = std::chrono::milliseconds{100};
constexpr auto kSlowProbeInterval = std::chrono::seconds{1};
constexpr auto kFastProbeTime = std::chrono::seconds{30};
constexpr auto kAnswerTimeout = std::chrono::seconds{1};
constexpr auto kDirectLostAfter = std::chrono::milliseconds{1500};
constexpr size_t kProbeWindow = 60;
constexpr size_t kSlowWindow = 8; // slow probes that must all be answered to test fast again
constexpr size_t kMaxLostToGoDirect = 1;
constexpr size_t kMinLostToLeaveDirect = 6;
constexpr auto kFirstRetry = std::chrono::seconds{30};
constexpr auto kLongestRetry = std::chrono::seconds{600};

struct Probe {
    u8 number;
    bool answered;
    Clock::time_point sent;
};

struct Path {
    Endpoint to;
    std::deque<Probe> probes;
    u8 last_number = 0;
};

struct Session {
    Endpoint peer;
    std::string name;
    bool active = false;
    bool acked = false;
    bool warned_no_ack = false;
    u8 others = 0;
    Clock::time_point registered{};
    Clock::time_point last_bind{};
    u64 relayed_out = 0;
    u64 relayed_in = 0;

    std::optional<Endpoint> seen;   // the peer's address with the port the relay sees it on
    std::optional<Endpoint> heard;  // a known address of the peer that its probes came from
    std::optional<Endpoint> direct; // the direct path in use
    bool direct_mode = false;       // was relayed, now direct again
    std::vector<Path> paths;        // direct paths under test, or the one in use
    Clock::time_point fast_since{};
    Clock::time_point retry_at{};
    Clock::duration retry_wait = kFirstRetry;
    Clock::time_point last_probe{};
    Clock::time_point last_answer{};
};

struct State {
    std::mutex mutex;
    std::string server_text;
    std::optional<Endpoint> server;
    std::map<u64, Session> sessions;
    bool hide_ip = false;
    std::set<u32> servers; // addresses that are not players, network order
};

State& Instance() {
    static State state;
    return state;
}

std::string EndpointText(const Endpoint& e) {
    if (e.Family() != AF_INET) {
        return "?";
    }
    char text[INET_ADDRSTRLEN] = "?";
    inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(&e.addr)->sin_addr, text,
              sizeof(text));
    return std::string(text) + ":" + std::to_string(e.Port());
}

std::optional<Endpoint> Resolve(const std::string& text) {
    const auto colon = text.rfind(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= text.size()) {
        return std::nullopt;
    }
    const std::string host = text.substr(0, colon);
    const int port = std::atoi(text.c_str() + colon + 1);
    if (port <= 0 || port > 0xffff) {
        return std::nullopt;
    }
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || result == nullptr) {
        return std::nullopt;
    }
    Endpoint e =
        Endpoint::FromSockaddr(result->ai_addr, static_cast<socklen_t>(result->ai_addrlen));
    freeaddrinfo(result);
    reinterpret_cast<sockaddr_in*>(&e.addr)->sin_port = htons(static_cast<u16>(port));
    return e;
}

void WriteHeader(u8* out, u8 type, u64 session) {
    std::memcpy(out, "GZRY", 4);
    out[4] = 1;
    out[5] = type;
    out[6] = 0;
    out[7] = 0;
    for (int i = 0; i < 8; ++i) {
        out[8 + i] = static_cast<u8>(session >> (8 * i));
    }
}

bool KnownAddress(const Session& s, const Endpoint& e) {
    return e == s.peer || (s.seen && e == *s.seen);
}

u32 Ipv4(const Endpoint& e) {
    return e.Family() == AF_INET ? reinterpret_cast<const sockaddr_in*>(&e.addr)->sin_addr.s_addr
                                 : 0;
}

void GoRelayed(Session& s, Clock::time_point now) {
    const bool direct_failed = s.direct_mode;
    s.active = true;
    s.direct_mode = false;
    s.direct.reset();
    s.paths.clear();
    s.last_bind = {};
    if (direct_failed) {
        s.retry_at = now + s.retry_wait;
        s.retry_wait = std::min<Clock::duration>(s.retry_wait * 2, kLongestRetry);
        s.fast_since = {}; // slow probes until the path looks good again
    } else {
        s.fast_since = now;
    }
}

struct Quality {
    size_t total = 0;
    size_t lost = 0;
};

// The last `window` probes that were answered or whose time is up.
Quality Measure(const Path& path, size_t window, Clock::time_point now) {
    Quality q;
    for (auto it = path.probes.rbegin(); it != path.probes.rend() && q.total < window; ++it) {
        if (it->answered) {
            ++q.total;
        } else if (now - it->sent >= kAnswerTimeout) {
            ++q.total;
            ++q.lost;
        }
    }
    return q;
}

void UpdatePaths(Session& s) {
    if (s.direct_mode) {
        std::erase_if(s.paths, [&](const Path& p) { return !(p.to == *s.direct); });
        return;
    }
    std::erase_if(s.paths, [&](const Path& p) { return !KnownAddress(s, p.to); });
    const auto add = [&](const Endpoint& to) {
        if (std::ranges::none_of(s.paths, [&](const Path& p) { return p.to == to; })) {
            s.paths.push_back({.to = to});
        }
    };
    add(s.peer);
    if (s.seen) {
        add(*s.seen);
    }
}

// Decides between the relay and a direct path from the probes so far.
void ChoosePath(Session& s, Clock::time_point now) {
    if (s.direct_mode) {
        const auto q = s.paths.empty() ? Quality{} : Measure(s.paths.front(), kProbeWindow, now);
        const bool silent = now - s.last_answer >= kDirectLostAfter;
        if (silent || q.lost >= kMinLostToLeaveDirect) {
            GoRelayed(s, now);
            Log(LogLevel::Info, "Relay: direct path to peer " + Quoted(s.name) +
                                    (silent ? " stopped answering"
                                            : " lost " + std::to_string(q.lost) + " of the last " +
                                                  std::to_string(q.total) + " test packets") +
                                    ", back to the relay");
        }
        return;
    }
    if (!s.active || now < s.retry_at) {
        return;
    }
    const bool fast = now - s.fast_since < kFastProbeTime;
    for (const Path& path : s.paths) {
        if (!fast) {
            const auto q = Measure(path, kSlowWindow, now);
            if (q.total >= kSlowWindow && q.lost == 0) {
                s.fast_since = now;
                s.paths.clear();
                return;
            }
            continue;
        }
        const auto q = Measure(path, kProbeWindow, now);
        if (q.total < kProbeWindow || q.lost > kMaxLostToGoDirect) {
            continue;
        }
        s.active = false;
        s.direct_mode = true;
        s.direct = path.to;
        if (!(path.to == s.peer)) {
            s.heard = path.to;
        }
        Log(LogLevel::Info, "Relay: direct path to peer " + Quoted(s.name) + " works (" +
                                EndpointText(path.to) + ", lost " + std::to_string(q.lost) +
                                " of " + std::to_string(q.total) +
                                " test packets), leaving the relay");
        return;
    }
}

u64 ReadSession(const u8* in) {
    u64 session = 0;
    for (int i = 0; i < 8; ++i) {
        session |= static_cast<u64>(in[8 + i]) << (8 * i);
    }
    return session;
}

} // namespace

void SetLogSink(std::function<void(LogLevel, const std::string&)> sink) {
    Sink() = std::move(sink);
}

void SetServer(const std::string& server) {
    auto& state = Instance();
    {
        std::scoped_lock lock{state.mutex};
        if (server == state.server_text) {
            return;
        }
        state.server_text = server;
        state.server.reset();
    }
    if (server.empty()) {
        Log(LogLevel::Info, "Relay: off (relay_server is empty)");
        return;
    }
    const auto resolved = Resolve(server);
    std::scoped_lock lock{state.mutex};
    if (state.server_text != server) {
        return;
    }
    state.server = resolved;
    if (resolved) {
        Log(LogLevel::Info,
            "Relay: using relay server " + server + " (" + EndpointText(*resolved) + ")");
        // 146.112.61.104-110 are Cisco OpenDNS / Umbrella "blocked site" pages: this PC's DNS
        // filter hid the relay's real address, so relayed matches cannot work.
        if (resolved->Family() == AF_INET) {
            const u32 ip =
                ntohl(reinterpret_cast<const sockaddr_in*>(&resolved->addr)->sin_addr.s_addr);
            if ((ip & 0xFFFFFFF8u) == 0x92703D68u) { // 146.112.61.104/29
                Log(LogLevel::Error,
                    "Relay: this PC's DNS filter (OpenDNS) blocks the relay's address, so the "
                    "relay will not work. Change the PC's or router's DNS to 1.1.1.1 or 8.8.8.8, "
                    "or set relay_server to the relay's IP address instead of its name.");
            }
        }
    } else {
        Log(LogLevel::Error,
            "Relay: cannot resolve relay_server '" + server + "' (expected host:port)");
    }
}

void SetHideIp(bool hide) {
    auto& state = Instance();
    {
        std::scoped_lock lock{state.mutex};
        if (state.hide_ip == hide) {
            return;
        }
        state.hide_ip = hide;
    }
    if (hide) {
        Log(LogLevel::Info, "Relay: Hide my IP is on, matches only go through the relay");
    }
}

void AddServer(const Endpoint& server) {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    state.servers.insert(Ipv4(server));
}

bool Blocked(const Endpoint& to) {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    return state.hide_ip && !state.servers.contains(Ipv4(to));
}

bool Configured() {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    return state.server.has_value();
}

u64 SessionFor(std::string_view online_id_a, std::string_view online_id_b) {
    const auto& lo = online_id_a < online_id_b ? online_id_a : online_id_b;
    const auto& hi = online_id_a < online_id_b ? online_id_b : online_id_a;
    u64 hash = 0xcbf29ce484222325ull; // FNV-1a
    const auto mix = [&hash](std::string_view text) {
        for (const char c : text) {
            hash ^= static_cast<u8>(c);
            hash *= 0x100000001b3ull;
        }
    };
    mix("gzrelay1|");
    mix(lo);
    mix("|");
    mix(hi);
    return hash;
}

void RegisterPeer(u64 session, const Endpoint& peer, std::string_view peer_name) {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    if (!state.server) {
        return;
    }
    auto [it, inserted] = state.sessions.try_emplace(session);
    auto& s = it->second;
    if (inserted) {
        s.name = std::string(peer_name);
        s.registered = Clock::now();
        Log(LogLevel::Info,
            "Relay: standing by for peer " + Quoted(s.name) + " (session " + Hex(session) + ")");
    }
    if (!s.active || state.hide_ip) {
        s.peer = peer;
    }
    if (state.hide_ip && !s.active) {
        GoRelayed(s, Clock::now()); // never try the direct path
    }
}

void Activate(u64 session, std::string_view reason) {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    const auto it = state.sessions.find(session);
    if (!state.server || it == state.sessions.end() || it->second.active ||
        it->second.direct_mode) {
        return;
    }
    GoRelayed(it->second, Clock::now());
    Log(LogLevel::Info, "Relay: switching peer " + Quoted(it->second.name) + " (" +
                            EndpointText(it->second.peer) +
                            ") to the relay: " + std::string(reason));
}

bool IsActive(u64 session) {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    const auto it = state.sessions.find(session);
    return it != state.sessions.end() && it->second.active;
}

bool InUse(u64 session) {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    const auto it = state.sessions.find(session);
    return it != state.sessions.end() && (it->second.active || it->second.direct_mode);
}

void Forget(u64 session) {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    const auto it = state.sessions.find(session);
    if (it == state.sessions.end()) {
        return;
    }
    if (it->second.active || it->second.direct_mode) {
        Log(LogLevel::Info, "Relay: done with peer " + Quoted(it->second.name) + " (relayed " +
                                std::to_string(it->second.relayed_out) + " packets out, " +
                                std::to_string(it->second.relayed_in) + " in)");
    }
    state.sessions.erase(it);
}

std::optional<Endpoint> Route(const Endpoint& to, std::span<const u8> packet,
                              std::vector<u8>* wrapped) {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    if (!state.server) {
        return std::nullopt;
    }
    for (auto& [session, s] : state.sessions) {
        if (!(s.peer == to)) {
            continue;
        }
        if (s.direct_mode) {
            if (*s.direct == s.peer) {
                return std::nullopt;
            }
            wrapped->assign(packet.begin(), packet.end());
            return s.direct;
        }
        if (!s.active) {
            continue;
        }
        wrapped->resize(kHeaderSize + packet.size());
        WriteHeader(wrapped->data(), kTypeData, session);
        std::memcpy(wrapped->data() + kHeaderSize, packet.data(), packet.size());
        ++s.relayed_out;
        return state.server;
    }
    return std::nullopt;
}

namespace {

Inbound HandleDirect(State& state, std::span<const u8> packet, const Endpoint& from,
                     std::vector<u8>* payload, Endpoint* peer) {
    const bool ours = packet.size() >= kHeaderSize && std::memcmp(packet.data(), "GZRY", 4) == 0 &&
                      packet[4] == 1;
    if (!ours) {
        for (auto& [_, s] : state.sessions) {
            const bool alias =
                (s.direct_mode && *s.direct == from) || (s.heard && *s.heard == from);
            if (alias && !(from == s.peer)) {
                payload->assign(packet.begin(), packet.end());
                *peer = s.peer;
                return Inbound::Data;
            }
        }
        return Inbound::NotRelay;
    }
    const auto it = state.sessions.find(ReadSession(packet.data()));
    if (it == state.sessions.end()) {
        return Inbound::Consumed;
    }
    auto& s = it->second;
    const auto now = Clock::now();
    switch (packet[5]) {
    case kTypeProbe: {
        const bool known = KnownAddress(s, from);
        if (known && !(from == s.peer)) {
            s.heard = from;
        }
        payload->resize(kHeaderSize);
        WriteHeader(payload->data(), kTypeProbeAnswer, it->first);
        (*payload)[6] = known ? 1 : 0;
        (*payload)[7] = packet[7]; // the probe's number
        return Inbound::Reply;
    }
    case kTypeProbeAnswer:
        if (packet[6] != 1 || !(s.active || s.direct_mode)) {
            return Inbound::Consumed;
        }
        for (Path& path : s.paths) {
            if (!(path.to == from)) {
                continue;
            }
            for (auto probe = path.probes.rbegin(); probe != path.probes.rend(); ++probe) {
                if (probe->number == packet[7]) {
                    if (!probe->answered && now - probe->sent < kAnswerTimeout) {
                        probe->answered = true;
                        s.last_answer = now;
                    }
                    break;
                }
            }
        }
        return Inbound::Consumed;
    default:
        return Inbound::Consumed;
    }
}

} // namespace

Inbound HandleInbound(std::span<const u8> packet, const Endpoint& from, std::vector<u8>* payload,
                      Endpoint* peer) {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    if (state.hide_ip && !(state.server && from == *state.server)) {
        // Players only reach us through the relay; an answer would show them our address.
        return state.servers.contains(Ipv4(from)) ? Inbound::NotRelay : Inbound::Consumed;
    }
    if (!state.server) {
        return Inbound::NotRelay;
    }
    if (!(from == *state.server)) {
        return HandleDirect(state, packet, from, payload, peer);
    }
    if (packet.size() < kHeaderSize || std::memcmp(packet.data(), "GZRY", 4) != 0 ||
        packet[4] != 1) {
        return Inbound::NotRelay;
    }
    const u64 session = ReadSession(packet.data());
    const auto it = state.sessions.find(session);
    if (it == state.sessions.end()) {
        return Inbound::Consumed; // a session we already finished
    }
    auto& s = it->second;
    const auto now = Clock::now();
    switch (packet[5]) {
    case kTypeBindAck:
        if (!s.acked || s.others != packet[6]) {
            Log(LogLevel::Info, "Relay: server reached for peer " + Quoted(s.name) + " (" +
                                    std::to_string(packet[6]) + " other player" +
                                    (packet[6] == 1 ? "" : "s") + " there)");
        }
        s.acked = true;
        s.others = packet[6];
        if (packet[6] > 0 && packet.size() >= kHeaderSize + 6 && s.peer.Family() == AF_INET) {
            // Only the port is used: the address comes from matchmaking, not from the relay.
            Endpoint seen = s.peer;
            std::memcpy(&reinterpret_cast<sockaddr_in*>(&seen.addr)->sin_port,
                        packet.data() + kHeaderSize + 4, 2);
            if (!s.seen || !(*s.seen == seen)) {
                s.seen = seen;
                Log(LogLevel::Info, "Relay: the relay sees peer " + Quoted(s.name) + " on port " +
                                        std::to_string(seen.Port()));
            }
        }
        return Inbound::Consumed;
    case kTypeData:
        if (!s.active) {
            if (s.direct_mode && now - s.last_answer < kDirectLostAfter) {
                // The other side has not left the relay yet; take its packets either way.
            } else {
                // The other side switched to the relay; follow it so replies take the same path.
                GoRelayed(s, now);
                Log(LogLevel::Info, "Relay: peer " + Quoted(s.name) +
                                        " is talking through the relay; switching too");
            }
        }
        ++s.relayed_in;
        payload->assign(packet.begin() + kHeaderSize, packet.end());
        *peer = s.peer;
        return Inbound::Data;
    default:
        return Inbound::Consumed;
    }
}

std::vector<ControlPacket> DueControlPackets() {
    auto& state = Instance();
    std::scoped_lock lock{state.mutex};
    std::vector<ControlPacket> out;
    if (!state.server) {
        return out;
    }
    const auto now = Clock::now();
    for (auto& [session, s] : state.sessions) {
        if (!s.acked && !s.warned_no_ack && now - s.registered >= kAckWarnAfter) {
            s.warned_no_ack = true;
            Log(LogLevel::Warning, "Relay: no answer from relay server " + state.server_text +
                                       " yet. Is it running, and is UDP port " +
                                       std::to_string(state.server->Port()) + " open on it?");
        }
        if (!state.hide_ip && (s.active || s.direct_mode)) {
            UpdatePaths(s);
            ChoosePath(s, now);
            const bool fast = s.direct_mode || now - s.fast_since < kFastProbeTime;
            if (now - s.last_probe >=
                (fast ? Clock::duration{kProbeInterval} : Clock::duration{kSlowProbeInterval})) {
                s.last_probe = now;
                for (Path& path : s.paths) {
                    if (++path.last_number == 0) {
                        path.last_number = 1; // 0 is what builds without numbers answer
                    }
                    path.probes.push_back(
                        {.number = path.last_number, .answered = false, .sent = now});
                    if (path.probes.size() > kProbeWindow * 2) {
                        path.probes.pop_front();
                    }
                    ControlPacket p{path.to, std::vector<u8>(kHeaderSize)};
                    WriteHeader(p.data.data(), kTypeProbe, session);
                    p.data[7] = path.last_number;
                    out.push_back(std::move(p));
                }
            }
        }
        if (now - s.last_bind < kBindInterval) {
            continue;
        }
        s.last_bind = now;
        ControlPacket bind{*state.server, std::vector<u8>(kHeaderSize)};
        WriteHeader(bind.data.data(), kTypeBind, session);
        out.push_back(std::move(bind));
    }
    return out;
}

} // namespace Core::Net::P2P::Relay
