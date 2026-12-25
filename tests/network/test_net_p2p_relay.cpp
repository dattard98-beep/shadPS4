// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <chrono>
#include <functional>
#include <thread>
#include <gtest/gtest.h>

#include "common/logging/ip_scrub.h"
#include "core/net/p2p_relay.h"

using namespace Core::Net::P2P;
using namespace std::chrono_literals;

namespace {

const std::string ServerText = "127.0.0.9:3659";
const Endpoint Server = Endpoint::IPv4("127.0.0.9", 3659);
const Endpoint Peer = Endpoint::IPv4("73.1.2.3", 3658);

class RelayTest : public ::testing::Test {
protected:
    void SetUp() override {
        Relay::SetHideIp(false);
        Relay::SetServer(ServerText);
        session = Relay::SessionFor("alice", "bob");
    }
    void TearDown() override {
        Relay::Forget(session);
        Relay::SetHideIp(false);
    }

    // Runs the relay's timers and answers each direct probe that `arrives` lets through.
    void Run(std::chrono::milliseconds time, const std::function<bool(int)>& arrives) {
        const auto end = std::chrono::steady_clock::now() + time;
        while (std::chrono::steady_clock::now() < end) {
            for (const auto& packet : Relay::DueControlPackets()) {
                if (packet.data[5] != Relay::kTypeProbe) {
                    continue;
                }
                ++probes;
                if (arrives(probes)) {
                    auto answer = packet.data;
                    answer[5] = Relay::kTypeProbeAnswer;
                    answer[6] = 1;
                    Receive(answer, packet.to);
                }
            }
            std::this_thread::sleep_for(5ms);
        }
    }
    Relay::Inbound Receive(std::span<const u8> packet, const Endpoint& from) {
        return Relay::HandleInbound(packet, from, &payload, &sender);
    }
    bool Direct() {
        return Relay::InUse(session) && !Relay::IsActive(session);
    }

    u64 session = 0;
    int probes = 0;
    std::vector<u8> payload;
    Endpoint sender;
};

} // namespace

TEST_F(RelayTest, CleanDirectPathIsUsedAndDroppedWhenItLosesPackets) {
    Relay::RegisterPeer(session, Peer, "bob");
    Relay::Activate(session, "test");
    EXPECT_TRUE(Relay::IsActive(session));
    Run(2s, [](int) { return true; });
    EXPECT_TRUE(Relay::IsActive(session)) << "a few answers are not enough";
    Run(6s, [](int) { return true; });
    EXPECT_TRUE(Direct());
    Relay::Activate(session, "still connecting");
    EXPECT_TRUE(Direct()) << "a working direct path is kept while the match connects";
    Run(6s, [](int n) { return n % 5 != 0; });
    EXPECT_TRUE(Relay::IsActive(session));
}

TEST_F(RelayTest, LossyDirectPathStaysOnTheRelay) {
    Relay::RegisterPeer(session, Peer, "bob");
    Relay::Activate(session, "test");
    Run(10s, [](int n) { return n % 10 != 0; });
    EXPECT_TRUE(Relay::IsActive(session));
}

TEST_F(RelayTest, HideIpNeverTalksToPeersDirectly) {
    const Endpoint matchmaking = Endpoint::IPv4("9.9.9.9", 31314);
    Relay::SetHideIp(true);
    Relay::AddServer(matchmaking);
    EXPECT_TRUE(Relay::Blocked(Peer));
    EXPECT_FALSE(Relay::Blocked(matchmaking));

    Relay::RegisterPeer(session, Peer, "bob");
    std::array<u8, 4> data{1, 2, 3, 4};
    std::vector<u8> wrapped;
    const auto to = Relay::Route(Peer, data, &wrapped);
    ASSERT_TRUE(to.has_value());
    EXPECT_TRUE(*to == Server);
    for (int i = 0; i < 40; ++i) {
        for (const auto& packet : Relay::DueControlPackets()) {
            EXPECT_TRUE(packet.to == Server);
        }
        std::this_thread::sleep_for(5ms);
    }
    EXPECT_EQ(Receive(data, Peer), Relay::Inbound::Consumed);
    EXPECT_EQ(Receive(data, matchmaking), Relay::Inbound::NotRelay);
    auto probe = wrapped;
    probe[5] = Relay::kTypeProbe;
    EXPECT_EQ(Receive(probe, Peer), Relay::Inbound::Consumed) << "no answer to a direct probe";
    EXPECT_EQ(Receive(wrapped, Server), Relay::Inbound::Data);
    EXPECT_TRUE(sender == Peer);
}

TEST(IpScrub, PublicAddressesBecomeTags) {
    std::string out;
    ASSERT_TRUE(Common::Log::ScrubIps("peer 73.1.2.3:3658 was 73.1.2.3, lan 192.168.1.3", &out));
    EXPECT_EQ(out.find("73.1"), std::string::npos) << out;
    EXPECT_NE(out.find(":3658"), std::string::npos) << out;
    EXPECT_NE(out.find("lan 192.168.1.3"), std::string::npos) << out;
    const auto first = out.find("ip-"), second = out.find("ip-", first + 1);
    ASSERT_NE(second, std::string::npos) << out;
    EXPECT_EQ(out.substr(first, 7), out.substr(second, 7));

    EXPECT_FALSE(Common::Log::ScrubIps("127.0.0.1 10.0.0.4 0.0.0.0 255.255.255.255", &out));
    EXPECT_FALSE(Common::Log::ScrubIps("driver 32.0.15.7628, v1.2.3.4, 1.2.3.4.5, 1.2.3", &out));
}
