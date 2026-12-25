// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <random>
#include <stop_token>
#include <thread>

#include "common/logging/ip_scrub.h"
#include "common/logging/log.h"
#include "common/thread.h"
#include "core/godzilla/local_versus.h"
#include "core/net/host_net.h"

namespace Core::Godzilla::LocalVersus {

namespace {

namespace Host = Core::Net::Host;
using Clock = std::chrono::steady_clock;

constexpr auto HelloEvery = std::chrono::seconds{1};
constexpr auto LostAfter = std::chrono::seconds{4};
constexpr auto MenuGoneAfter = std::chrono::seconds{1};
constexpr size_t NameBytes = 32;

s64 NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch())
        .count();
}

sockaddr_in To(u32 address) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(Port);
    to.sin_addr.s_addr = address;
    return to;
}

class Finder {
public:
    ~Finder() {
        thread.request_stop();
        wake.Signal();
    }

    Status MenuOpen() {
        menu_seen = NowMs();
        if (!started.exchange(true)) {
            thread = std::jthread([this](std::stop_token stop) { Run(stop); });
        }
        return status;
    }

private:
    Host::NativeSocket Open() {
        if (!Host::Initialize()) {
            return Host::InvalidSocket;
        }
        Host::Error error;
        const auto s = Host::CreateSocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP, &error);
        if (s == Host::InvalidSocket) {
            LOG_WARNING(Lib_Net, "Local versus: no socket (error {})", static_cast<s32>(error));
            return s;
        }
        const int on = 1;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof(on));
        const auto here = To(htonl(INADDR_ANY));
        error = Host::Bind(s, reinterpret_cast<const sockaddr*>(&here), sizeof(here));
        if (error != Host::Error::Ok) {
            LOG_WARNING(Lib_Net, "Local versus: UDP port {} is not free (error {})", Port,
                        static_cast<s32>(error));
            Host::CloseSocket(s);
            return Host::InvalidSocket;
        }
        return s;
    }

    void Send(Host::NativeSocket s, HelloType type, u32 address) const {
        const auto packet = Write({.type = type, .run = run, .name = "PC"});
        const auto to = To(address);
        Host::SendTo(s, packet.data(), packet.size(), 0, reinterpret_cast<const sockaddr*>(&to),
                     sizeof(to));
    }

    void Heard(Host::NativeSocket s, const Hello& hello, u32 from) {
        if (hello.run == run) {
            return; // our own broadcast
        }
        const Status now = hello.version != Version          ? Status::OtherVersion
                           : hello.platform == Platform::PS4 ? Status::FoundPS4
                                                             : Status::FoundPC;
        if (status.exchange(now) != now) {
            LOG_INFO(Lib_Net, "{} ('{}' at {})", StatusText[size_t(now)], hello.name,
                     Common::Log::IpText(from));
        }
        last_heard = NowMs();
        if (hello.type == HelloType::Hello) {
            Send(s, HelloType::Answer, from);
        }
    }

    void Run(std::stop_token stop) {
        Common::SetCurrentThreadName("Godzilla:LocalVersus");
        const auto s = Open();
        if (s == Host::InvalidSocket) {
            status = Status::NoNetwork;
            return;
        }
        LOG_INFO(Lib_Net, "Local versus: looking for players on the home network");
        Clock::time_point next_hello{};
        while (!stop.stop_requested()) {
            const auto now = Clock::now();
            const auto wait_until = now + std::chrono::milliseconds{250};
            const bool open =
                NowMs() - menu_seen <
                std::chrono::duration_cast<std::chrono::milliseconds>(MenuGoneAfter).count();
            if (open && now >= next_hello) {
                next_hello = now + HelloEvery;
                Send(s, HelloType::Hello, htonl(INADDR_BROADCAST));
            }
            if (status != Status::Looking &&
                NowMs() - last_heard >
                    std::chrono::duration_cast<std::chrono::milliseconds>(LostAfter).count()) {
                status = Status::Looking;
            }
            if (Host::WaitOne(s, Host::Readable, wake, wait_until) != Host::WaitResult::Ready) {
                continue;
            }
            std::array<u8, 256> buffer;
            sockaddr_in from{};
            socklen_t from_bytes = sizeof(from);
            const auto got = Host::RecvFrom(s, buffer.data(), buffer.size(), 0,
                                            reinterpret_cast<sockaddr*>(&from), &from_bytes);
            if (got.error != Host::Error::Ok || !open) {
                continue; // players are only found while both have the menu open
            }
            if (const auto hello = Read({buffer.data(), static_cast<size_t>(got.value)})) {
                Heard(s, *hello, from.sin_addr.s_addr);
            }
        }
        Host::CloseSocket(s);
    }

    const u64 run = [] {
        std::random_device random;
        return static_cast<u64>(random()) << 32 | random();
    }();
    std::atomic<Status> status{Status::Looking};
    std::atomic<s64> menu_seen{0};
    s64 last_heard = 0; // on the thread only
    std::atomic<bool> started{false};
    Host::WakeHandle wake;
    std::jthread thread;
};

} // namespace

std::array<u8, HelloBytes> Write(const Hello& hello) {
    std::array<u8, HelloBytes> out{'G', 'Z', 'L', 'V'};
    out[4] = hello.version;
    out[5] = static_cast<u8>(hello.platform);
    out[6] = static_cast<u8>(hello.type);
    for (size_t i = 0; i < 8; ++i) {
        out[8 + i] = static_cast<u8>(hello.run >> (8 * i));
    }
    std::memcpy(out.data() + 16, hello.name.data(), std::min(hello.name.size(), NameBytes - 1));
    return out;
}

std::optional<Hello> Read(std::span<const u8> packet) {
    if (packet.size() < HelloBytes || std::memcmp(packet.data(), "GZLV", 4) != 0 ||
        (packet[6] != 1 && packet[6] != 2)) {
        return std::nullopt;
    }
    Hello hello;
    hello.version = packet[4];
    hello.platform = packet[5] == 1 ? Platform::PS4 : Platform::PC;
    hello.type = static_cast<HelloType>(packet[6]);
    for (size_t i = 0; i < 8; ++i) {
        hello.run |= static_cast<u64>(packet[8 + i]) << (8 * i);
    }
    for (size_t i = 16; i < 16 + NameBytes && packet[i] != 0; ++i) {
        hello.name += packet[i] >= 0x20 && packet[i] < 0x7f ? static_cast<char>(packet[i]) : '?';
    }
    return hello;
}

Status MenuOpen() {
    static Finder finder;
    return finder.MenuOpen();
}

} // namespace Core::Godzilla::LocalVersus
