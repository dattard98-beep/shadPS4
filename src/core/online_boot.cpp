// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_messagebox.h>
#include <nlohmann/json.hpp>

#include "common/logging/log.h"
#include "common/path_util.h"
#include "core/emulator_settings.h"
#include "core/online_boot.h"

namespace Core::OnlineBoot {

namespace {

std::filesystem::path ConfigPath() {
    return Common::FS::GetUserPath(Common::FS::PathType::UserDir) / "graphics_boot.json";
}

nlohmann::json ReadConfig() {
    std::ifstream in(ConfigPath());
    auto j = in ? nlohmann::json::parse(in, nullptr, false) : nlohmann::json::object();
    return j.is_object() ? j : nlohmann::json::object();
}

Connection Ask() {
    static constexpr std::array buttons{
        SDL_MessageBoxButtonData{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Direct"},
        SDL_MessageBoxButtonData{0, 2, "Hide my IP"},
    };
    const SDL_MessageBoxData box{
        .flags = SDL_MESSAGEBOX_INFORMATION | SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT,
        .window = nullptr,
        .title = "Godzilla online",
        .message = "How should online matches connect?\n\n"
                   "Direct: the fastest. Your opponent's PC can see your IP address.\n\n"
                   "Hide my IP: everything goes through the relay server, so opponents never see "
                   "your address. Can add some delay.\n\n"
                   "You can change this later with F3 > Graphics.",
        .numbuttons = int(buttons.size()),
        .buttons = buttons.data(),
        .colorScheme = nullptr,
    };
    int picked = -1;
    if (!SDL_ShowMessageBox(&box, &picked)) {
        LOG_WARNING(Loader, "Online: could not ask how to connect: {}", SDL_GetError());
        return Connection::Unset;
    }
    return picked == 1   ? Connection::Direct
           : picked == 2 ? Connection::HideIp
                         : Connection::Unset;
}

} // namespace

Connection Load() {
    const auto j = ReadConfig();
    const auto online = j.find("online");
    if (online == j.end() || !online->is_object()) {
        return Connection::Unset;
    }
    const auto connection = online->find("connection");
    if (connection == online->end() || !connection->is_string()) {
        return Connection::Unset;
    }
    return *connection == "direct"    ? Connection::Direct
           : *connection == "hide_ip" ? Connection::HideIp
                                      : Connection::Unset;
}

void Save(Connection connection) {
    if (connection == Connection::Unset) {
        return;
    }
    auto j = ReadConfig();
    if (!j.contains("online") || !j["online"].is_object()) {
        j["online"] = nlohmann::json::object();
    }
    j["online"]["connection"] = connection == Connection::HideIp ? "hide_ip" : "direct";
    std::ofstream out(ConfigPath(), std::ios::trunc);
    out << j.dump(4);
}

void AskAndApply() {
    auto connection = Load();
    if (connection == Connection::Unset && EmulatorSettings.IsConnectedToNetwork() &&
        EmulatorSettings.IsShadNetEnabled()) {
        connection = Ask();
        Save(connection);
    }
    if (connection != Connection::Unset) {
        EmulatorSettings.SetHideIp(connection == Connection::HideIp, true);
    }
}

} // namespace Core::OnlineBoot
