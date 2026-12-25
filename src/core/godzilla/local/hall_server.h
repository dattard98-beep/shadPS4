// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>

#include "common/types.h"

namespace Core::Godzilla::LocalVersus {

constexpr u16 HallPort = 3668; // TCP; UDP on the next

// A small ShadNet server in this process, for matches on the home network. hall.h has the protocol,
// this has the sockets. It runs from the constructor to the destructor.
class HallServer {
public:
    // The address other machines at home reach this one at, network order.
    explicit HallServer(u32 own_address);
    ~HallServer();

    bool Running() const; // false: the ports are taken
    bool InUse() const;   // somebody waits or plays in one of its rooms

    struct Impl;

private:
    std::unique_ptr<Impl> impl;
};

} // namespace Core::Godzilla::LocalVersus
