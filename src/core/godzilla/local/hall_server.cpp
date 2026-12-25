// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <stop_token>
#include <thread>
#ifndef _WIN32
#include <netinet/tcp.h>
#endif

#include "common/logging/log.h"
#include "common/thread.h"
#include "core/godzilla/local/hall_server.h"
#include "core/net/host_net.h"

// The PS4 patch uses the same two files; they want their owner's functions beside them.
namespace {
#include "core/godzilla/local/hall.h"
} // namespace

namespace Core::Godzilla::LocalVersus {

namespace Host = Core::Net::Host;

struct HallServer::Impl {
    explicit Impl(u32 own_address);
    ~Impl();
    void Run(std::stop_token stop);
    bool Open();
    void Send(u32 client, const u8* data, u32 bytes);

    std::unique_ptr<Hall> hall = std::make_unique<Hall>();
    Host::NativeSocket listener = Host::InvalidSocket;
    Host::NativeSocket udp = Host::InvalidSocket;
    std::array<Host::NativeSocket, Hall::Clients> tcp{};
    std::array<bool, Hall::Clients> broken{};
    std::atomic<bool> running{false};
    std::atomic<bool> in_use{false};
    std::jthread thread;
};

namespace {

thread_local HallServer::Impl* g_server = nullptr; // whose thread this is

sockaddr_in To(u32 address, u16 port) {
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = port;
    to.sin_addr.s_addr = address;
    return to;
}

} // namespace

HallServer::Impl::Impl(u32 own_address) {
    std::memset(hall.get(), 0, sizeof(Hall));
    hall->own_addr = own_address;
    // So that a room of this run is never taken for one of an earlier run.
    hall->last_room =
        static_cast<u64>(std::chrono::system_clock::now().time_since_epoch().count() & 0xffffff)
        << 16;
    running = Open();
    if (running) {
        thread = std::jthread([this](std::stop_token stop) { Run(stop); });
    }
}

HallServer::Impl::~Impl() {
    thread = {};
    for (u32 c = 0; c < Hall::Clients; ++c) {
        if (hall->client[c].used) {
            Host::CloseSocket(tcp[c]);
        }
    }
    for (const auto s : {listener, udp}) {
        if (s != Host::InvalidSocket) {
            Host::CloseSocket(s);
        }
    }
}

bool HallServer::Impl::Open() {
    if (!Host::Initialize()) {
        return false;
    }
    Host::Error error;
    listener = Host::CreateSocket(AF_INET, SOCK_STREAM, IPPROTO_TCP, &error);
    udp = Host::CreateSocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP, &error);
    if (listener == Host::InvalidSocket || udp == Host::InvalidSocket) {
        return false;
    }
    Host::PrepareBind(listener, true, false);
    const auto here = To(htonl(INADDR_ANY), htons(HallPort));
    const auto beside = To(htonl(INADDR_ANY), htons(HallPort + 1));
    error = Host::Bind(listener, reinterpret_cast<const sockaddr*>(&here), sizeof(here));
    if (error == Host::Error::Ok) {
        error = Host::Listen(listener, 8);
    }
    if (error == Host::Error::Ok) {
        error = Host::Bind(udp, reinterpret_cast<const sockaddr*>(&beside), sizeof(beside));
    }
    if (error != Host::Error::Ok) {
        LOG_WARNING(Lib_Net, "Local versus: ports {} and {} are not free (error {})", HallPort,
                    HallPort + 1, static_cast<s32>(error));
        return false;
    }
    return true;
}

void HallServer::Impl::Send(u32 client, const u8* data, u32 bytes) {
    // Everything is small. A client that takes nothing for so long that its buffer is full goes.
    const auto sent = Host::SendTo(tcp[client], data, bytes, 0, nullptr, 0);
    broken[client] |= sent.error != Host::Error::Ok || sent.value != bytes;
}

void HallServer::Impl::Run(std::stop_token stop) {
    Common::SetCurrentThreadName("Godzilla:LocalHall");
    g_server = this;
    std::array<u8, 2048> buffer;
    sockaddr_in from{};
    while (!stop.stop_requested()) {
        hall->now = static_cast<u64>(std::chrono::duration_cast<std::chrono::microseconds>(
                                         std::chrono::steady_clock::now().time_since_epoch())
                                         .count());
        bool busy = false;
        Host::Error error;
        socklen_t from_bytes = sizeof(from);
        const auto fresh =
            Host::Accept(listener, reinterpret_cast<sockaddr*>(&from), &from_bytes, &error);
        if (fresh != Host::InvalidSocket) {
            Host::ConfigureSocket(fresh, SOCK_STREAM);
            const int on = 1;
            setsockopt(fresh, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on),
                       sizeof(on));
            u32 c = 0;
            while (c < Hall::Clients && hall->client[c].used) {
                ++c;
            }
            if (c == Hall::Clients) {
                Host::CloseSocket(fresh);
            } else {
                tcp[c] = fresh;
                broken[c] = false;
                sockaddr_in here{};
                socklen_t here_bytes = sizeof(here);
                getsockname(fresh, reinterpret_cast<sockaddr*>(&here), &here_bytes);
                hall->OnConnect(c, from.sin_addr.s_addr, here.sin_addr.s_addr);
            }
            busy = true;
        }
        for (u32 c = 0; c < Hall::Clients; ++c) {
            if (!hall->client[c].used) {
                continue;
            }
            const auto got =
                Host::RecvFrom(tcp[c], buffer.data(), buffer.size(), 0, nullptr, nullptr);
            if (got.error == Host::Error::WouldBlock && !broken[c]) {
                continue;
            }
            if (got.error == Host::Error::Ok && got.value > 0 && !broken[c] &&
                hall->OnBytes(c, buffer.data(), static_cast<u32>(got.value))) {
                busy = true;
                continue;
            }
            hall->OnClose(c);
            Host::CloseSocket(tcp[c]);
        }
        from_bytes = sizeof(from);
        const auto got = Host::RecvFrom(udp, buffer.data(), buffer.size(), 0,
                                        reinterpret_cast<sockaddr*>(&from), &from_bytes);
        if (got.error == Host::Error::Ok) {
            hall->OnDatagram(from.sin_addr.s_addr, from.sin_port, buffer.data(),
                             static_cast<u32>(got.value));
            busy = true;
        }
        hall->Tick();
        bool rooms = false;
        for (const auto& room : hall->room) {
            rooms |= room.id != 0;
        }
        in_use = rooms;
        if (!busy) {
            std::this_thread::sleep_for(std::chrono::milliseconds{4});
        }
    }
}

HallServer::HallServer(u32 own_address) : impl{std::make_unique<Impl>(own_address)} {}
HallServer::~HallServer() = default;

bool HallServer::Running() const {
    return impl->running;
}

bool HallServer::InUse() const {
    return impl->in_use;
}

} // namespace Core::Godzilla::LocalVersus

namespace {

void HallSend(u32 client, const u8* data, u32 bytes) {
    Core::Godzilla::LocalVersus::g_server->Send(client, data, bytes);
}

void HallAnswer(u32 addr, u16 port, const u8* data, u32 bytes) {
    using namespace Core::Godzilla::LocalVersus;
    const auto to = To(addr, port);
    Host::SendTo(g_server->udp, data, bytes, 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
}

// The rooms of a client, which only the PS4 patch has.
[[maybe_unused]] bool RoomsSend(u16, u32, const u8*, u32) {
    return false;
}
[[maybe_unused]] void RoomsReach(const char*, u32, u16) {}
[[maybe_unused]] void RoomsForget(const char*) {}

} // namespace
