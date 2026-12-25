// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <stop_token>
#include <thread>

#include "common/logging/ip_scrub.h"
#include "common/logging/log.h"
#include "common/path_util.h"
#include "common/singleton.h"
#include "common/thread.h"
#include "core/emulator_settings.h"
#include "core/godzilla/local/hall_server.h"
#include "core/godzilla/local_versus.h"
#include "core/libraries/net/net_util.h"
#include "core/libraries/np/np_handler/np_handler.h"
#include "core/net/host_net.h"

namespace Core::Godzilla::LocalVersus {

namespace {

namespace Host = Core::Net::Host;
using Clock = std::chrono::steady_clock;

constexpr auto HelloEvery = std::chrono::seconds{1};
constexpr auto LostAfter = std::chrono::seconds{4};
constexpr auto ServerLostAfter = std::chrono::seconds{5};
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

s64 Ms(std::chrono::milliseconds t) {
    return t.count();
}

std::filesystem::path SavedFile() {
    return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "local_versus.txt";
}

struct Neighbor {
    u32 address;
    u8 flags;
    u8 version;
    s64 heard;
};

class Home {
public:
    Home() {
        std::string word;
        std::ifstream{SavedFile()} >> word;
        chosen = word == "local";
        EmulatorSettings.SetLocalVersus(chosen);
    }

    ~Home() {
        finder.request_stop();
        keeper.request_stop();
        wake.Signal();
    }

    Status MenuOpen() {
        menu_seen = NowMs();
        Start();
        return chosen ? status.load() : Status::Online;
    }

    void Toggle() {
        chosen = !chosen;
        std::ofstream{SavedFile(), std::ios::trunc} << (chosen ? "local\n" : "online\n");
        LOG_INFO(Lib_Net, "Local versus: the player chose {}", chosen ? "local" : "online");
        Start();
    }

    std::optional<std::string> Server() {
        const u32 address = target;
        if (address == 0) {
            return std::nullopt;
        }
        std::array<char, INET_ADDRSTRLEN> text{};
        in_addr in{};
        in.s_addr = address;
        if (inet_ntop(AF_INET, &in, text.data(), text.size()) == nullptr) {
            return std::nullopt;
        }
        return text.data();
    }

    void WaitUntilReady() {
        const s64 until = NowMs() + 8000;
        while (!Ready() && NowMs() < until && EmulatorSettings.IsLocalVersus()) {
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
        }
        LOG_INFO(Lib_Net, "Local versus: {}",
                 Ready() ? "ready for a match" : "not signed in at home in time");
    }

    std::atomic<u32> suffix{0};

private:
    // Nothing runs until Local Versus is chosen for the first time.
    void Start() {
        if (chosen && !started.exchange(true)) {
            finder = std::jthread([this](std::stop_token stop) { Find(stop); });
            keeper = std::jthread([this](std::stop_token stop) { Keep(stop); });
        }
    }

    bool Ready() {
        return target != 0 && target == BestServer() &&
               Libraries::Np::NpHandler::GetInstance().IsAnySignedIn();
    }

    // One where somebody waits already, or else that of the smallest number.
    u32 BestServer() {
        std::scoped_lock lock{mutex};
        u64 best = run;
        u32 address = htonl(INADDR_LOOPBACK);
        bool busy = hall && hall->InUse();
        const s64 now = NowMs();
        for (const auto& [number, n] : neighbors) {
            if (now - n.heard > Ms(ServerLostAfter) || !(n.flags & HallRuns) ||
                n.version != Version) {
                continue;
            }
            const bool his = (n.flags & HallBusy) != 0;
            if (his != busy ? !his : number > best) {
                continue;
            }
            best = number;
            address = n.address;
            busy = his;
        }
        return address;
    }

    // Our own server, and the sign-in to the best one. Never while the game is in its online mode.
    void Keep(std::stop_token stop) {
        Common::SetCurrentThreadName("Godzilla:LocalKeeper");
        auto& np = Libraries::Np::NpHandler::GetInstance();
        while (!stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
            if (np.IsMatching2InUse()) {
                continue;
            }
            if (!chosen) {
                if (EmulatorSettings.IsLocalVersus()) {
                    EmulatorSettings.SetLocalVersus(false);
                    target = 0;
                    np.SwitchServer(); // back to ShadNet
                    std::scoped_lock lock{mutex};
                    hall.reset();
                }
                continue;
            }
            EmulatorSettings.SetLocalVersus(true);
            if (!hall) {
                auto fresh = std::make_unique<HallServer>(OwnAddress());
                if (!fresh->Running()) {
                    status = Status::NoNetwork;
                    std::this_thread::sleep_for(std::chrono::seconds{1});
                    continue;
                }
                std::scoped_lock lock{mutex};
                hall = std::move(fresh);
            }
            const u32 best = BestServer();
            if (best == target && np.IsAnySignedIn()) {
                continue;
            }
            target = best;
            LOG_INFO(Lib_Net, "Local versus: signing in to {}",
                     best == htonl(INADDR_LOOPBACK) ? "this machine" : Common::Log::IpText(best));
            np.SwitchServer();
        }
    }

    static u32 OwnAddress() {
        auto* net = Common::Singleton<NetUtil::NetUtilInternal>::Instance();
        in_addr own{};
        if (net->RetrieveIp()) {
            inet_pton(AF_INET, net->GetIp().c_str(), &own);
        }
        return own.s_addr;
    }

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

    void Send(Host::NativeSocket s, HelloType type, u32 address) {
        u8 flags = 0;
        {
            std::scoped_lock lock{mutex};
            flags = !hall ? 0 : hall->InUse() ? HallRuns | HallBusy : HallRuns;
        }
        const auto packet = Write({.type = type, .flags = flags, .run = run, .name = "PC"});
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
        {
            std::scoped_lock lock{mutex};
            std::erase_if(neighbors, [&](const auto& n) {
                return last_heard - n.second.heard > Ms(std::chrono::minutes{1});
            });
            if (neighbors.size() < 32 || neighbors.contains(hello.run)) {
                neighbors[hello.run] = {from, hello.flags, hello.version, last_heard};
            }
        }
        if (hello.type == HelloType::Hello) {
            Send(s, HelloType::Answer, from);
        }
    }

    void Find(std::stop_token stop) {
        Common::SetCurrentThreadName("Godzilla:LocalVersus");
        const auto s = Open();
        if (s == Host::InvalidSocket) {
            status = Status::NoNetwork;
            return;
        }
        LOG_INFO(Lib_Net, "Local versus: looking for players on the home network");
        auto& np = Libraries::Np::NpHandler::GetInstance();
        Clock::time_point next_hello{};
        while (!stop.stop_requested()) {
            const auto now = Clock::now();
            const auto wait_until = now + std::chrono::milliseconds{250};
            const bool open =
                chosen && (NowMs() - menu_seen < Ms(MenuGoneAfter) || np.IsMatching2InUse());
            if (open && now >= next_hello) {
                next_hello = now + HelloEvery;
                Send(s, HelloType::Hello, htonl(INADDR_BROADCAST));
            }
            if (status != Status::Looking && NowMs() - last_heard > Ms(LostAfter)) {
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
        return static_cast<u64>(random()) << 32 | random() | 1;
    }();
    std::atomic<bool> chosen{false};
    std::atomic<Status> status{Status::Looking};
    std::atomic<s64> menu_seen{0};
    std::atomic<u32> target{0}; // whose server we use, network order
    s64 last_heard = 0;         // on the finder's thread only
    std::atomic<bool> started{false};
    std::mutex mutex; // for the next two
    std::map<u64, Neighbor> neighbors;
    std::unique_ptr<HallServer> hall; // changed on the keeper's thread only
    Host::WakeHandle wake;
    std::jthread finder;
    std::jthread keeper;
};

Home& Instance() {
    static Home home;
    return home;
}

} // namespace

std::array<u8, HelloBytes> Write(const Hello& hello) {
    std::array<u8, HelloBytes> out{'G', 'Z', 'L', 'V'};
    out[4] = hello.version;
    out[5] = static_cast<u8>(hello.platform);
    out[6] = static_cast<u8>(hello.type);
    out[7] = hello.flags;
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
    hello.flags = packet[7];
    for (size_t i = 0; i < 8; ++i) {
        hello.run |= static_cast<u64>(packet[8 + i]) << (8 * i);
    }
    for (size_t i = 16; i < 16 + NameBytes && packet[i] != 0; ++i) {
        hello.name += packet[i] >= 0x20 && packet[i] < 0x7f ? static_cast<char>(packet[i]) : '?';
    }
    return hello;
}

Status MenuOpen() {
    return Instance().MenuOpen();
}

void Toggle() {
    Instance().Toggle();
}

std::optional<std::string> Server() {
    return Instance().Server();
}

void NameTaken() {
    ++Instance().suffix;
}

u32 NameSuffix() {
    return Instance().suffix;
}

void WaitUntilReady() {
    Instance().WaitUntilReady();
}

} // namespace Core::Godzilla::LocalVersus
