// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Sony's sceRudp or our own, for each match. See RegisterChoice in rudp.h.

#include <mutex>
#include <set>

#include "common/logging/log.h"
#include "core/libraries/libs.h"
#include "core/libraries/np/np_godzilla_mods.h"
#include "core/libraries/rudp/rudp.h"
#include "core/libraries/rudp/rudp_core.h"

namespace Libraries::Rudp {

namespace {

// All arguments are whole numbers or pointers, never more than six.
using SonyCall = PS4_SYSV_ABI s32 (*)(u64, u64, u64, u64, u64, u64);

struct Sony {
    SonyCall init, end, set_event_handler, io_thread, io_thread2, create, set_option, get_option,
        bind, initiate, write, read, size_readable, packets_to_read, size_writable, flush,
        terminate, net_flush, net_received, process_events;
} g_sony{};

std::mutex g_mutex;
std::set<s32> g_contexts; // the open ones, all of the same library
bool g_use_sony = true;

template <typename... Args>
s32 Call(SonyCall f, Args... args) {
    if (f == nullptr) {
        LOG_ERROR(Lib_Rudp, "not in this libSceRudp.sprx");
        return Proto::RUDP_ERROR_NOT_INITIALIZED;
    }
    u64 a[6]{(u64)args...};
    return f(a[0], a[1], a[2], a[3], a[4], a[5]);
}

bool UseSony() {
    std::scoped_lock lock{g_mutex};
    return g_use_sony;
}

s32 PS4_SYSV_ABI ChoiceInit(void* pool, u64 size) {
    const s32 r = Call(g_sony.init, pool, size);
    if (r < 0) {
        return r;
    }
    sceRudpInit(pool, size); // ours takes no memory from the pool
    std::scoped_lock lock{g_mutex};
    g_contexts.clear();
    return r;
}

s32 PS4_SYSV_ABI ChoiceEnd() {
    sceRudpEnd();
    {
        std::scoped_lock lock{g_mutex};
        g_contexts.clear();
    }
    return Call(g_sony.end);
}

s32 PS4_SYSV_ABI ChoiceSetEventHandler(void* handler, void* arg) {
    sceRudpSetEventHandler(handler, arg);
    return Call(g_sony.set_event_handler, handler, arg);
}

s32 PS4_SYSV_ABI ChoiceIoThread(u32 stack_size, u32 priority) {
    sceRudpEnableInternalIOThread(stack_size, priority);
    return Call(g_sony.io_thread, stack_size, priority);
}

s32 PS4_SYSV_ABI ChoiceIoThread2(u32 stack_size, u32 priority, u64 affinity) {
    sceRudpEnableInternalIOThread2(stack_size, priority, affinity);
    return Call(g_sony.io_thread2, stack_size, priority, affinity);
}

s32 PS4_SYSV_ABI ChoiceCreateContext(void* handler, void* arg, s32* ctx_id) {
    bool sony;
    {
        std::scoped_lock lock{g_mutex};
        if (g_contexts.empty()) {
            g_use_sony = !Np::GodzillaMods::EverybodySpeaksOpenRudp();
            LOG_INFO(Lib_Rudp, "this match uses {}",
                     g_use_sony ? "Sony's libSceRudp (not everybody knows ours)"
                                : "our own sceRudp");
        }
        sony = g_use_sony;
    }
    const s32 r = sony ? Call(g_sony.create, handler, arg, ctx_id)
                       : sceRudpCreateContext(handler, arg, ctx_id);
    if (r >= 0 && ctx_id != nullptr) {
        std::scoped_lock lock{g_mutex};
        g_contexts.insert(*ctx_id);
    }
    return r;
}

s32 PS4_SYSV_ABI ChoiceTerminate(s32 ctx_id, u64 more) {
    const s32 r = UseSony() ? Call(g_sony.terminate, ctx_id, more) : sceRudpTerminate(ctx_id);
    std::scoped_lock lock{g_mutex};
    g_contexts.erase(ctx_id);
    return r;
}

s32 PS4_SYSV_ABI ChoiceSetOption(s32 ctx_id, s32 option, const void* value, u64 len) {
    return UseSony() ? Call(g_sony.set_option, ctx_id, option, value, len)
                     : sceRudpSetOption(ctx_id, option, value, len);
}

s32 PS4_SYSV_ABI ChoiceGetOption(s32 ctx_id, s32 option, void* value, u64 len) {
    return UseSony() ? Call(g_sony.get_option, ctx_id, option, value, len)
                     : sceRudpGetOption(ctx_id, option, value, len);
}

s32 PS4_SYSV_ABI ChoiceBind(s32 ctx_id, s32 soc, u16 vport, u8 mux_mode) {
    return UseSony() ? Call(g_sony.bind, ctx_id, soc, vport, mux_mode)
                     : sceRudpBind(ctx_id, soc, vport, mux_mode);
}

s32 PS4_SYSV_ABI ChoiceInitiate(s32 ctx_id, const Net::OrbisNetSockaddr* to, u32 tolen, u16 vport) {
    return UseSony() ? Call(g_sony.initiate, ctx_id, to, tolen, vport)
                     : sceRudpInitiate(ctx_id, to, tolen, vport);
}

s32 PS4_SYSV_ABI ChoiceWrite(s32 ctx_id, const void* data, u64 len, u8 flags) {
    return UseSony() ? Call(g_sony.write, ctx_id, data, len, flags)
                     : sceRudpWrite(ctx_id, data, len, flags);
}

s32 PS4_SYSV_ABI ChoiceRead(s32 ctx_id, void* data, u64 len, u8 flags, void* read_info) {
    return UseSony() ? Call(g_sony.read, ctx_id, data, len, flags, read_info)
                     : sceRudpRead(ctx_id, data, len, flags, read_info);
}

s32 PS4_SYSV_ABI ChoiceGetSizeReadable(s32 ctx_id) {
    return UseSony() ? Call(g_sony.size_readable, ctx_id) : sceRudpGetSizeReadable(ctx_id);
}

s32 PS4_SYSV_ABI ChoiceGetNumberOfPacketsToRead(s32 ctx_id) {
    return UseSony() ? Call(g_sony.packets_to_read, ctx_id)
                     : sceRudpGetNumberOfPacketsToRead(ctx_id);
}

s32 PS4_SYSV_ABI ChoiceGetSizeWritable(s32 ctx_id) {
    return UseSony() ? Call(g_sony.size_writable, ctx_id) : sceRudpGetSizeWritable(ctx_id);
}

s32 PS4_SYSV_ABI ChoiceFlush(s32 ctx_id) {
    return UseSony() ? Call(g_sony.flush, ctx_id) : sceRudpFlush(ctx_id);
}

s32 PS4_SYSV_ABI ChoiceNetFlush() {
    return UseSony() ? Call(g_sony.net_flush) : sceRudpNetFlush();
}

s32 PS4_SYSV_ABI ChoiceNetReceived(s32 soc, const u8* data, u64 len,
                                   const Net::OrbisNetSockaddr* from, u32 fromlen) {
    return UseSony() ? Call(g_sony.net_received, soc, data, len, from, fromlen)
                     : sceRudpNetReceived(soc, data, len, from, fromlen);
}

s32 PS4_SYSV_ABI ChoiceProcessEvents(u32 timeout_usec) {
    return UseSony() ? Call(g_sony.process_events, timeout_usec)
                     : sceRudpProcessEvents(timeout_usec);
}

} // namespace

void SetSonyLibrary(const std::function<void*(const char* nid)>& find) {
    const auto get = [&](SonyCall& f, const char* nid) {
        f = reinterpret_cast<SonyCall>(find(nid));
        if (f == nullptr) {
            LOG_WARNING(Lib_Rudp, "libSceRudp.sprx has no {}", nid);
        }
    };
    get(g_sony.init, "amuBfI-AQc4");
    get(g_sony.end, "3hBvwqEwqj8");
    get(g_sony.set_event_handler, "SUEVes8gvmw");
    get(g_sony.io_thread, "6PBNpsgyaxw");
    get(g_sony.io_thread2, "fJ51weR1WAI");
    get(g_sony.create, "CAbbX6BuQZ0");
    get(g_sony.set_option, "0yzYdZf0IwE");
    get(g_sony.get_option, "mCQIhSmCP6o");
    get(g_sony.bind, "l4SLBpKUDK4");
    get(g_sony.initiate, "szEVu+edXV4");
    get(g_sony.write, "KaPL3fbTLCA");
    get(g_sony.read, "rZqWV3eXgOA");
    get(g_sony.size_readable, "sAZqO2+5Qqo");
    get(g_sony.packets_to_read, "Px0miD2LuW0");
    get(g_sony.size_writable, "fRc1ahQppR4");
    get(g_sony.flush, "Ms0cLK8sTtE");
    get(g_sony.terminate, "OMYRTU0uc4w");
    get(g_sony.net_flush, "+BJ9svDmjYs");
    get(g_sony.net_received, "vPzJldDSxXc");
    get(g_sony.process_events, "9U9m1YH0ScQ");
}

void RegisterChoice(Core::Loader::SymbolsResolver* sym) {
    LIB_FUNCTION("amuBfI-AQc4", "libSceRudp", 1, "libSceRudp", ChoiceInit);
    LIB_FUNCTION("3hBvwqEwqj8", "libSceRudp", 1, "libSceRudp", ChoiceEnd);
    LIB_FUNCTION("SUEVes8gvmw", "libSceRudp", 1, "libSceRudp", ChoiceSetEventHandler);
    LIB_FUNCTION("6PBNpsgyaxw", "libSceRudp", 1, "libSceRudp", ChoiceIoThread);
    LIB_FUNCTION("fJ51weR1WAI", "libSceRudp", 1, "libSceRudp", ChoiceIoThread2);
    LIB_FUNCTION("CAbbX6BuQZ0", "libSceRudp", 1, "libSceRudp", ChoiceCreateContext);
    LIB_FUNCTION("0yzYdZf0IwE", "libSceRudp", 1, "libSceRudp", ChoiceSetOption);
    LIB_FUNCTION("mCQIhSmCP6o", "libSceRudp", 1, "libSceRudp", ChoiceGetOption);
    LIB_FUNCTION("l4SLBpKUDK4", "libSceRudp", 1, "libSceRudp", ChoiceBind);
    LIB_FUNCTION("szEVu+edXV4", "libSceRudp", 1, "libSceRudp", ChoiceInitiate);
    LIB_FUNCTION("KaPL3fbTLCA", "libSceRudp", 1, "libSceRudp", ChoiceWrite);
    LIB_FUNCTION("rZqWV3eXgOA", "libSceRudp", 1, "libSceRudp", ChoiceRead);
    LIB_FUNCTION("sAZqO2+5Qqo", "libSceRudp", 1, "libSceRudp", ChoiceGetSizeReadable);
    LIB_FUNCTION("Px0miD2LuW0", "libSceRudp", 1, "libSceRudp", ChoiceGetNumberOfPacketsToRead);
    LIB_FUNCTION("fRc1ahQppR4", "libSceRudp", 1, "libSceRudp", ChoiceGetSizeWritable);
    LIB_FUNCTION("Ms0cLK8sTtE", "libSceRudp", 1, "libSceRudp", ChoiceFlush);
    LIB_FUNCTION("OMYRTU0uc4w", "libSceRudp", 1, "libSceRudp", ChoiceTerminate);
    LIB_FUNCTION("+BJ9svDmjYs", "libSceRudp", 1, "libSceRudp", ChoiceNetFlush);
    LIB_FUNCTION("vPzJldDSxXc", "libSceRudp", 1, "libSceRudp", ChoiceNetReceived);
    LIB_FUNCTION("9U9m1YH0ScQ", "libSceRudp", 1, "libSceRudp", ChoiceProcessEvents);
}

} // namespace Libraries::Rudp
