// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <chrono>
#include <cstring>
#include <upnperrors.h>
#include "common/logging/log.h"
#include "net_upnp.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <net/if.h>
#endif

namespace Libraries::Net {

namespace {

// A crash must not leave the port open for good.
constexpr const char* kLeaseSeconds = "3600";
constexpr auto kRenewAfter = std::chrono::minutes{25};
constexpr int kOnlyPermanentLeases = 725; // UPnP error of routers that take no lease time

} // namespace

UPnPClient& UPnPClient::Instance() {
    static UPnPClient instance;
    return instance;
}

UPnPClient::~UPnPClient() {
    if (m_thread.joinable())
        m_thread.join();
    StopMapThread();
    // Leave nothing behind on the router.
    if (const u16 port = m_mapped_port.exchange(0); port != 0)
        RemoveMapping(port);
    if (m_available.load())
        FreeUPNPUrls(&m_urls);
}

void UPnPClient::Start() {
    if (!m_p2p_features_enabled.load()) {
        LOG_INFO(Lib_Net, "UPNP: skipped because Matching2 is disabled");
        return;
    }

    bool expected = false;
    if (!m_started.compare_exchange_strong(expected, true))
        return;
    LOG_INFO(Lib_Net, "UPNP: starting discovery thread");
    m_thread = std::thread(&UPnPClient::DiscoverThread, this);
}

void UPnPClient::SetP2PFeaturesEnabled(bool enabled) {
    m_p2p_features_enabled.store(enabled);
}

bool UPnPClient::WaitReady(int timeout_ms) {
    std::unique_lock lock(m_mutex);
    m_cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), [this] { return m_done.load(); });
    return m_available.load();
}

bool UPnPClient::IsAvailable() const {
    return m_available.load();
}

u32 UPnPClient::GetExternalIp() const {
    return m_external_ip_nbo.load();
}

std::string UPnPClient::GetExternalIpString() const {
    return m_available.load() ? std::string(m_external_ip_str) : std::string{};
}

u16 UPnPClient::GetExternalPort() const {
    return m_external_port.load();
}

void UPnPClient::DiscoverThread() {
    int error = 0;
    UPNPDev* devlist = upnpDiscover(2000, nullptr, nullptr, UPNP_LOCAL_PORT_ANY, 0, 2, &error);

    if (!devlist) {
        LOG_INFO(Lib_Net, "UPNP: no IGD found (error={})", error);
        m_done = true;
        m_cv.notify_all();
        return;
    }

    char wan_addr[40]{};
    const int ret = UPNP_GetValidIGD(devlist, &m_urls, &m_data, m_lan_addr, sizeof(m_lan_addr),
                                     wan_addr, sizeof(wan_addr));
    freeUPNPDevlist(devlist);

    if (ret != 1) {
        LOG_INFO(Lib_Net, "UPNP: no valid IGD (ret={})", ret);
        m_done = true;
        m_cv.notify_all();
        return;
    }

    char external_ip[40]{};
    if (UPNP_GetExternalIPAddress(m_urls.controlURL, m_data.first.servicetype, external_ip) !=
        UPNPCOMMAND_SUCCESS) {
        LOG_WARNING(Lib_Net, "UPNP: IGD found but failed to get external IP");
        FreeUPNPUrls(&m_urls);
        m_done = true;
        m_cv.notify_all();
        return;
    }

    u32 ip_nbo = 0;
    inet_pton(AF_INET, external_ip, &ip_nbo);
    m_external_ip_nbo.store(ip_nbo);
    std::strncpy(m_external_ip_str, external_ip, sizeof(m_external_ip_str) - 1);
    m_available = true;

    LOG_INFO(Lib_Net, "UPNP: IGD found - external IP={} lan={} (port mapping available)",
             external_ip, m_lan_addr);

    m_done = true;
    m_cv.notify_all();
}

bool UPnPClient::AddMapping(u16 port) {
    if (!m_p2p_features_enabled.load())
        return false;

    if (!m_available.load())
        return false;

    const std::string port_str = std::to_string(port);
    const auto add = [&](const char* lease) {
        return UPNP_AddPortMapping(m_urls.controlURL, m_data.first.servicetype, port_str.c_str(),
                                   port_str.c_str(), m_lan_addr, "shadPS4", "UDP", nullptr, lease);
    };
    bool expires = true;
    int ret = add(kLeaseSeconds);
    if (ret == kOnlyPermanentLeases) {
        expires = false;
        ret = add("0");
    }

    if (ret == UPNPCOMMAND_SUCCESS) {
        m_external_port.store(port);
        if (!m_port_mapped.exchange(true)) {
            LOG_INFO(Lib_Net, "UPNP: mapped UDP port {}{}", port,
                     expires ? " (closes by itself within an hour if the emulator crashes)" : "");
        }
    } else {
        // Store the requested port as best-guess even on failure so callers still get a value.
        m_external_port.store(port);
        m_port_mapped.store(false);
        LOG_WARNING(Lib_Net, "UPNP: failed to map port {} ({})", port, strupnperror(ret));
    }
    return expires;
}

void UPnPClient::StopMapThread() {
    {
        std::scoped_lock lock{m_stop_mutex};
        m_map_stop = true;
    }
    m_stop_cv.notify_all();
    if (m_map_thread.joinable())
        m_map_thread.join();
    std::scoped_lock lock{m_stop_mutex};
    m_map_stop = false;
}

void UPnPClient::MapPortAsync(u16 port) {
    std::scoped_lock lock{m_map_mutex};
    StopMapThread();
    m_map_thread = std::thread([this, port] {
        if (!WaitReady(10'000)) {
            LOG_INFO(Lib_Net, "UPNP: no IGD, UDP port {} is not forwarded", port);
            return;
        }
        const u16 previous = m_mapped_port.exchange(port);
        if (previous != 0 && previous != port)
            RemoveMapping(previous);
        while (AddMapping(port)) {
            std::unique_lock stop_lock{m_stop_mutex};
            if (m_stop_cv.wait_for(stop_lock, kRenewAfter, [this] { return m_map_stop; })) {
                return;
            }
        }
    });
}

void UPnPClient::UnmapPort(u16 port) {
    std::scoped_lock lock{m_map_mutex};
    StopMapThread();
    u16 expected = port;
    if (m_mapped_port.compare_exchange_strong(expected, 0))
        RemoveMapping(port);
}

void UPnPClient::RemoveMapping(u16 port) {
    if (!m_available.load())
        return;

    const std::string port_str = std::to_string(port);
    UPNP_DeletePortMapping(m_urls.controlURL, m_data.first.servicetype, port_str.c_str(), "UDP",
                           nullptr);
    m_port_mapped.store(false);

    LOG_INFO(Lib_Net, "UPNP: removed UDP port mapping {}", port);
}

} // namespace Libraries::Net
