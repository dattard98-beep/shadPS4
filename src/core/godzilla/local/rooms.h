// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// The game's rooms (the libSceNpMatching2 calls it makes) over ShadNet's protocol, as shadPS4 does
// it in src/core/libraries/np/np_matching2 and src/shadnet/shadnet.proto. GPL-2.0-or-later. Without
// libraries. The owner clears and locks it, sends what it asks for, gives it the answers and calls
// the game's callbacks (NextEvent, Fire) without the lock. It has `bool RoomsSend(u16 command, u32
// number, const u8* message, u32 bytes);`  and `void RoomsReach(const char* name, u32 addr, u16
// port); void RoomsForget(const char* name);` for link.h.
#pragma once

bool RoomsSend(u16 command, u32 number, const u8* message, u32 bytes);
void RoomsReach(const char* name, u32 addr, u16 port);
void RoomsForget(const char* name);

// ---- the game's structures (np_types2.h)
struct GNpId {
    char name[16];
    u8 rest[20];
};
struct GInt {
    u16 id;
    u8 pad[2];
    u32 value;
};
struct GBin {
    u16 id;
    u8 pad[6];
    const u8* data;
    u64 bytes;
};
struct GDatedBin {
    u64 updated;
    GBin bin;
};
struct GRoomBin {
    u64 updated;
    u16 member;
    u8 pad[6];
    GBin bin;
};
struct GGroup {
    u8 id, passworded, labeled, pad, label[8];
    u32 slots, members;
};
struct GGroupInfo {
    u8 id, passworded, pad[2];
    u32 slots, members;
};
struct GWorld {
    GWorld* next;
    u32 id, lobbies, most_in_lobbies, in_lobbies, rooms, in_rooms, pad;
};
struct GWorlds {
    GWorld* first;
    u64 count;
};
struct GRoom {
    u16 slots_public, slots_private, open_public, open_private, slots, server;
    u32 world;
    u64 lobby, room, password_slots, joined_slots;
    GGroup* group;
    u64 groups;
    u32 flags, pad;
    GRoomBin* bin;
    u64 bins;
};
struct GFound {
    GFound* next;
    u16 slots, members;
    u32 flags;
    u16 server, pad;
    u32 world;
    u64 lobby, room, password_slots, joined_slots;
    u16 slots_public, slots_private, open_public, open_private;
    GNpId* owner;
    GGroupInfo* group;
    u64 groups;
    GInt* ints;
    u64 int_count;
    GBin* search_bins;
    u64 search_bin_count;
    GBin* bins;
    u64 bin_count;
};
struct GFoundList {
    u32 start, total, results, pad;
    GFound* first;
};
struct GMember {
    GMember* next;
    u64 joined;
    GNpId name;
    u8 pad[4];
    u16 id;
    u8 team, nat;
    u32 flags;
    GGroup* group;
    GDatedBin* bin;
    u64 bins;
};
struct GJoined {
    const GRoom* room;
    GMember* first;
    u64 members;
    GMember *me, *owner;
};
struct GMemberUpdate {
    GMember* member;
    u8 cause, pad[7], option[24];
};
struct GMemberData {
    GMember* member;
    u32 *flags, *flags_before;
    u8* team;
    GDatedBin** bin;
    u64 bins;
};
struct GRoomData {
    GRoom* room;
    u32 *flags, *flags_before;
    u64 *password_slots, *password_slots_before;
    GGroup** group;
    u64 groups;
    GRoomBin** bin;
    u64 bins;
};
struct GRoomEnd {
    u8 cause, pad[3];
    s32 error;
    u8 option[24];
};
struct GOption {
    void* callback;
    void* arg;
    u32 timeout;
    u16 app;
    u8 pad[2];
};
struct GSignal {
    u8 type, flag;
    u16 member;
    u8 pad[4];
};
struct GGroupConfig {
    u32 slots;
    u8 labeled, label[8], passworded, pad[2];
};
struct GCreate {
    u16 slots;
    u8 team, pad[5];
    u32 flags, world;
    u64 lobby;
    const u8* password;
    const u64* password_slots;
    const GGroupConfig* group;
    u64 groups;
    const u8* join_label;
    const char (*allowed)[20];
    u64 alloweds;
    const char (*blocked)[20];
    u64 blockeds;
    const GBin* bin;
    u64 bins;
    const GInt* ints;
    u64 int_count;
    const GBin* search_bin;
    u64 search_bins;
    const GBin* outer_bin;
    u64 outer_bins;
    const GBin* member_bin;
    u64 member_bins;
    const GSignal* signal;
};
struct GJoin {
    u64 room;
    const u8 *password, *label;
    const GBin* member_bin;
    u64 member_bins;
    u8 option[24];
    u8 team, pad[3];
    u32 flags;
    const char (*blocked)[20];
    u64 blockeds;
};
struct GIntFilter {
    u8 op, pad[7];
    GInt with;
};
struct GBinFilter {
    u8 op, pad[7];
    GBin with;
};
struct GSearch {
    s32 option;
    u32 world;
    u64 lobby;
    u32 start, most, flags_filter, flags;
    const GIntFilter* ints;
    u64 int_count;
    const GBinFilter* bins;
    u64 bin_count;
    const u16* attribute;
    u64 attributes;
};
struct GSetMember {
    u64 room;
    u16 member;
    u8 team, pad[5];
    u32 flags_filter, flags;
    const GBin* bin;
    u64 bins;
};
struct GSetRoom {
    u64 room;
    u32 flags_filter, flags;
    const GBin* bin;
    u64 bins;
    const void* password_group;
    u64 password_groups;
    const u64* password_slots;
    const u16* ranks;
    u64 rank_count;
};
struct GPing {
    u16 server;
    u8 pad[2];
    u32 world;
    u64 room;
    u32 round_trip;
    u8 rest[20];
};

struct RoomsEvent {
    u32 kind;
    u16 event;
    u8 cause;
    s32 error;
    u32 request;
    u64 room;
    u16 member;
    void *callback, *arg;
    const void* data;
    u8 slot;
};

// ---- protobuf messages
struct ProtoOut {
    u8* to;
    u32 room, size = 0;
    bool full = false;
    ProtoOut(u8* buffer, u32 bytes) : to(buffer), room(bytes) {}
    void Byte(u8 b) {
        if (size < room)
            to[size++] = b;
        else
            full = true;
    }
    void Varint(u64 v) {
        while (v >= 128) {
            Byte(u8(v) | 128);
            v >>= 7;
        }
        Byte(u8(v));
    }
    void Number(u32 field, u64 v) {
        if (v) {
            Varint(field << 3);
            Varint(v);
        }
    }
    void Always(u32 field, u64 v) {
        Varint(field << 3);
        Varint(v);
    }
    void Bytes(u32 field, const void* data, u32 n) {
        Varint(field << 3 | 2);
        Varint(n);
        if (size + n > room) {
            full = true;
            return;
        }
        memcpy(to + size, data, n);
        size += n;
    }
    void Text(u32 field, const char* s, u32 most) {
        u32 n = 0;
        while (n < most && s[n])
            ++n;
        if (n)
            Bytes(field, s, n);
    }
    void Message(u32 field, const ProtoOut& m) {
        if (m.full)
            full = true;
        else
            Bytes(field, m.to, m.size);
    }
};
struct ProtoIn { // goes through the fields; a broken message ends early
    const u8 *at, *end;
    u32 field = 0;
    u64 number = 0;
    const u8* data = nullptr;
    u32 bytes = 0;
    ProtoIn(const u8* p, u32 n) : at(p), end(p + n) {}
    bool Varint(u64* v) {
        *v = 0;
        for (u32 shift = 0; at < end && shift < 64; shift += 7) {
            const u8 b = *at++;
            *v |= u64(b & 127) << shift;
            if (b < 128)
                return true;
        }
        return false;
    }
    bool Next() {
        u64 key, n;
        for (;;) {
            if (at >= end || !Varint(&key))
                return false;
            field = u32(key >> 3);
            number = 0;
            data = nullptr;
            bytes = 0;
            switch (key & 7) {
            case 0:
                return Varint(&number);
            case 2:
                if (!Varint(&n) || n > u64(end - at))
                    return false;
                data = at;
                bytes = u32(n);
                at += n;
                return true;
            case 1:
                if (end - at < 8)
                    return false;
                at += 8;
                break;
            case 5:
                if (end - at < 4)
                    return false;
                at += 4;
                break;
            default:
                return false;
            }
        }
    }
};

struct Rooms {
    static constexpr u32 Members = 8, Bins = 4, BinBytes = 256, Waiting = 16, Slots = 24,
                         SlotBytes = 16384, Events = 64;
    static constexpr u64 SettleTime =
        1000000; // how long shadPS4 waits before it says that a connection is there
    enum : u32 { ContextEvent, RequestEvent, RoomEvent, SignalEvent };
    enum : u16 {
        GetWorlds = 2,
        CreateJoin = 0x101,
        JoinRoom = 0x102,
        LeaveRoom = 0x103,
        Search = 0x106,
        SetRoom = 0x109,
        SetMember = 0x10b,
        PingInfo = 0xe01,
        Joined = 0x1101,
        Left = 0x1102,
        KickedOut = 0x1103,
        Destroyed = 0x1104,
        RoomData = 0x1106,
        MemberData = 0x1107,
        SignalDead = 0x5101,
        SignalOpen = 0x5102,
        Started = 0x6f02,
        Stopped = 0x6f03
    };
    enum : s32 {
        NotInitialized = s32(0x80550c03),
        AlreadyInitialized = s32(0x80550c02),
        ContextMax = s32(0x80550c04),
        AlreadyStarted = s32(0x80550c07),
        NotStarted = s32(0x80550c08),
        BadArgument = s32(0x80550c0a),
        BadContext = s32(0x80550c0b),
        ConnectionClosed = s32(0x80550c1e),
        NotAvailable = s32(0x80550c28),
        ByPeer = s32(0x80550e10),
        ByMyself = s32(0x80550e18),
        BadSignalArgument = s32(0x80550e15)
    };
    static constexpr u16 NetcodeAttribute = 0x52, HostAttribute = 0x53;
    static constexpr u32 NetcodeVersion = 3, HostOpen = 1,
                         HostBlocked = 2; // np_matching2_signaling.h

    struct Bin {
        u16 id;
        u16 member;
        u32 bytes;
        u64 updated;
        u8 data[BinBytes];
    };
    struct Member {
        u8 used, team, nat, owner, bins, open, told;
        u16 id, port;
        u32 flags, addr, round_trip;
        u64 joined, open_since, asked;
        char name[16];
        Bin bin[Bins];
    };
    struct Request {
        u32 number, id;
        u16 event;
        u64 asked;
        void *callback, *arg;
        u64 room;
        GSetMember set;
        bool has_password;
        u64 password_slots;
        u32 bins;
        Bin bin[2];
    };
    struct Slot {
        u8 used;
        u32 size;
        alignas(16) u8 data[SlotBytes];
    };

    u8 ready, context, started;
    void *context_callback, *context_arg, *request_callback, *request_arg, *room_callback,
        *room_arg, *signal_callback, *signal_arg;
    u32 next_request, next_number;
    char own[16];
    u8 host_open; // others reach us directly
    u32 own_addr, local_addr;
    Request waiting[Waiting];
    // the room we are in
    GRoom room; // without its pointers
    u16 me;
    Member member[Members];
    Bin room_bin[2];
    u32 room_bins;
    Slot slot[Slots];
    RoomsEvent event[Events];
    u32 event_first, event_count;
    u8 out[4096];

    static u16 Swap(u32 v) {
        return u16(v >> 8 | v << 8);
    }
    static u32 ReadAddress(const u8* s, u32 n) { // "1.2.3.4", network order
        u32 part = 0, value = 0, result = 0;
        for (u32 i = 0; i <= n; ++i) {
            if (i < n && s[i] >= '0' && s[i] <= '9') {
                value = value * 10 + u32(s[i] - '0');
                continue;
            }
            if (value > 255 || part > 3)
                return 0;
            result |= value << 8 * part++;
            value = 0;
        }
        return part == 4 ? result : 0;
    }
    static void CopyName(char* to, const u8* s, u32 n) {
        memset(to, 0, 16);
        memcpy(to, s, n < 16 ? n : 16);
    }
    static bool SameName(const char* a, const char* b) {
        for (u32 i = 0; i < 16; ++i)
            if (a[i] != b[i])
                return false;
        return true;
    }
    Member* FindMember(u32 id) {
        for (Member& m : member)
            if (m.used && m.id == id)
                return &m;
        return nullptr;
    }

    // ---- what the game is told
    s32 TakeSlot() {
        for (u32 i = 0; i < Slots; ++i)
            if (!slot[i].used) {
                slot[i].used = 1;
                slot[i].size = 0;
                return s32(i);
            }
        return -1;
    }
    template <class T>
    T* New(s32 i, u32 count = 1) { // cleared; null when it does not fit
        Slot& s = slot[i];
        const u32 at = (s.size + 15) & ~15u, bytes = u32(sizeof(T)) * count;
        if (at + bytes > SlotBytes || !count)
            return nullptr;
        s.size = at + bytes;
        memset(s.data + at, 0, bytes);
        return (T*)(s.data + at);
    }
    void Tell(RoomsEvent e, s32 i) {
        if (event_count == Events) {
            if (i >= 0)
                slot[i].used = 0;
            return;
        }
        e.slot = u8(i + 1);
        event[(event_first + event_count++) % Events] = e;
    }
    void TellContext(u16 what, s32 error) {
        Tell({ContextEvent, what, 11, error, 0, 0, 0, context_callback, context_arg, nullptr, 0},
             -1);
    }
    void TellSignal(const Member& m, u16 what, s32 error) {
        Tell({SignalEvent, what, 0, error, 0, room.room, m.id, signal_callback, signal_arg, nullptr,
              0},
             -1);
    }
    bool NextEvent(RoomsEvent* e) {
        if (!event_count)
            return false;
        *e = event[event_first];
        event_first = (event_first + 1) % Events;
        --event_count;
        return true;
    }
    // Without the lock. The data is given back with Done, with it.
    static void Fire(const RoomsEvent& e, u16 context_id) {
        if (!e.callback)
            return;
        switch (e.kind) {
        case ContextEvent:
            ((void (*)(u16, u16, u8, s32, void*))e.callback)(context_id, e.event, e.cause, e.error,
                                                             e.arg);
            break;
        case RequestEvent:
            ((void (*)(u16, u32, u16, s32, const void*, void*))e.callback)(
                context_id, e.request, e.event, e.error, e.data, e.arg);
            break;
        case RoomEvent:
            ((void (*)(u16, u64, u16, const void*, void*))e.callback)(context_id, e.room, e.event,
                                                                      e.data, e.arg);
            break;
        case SignalEvent:
            ((void (*)(u16, u64, u16, u16, s32, void*))e.callback)(context_id, e.room, e.member,
                                                                   e.event, e.error, e.arg);
            break;
        }
    }
    void Done(const RoomsEvent& e) {
        if (e.slot)
            slot[e.slot - 1].used = 0;
    }

    GMember* MakeMember(s32 i, const Member& m, GMember* to = nullptr) {
        GMember* g = to ? to : New<GMember>(i);
        if (!g)
            return nullptr;
        g->joined = m.joined;
        memcpy(g->name.name, m.name, 16);
        g->id = m.id;
        g->team = m.team;
        g->nat = m.nat;
        g->flags = m.flags;
        g->bin = New<GDatedBin>(i, m.bins);
        g->bins = g->bin ? m.bins : 0;
        for (u32 k = 0; k < g->bins; ++k)
            MakeBin(i, &g->bin[k].bin, m.bin[k]), g->bin[k].updated = m.bin[k].updated;
        return g;
    }
    void MakeBin(s32 i, GBin* to, const Bin& b) {
        to->id = b.id;
        u8* d = New<u8>(i, b.bytes);
        if (d)
            memcpy(d, b.data, b.bytes);
        to->data = d;
        to->bytes = d ? b.bytes : 0;
    }
    GRoom* MakeRoom(s32 i) {
        GRoom* g = New<GRoom>(i);
        if (!g)
            return nullptr;
        *g = room;
        g->bin = New<GRoomBin>(i, room_bins);
        g->bins = g->bin ? room_bins : 0;
        for (u32 k = 0; k < g->bins; ++k) {
            MakeBin(i, &g->bin[k].bin, room_bin[k]);
            g->bin[k].updated = room_bin[k].updated;
            g->bin[k].member = room_bin[k].member;
        }
        return g;
    }

    // ---- reading ShadNet's messages
    static bool ReadBin(const u8* p, u32 n, Bin* b) {
        ProtoIn in(p, n);
        b->id = 0;
        b->member = 0;
        b->bytes = 0;
        b->updated = 0;
        while (in.Next()) {
            if (in.field == 1)
                b->id = u16(in.number);
            if (in.field == 2 && in.data) {
                b->bytes = in.bytes < BinBytes ? in.bytes : BinBytes;
                memcpy(b->data, in.data, b->bytes);
            }
            if (in.field == 3)
                b->updated = in.number;
            if (in.field == 4)
                b->member = u16(in.number);
        }
        return b->id != 0;
    }
    static void KeepBin(Bin* list, u32* count, u32 most, const Bin& b) {
        for (u32 i = 0; i < *count; ++i)
            if (list[i].id == b.id) {
                list[i] = b;
                return;
            }
        if (*count < most)
            list[(*count)++] = b;
    }
    static void ReadMember(const u8* p, u32 n, Member* m) {
        ProtoIn in(p, n);
        memset(m, 0, sizeof(*m));
        u32 bins = 0;
        while (in.Next())
            switch (in.field) {
            case 1:
                if (in.data)
                    CopyName(m->name, in.data, in.bytes);
                break;
            case 2:
                m->id = u16(in.number);
                break;
            case 3:
                m->team = u8(in.number);
                break;
            case 4:
                m->owner = in.number != 0;
                break;
            case 6: {
                Bin b;
                if (in.data && ReadBin(in.data, in.bytes, &b))
                    KeepBin(m->bin, &bins, Bins, b);
                break;
            }
            case 7:
                m->joined = in.number;
                break;
            case 8:
                m->nat = u8(in.number);
                break;
            case 9:
                m->flags = u32(in.number);
                break;
            case 10:
                if (in.data)
                    m->addr = ReadAddress(in.data, in.bytes);
                break;
            case 11:
                m->port = Swap(u32(in.number) & 0xffff);
                break;
            }
        m->bins = u8(bins);
        m->used = m->id != 0;
    }
    void Contact(Member& m) {
        if (m.id == me)
            return;
        if (m.addr && m.port) {
            RoomsReach(m.name, m.addr, m.port);
            return;
        }
        ProtoOut o(out, sizeof(out)); // the server has to be asked
        o.Text(1, m.name, 16);
        RoomsSend(105, 0, out, o.size);
    }
    void EndRoom(s32 error) {
        for (Member& m : member) {
            if (!m.used || m.id == me)
                continue;
            if (error && m.told)
                TellSignal(m, SignalDead, error);
            RoomsForget(m.name);
        }
        memset(member, 0, sizeof(member));
        memset(&room, 0, sizeof(room));
        room_bins = 0;
        me = 0;
    }
    const void* OnRoomReply(s32 i, const u8* p, u32 n, u32 details) {
        ProtoIn in(p, n);
        while (in.Next())
            if (in.field == details && in.data)
                break;
        if (in.field != details || !in.data)
            return nullptr;
        EndRoom(0);
        ProtoIn d(in.data, in.bytes);
        u32 owner = 0, count = 0;
        while (d.Next()) {
            if (d.field == 1 && d.data) {
                ProtoIn r(d.data, d.bytes);
                while (r.Next())
                    switch (r.field) {
                    case 1:
                        room.slots_public = u16(r.number);
                        break;
                    case 2:
                        room.slots_private = u16(r.number);
                        break;
                    case 3:
                        room.open_public = u16(r.number);
                        break;
                    case 4:
                        room.open_private = u16(r.number);
                        break;
                    case 5:
                        room.slots = u16(r.number);
                        break;
                    case 6:
                        room.server = u16(r.number);
                        break;
                    case 7:
                        room.world = u32(r.number);
                        break;
                    case 8:
                        room.lobby = u32(r.number);
                        break;
                    case 9:
                        room.room = r.number;
                        break;
                    case 10:
                        room.password_slots = r.number;
                        break;
                    case 11:
                        room.joined_slots = u32(r.number);
                        break;
                    case 13:
                        room.flags = u32(r.number);
                        break;
                    case 14: {
                        Bin b;
                        if (r.data && ReadBin(r.data, r.bytes, &b))
                            KeepBin(room_bin, &room_bins, 2, b);
                        break;
                    }
                    }
            }
            if (d.field == 2 && d.data && count < Members) {
                ReadMember(d.data, d.bytes, &member[count]);
                count += member[count].used;
            }
            if (d.field == 3)
                me = u16(d.number);
            if (d.field == 4)
                owner = u32(d.number);
        }
        if (!room.room || !me) {
            EndRoom(0);
            return nullptr;
        }
        GJoined* g = New<GJoined>(i);
        g->room = MakeRoom(i);
        g->first = New<GMember>(i, count);
        g->members = count;
        for (u32 k = 0; k < count; ++k) {
            GMember* m = &g->first[k];
            MakeMember(i, member[k], m);
            if (member[k].owner)
                m->flags |= 0x80000000;
            m->next = k + 1 < count ? m + 1 : nullptr;
            if (m->id == me)
                g->me = m;
            if (m->id == owner)
                g->owner = m;
        }
        return g;
    }
    const void* OnFound(s32 i, const u8* p, u32 n) {
        GFoundList* g = New<GFoundList>(i);
        GFound** link = &g->first;
        ProtoIn in(p, n);
        while (in.Next()) {
            if (in.field == 2)
                g->start = u32(in.number);
            if (in.field == 3)
                g->total = u32(in.number);
            if (in.field == 4)
                g->results = u32(in.number);
            if (in.field != 1 || !in.data || slot[i].size > SlotBytes - 2048)
                continue;
            u32 ints = 0, bins[2] = {};
            ProtoIn c(in.data, in.bytes);
            char owner[16] = {};
            while (c.Next()) {
                if (c.field == 15)
                    ++ints;
                if (c.field == 16)
                    ++bins[0];
                if (c.field == 17)
                    ++bins[1];
                if (c.field == 18 && c.data)
                    CopyName(owner, c.data, c.bytes);
            }
            if (SameName(owner, own))
                continue; // left over from a crash of ours
            GFound* f = New<GFound>(i);
            if (!f)
                break;
            f->ints = New<GInt>(i, ints);
            f->search_bins = New<GBin>(i, bins[0]);
            f->bins = New<GBin>(i, bins[1]);
            if (owner[0] && (f->owner = New<GNpId>(i)))
                memcpy(f->owner->name, owner, 16);
            ProtoIn r(in.data, in.bytes);
            while (r.Next())
                switch (r.field) {
                case 1:
                    f->slots = u16(r.number);
                    break;
                case 2:
                    f->members = u16(r.number);
                    break;
                case 3:
                    f->flags = u32(r.number);
                    break;
                case 4:
                    f->server = u16(r.number);
                    break;
                case 5:
                    f->world = u32(r.number);
                    break;
                case 6:
                    f->lobby = r.number;
                    break;
                case 7:
                    f->room = r.number;
                    break;
                case 8:
                    f->password_slots = r.number;
                    break;
                case 9:
                    f->joined_slots = r.number;
                    break;
                case 10:
                    f->slots_public = u16(r.number);
                    break;
                case 11:
                    f->slots_private = u16(r.number);
                    break;
                case 12:
                    f->open_public = u16(r.number);
                    break;
                case 13:
                    f->open_private = u16(r.number);
                    break;
                case 15: {
                    if (!r.data || !f->ints)
                        break;
                    ProtoIn a(r.data, r.bytes);
                    u32 id = 0, value = 0;
                    while (a.Next()) {
                        if (a.field == 1)
                            id = u32(a.number);
                        if (a.field == 2)
                            value = u32(a.number);
                    }
                    if (id != HostAttribute &&
                        id != NetcodeAttribute) { // ours, the game does not know them
                        GInt& g_int = f->ints[f->int_count++];
                        g_int.id = u16(id);
                        g_int.value = value;
                    }
                    break;
                }
                case 16:
                case 17: {
                    Bin b;
                    GBin* to = r.field == 16 ? f->search_bins : f->bins;
                    u64& count = r.field == 16 ? f->search_bin_count : f->bin_count;
                    if (r.data && to && ReadBin(r.data, r.bytes, &b))
                        MakeBin(i, &to[count++], b);
                    break;
                }
                }
            if (!f->int_count)
                f->ints = nullptr;
            *link = f;
            link = &f->next;
        }
        return g;
    }
    static s32 GameError(u8 e) {
        switch (e) {
        case 0:
            return 0;
        case 1:
        case 2:
        case 3:
            return s32(0x80550d01);
        case 4:
            return s32(0x80550d03);
        case 14:
            return s32(0x80550d13);
        case 15:
            return AlreadyJoinedError;
        case 16:
            return s32(0x80550d19);
        case 17:
            return s32(0x80550d17);
        case 18:
            return NoPasswordError;
        case 19:
        case 21:
        case 22:
            return s32(0x80550d29);
        case 20:
            return s32(0x80550d1b);
        case 23:
            return s32(0x80550d07);
        case 27:
            return s32(0x80550d08);
        default:
            return s32(0x80550d05);
        }
    }
    static constexpr s32 AlreadyJoinedError = s32(0x80550d30), NoPasswordError = s32(0x80550d2b);

    // An answer of the server: its error, and the message behind it.
    void OnReply(u16 command, u32 number, u8 error, const u8* p, u32 n) {
        if (command == 105) { // where a player is
            if (error)
                return;
            ProtoIn in(p, n);
            char name[16] = {};
            u32 addr = 0, port = 0;
            while (in.Next()) {
                if (in.field == 1 && in.data)
                    CopyName(name, in.data, in.bytes);
                if (in.field == 2 && in.data)
                    addr = ReadAddress(in.data, in.bytes);
                if (in.field == 3)
                    port = u32(in.number);
            }
            for (Member& m : member) {
                if (!m.used || m.id == me || !SameName(m.name, name) || !addr || !port)
                    continue;
                m.addr = addr;
                m.port = Swap(port);
                Contact(m);
            }
            return;
        }
        Request* q = nullptr;
        for (Request& w : waiting)
            if (w.event && w.number == number)
                q = &w;
        if (!q)
            return;
        Answer(*q, GameError(error), p, n);
    }
    void Answer(Request& q, s32 error, const u8* p, u32 n) {
        const u16 what = q.event;
        q.event = 0;
        if (what == Started || what == Stopped) {
            TellContext(what, error);
            return;
        }
        const void* data = nullptr;
        s32 i = -1;
        const bool with_data = !error && what != SetMember && what != SetRoom;
        if (with_data) {
            i = TakeSlot();
            if (i < 0)
                error = s32(0x80550c01);
            else if (what == CreateJoin)
                data = OnRoomReply(i, p, n, 9);
            else if (what == JoinRoom)
                data = OnRoomReply(i, p, n, 6);
            else if (what == Search)
                data = OnFound(i, p, n);
            else if (what == LeaveRoom) {
                if (room.room == q.room)
                    EndRoom(ByMyself);
                u64* id = New<u64>(i);
                *id = q.room;
                data = id;
            } else if (what == GetWorlds)
                data = OnWorlds(i, p, n);
            if (!error && !data)
                error = s32(0x80550d05); // a broken answer must not look like a room
        }
        Tell({RequestEvent, what, 0, error, q.id, 0, 0, q.callback, q.arg, data, 0}, i);
        if (error)
            return;
        if (what == CreateJoin || what == JoinRoom)
            for (Member& m : member)
                if (m.used)
                    Contact(m);
        // The server does not tell ourselves of our own change, the console does.
        if (what == SetRoom && q.room == room.room) {
            const u32 filter = q.set.flags_filter & ~0x20000000u;
            ChangedRoom((room.flags & ~filter) | (q.set.flags & filter),
                        q.has_password ? &q.password_slots : nullptr, q.bin, q.bins);
        }
        if (what == SetMember)
            if (Member* m = FindMember(q.set.member)) {
                const u32 filter = q.set.flags_filter & 0x7fffffff, before = m->flags;
                m->team = q.set.team;
                m->flags = (m->flags & ~filter) | (q.set.flags & filter);
                Changed(*m, before, q.bin, q.bins, 4);
            }
    }
    const void* OnWorlds(s32 i, const u8* p, u32 n) {
        GWorlds* g = New<GWorlds>(i);
        GWorld** link = &g->first;
        ProtoIn in(p, n);
        while (in.Next()) {
            if (in.field != 1 || !in.data)
                continue;
            GWorld* w = New<GWorld>(i);
            if (!w)
                break;
            ProtoIn r(in.data, in.bytes);
            while (r.Next())
                if (r.field >= 1 && r.field <= 6)
                    (&w->id)[r.field - 1] = u32(r.number);
            *link = w;
            link = &w->next;
            ++g->count;
        }
        return g;
    }
    void Changed(Member& m, u32 flags_before, const Bin* changed, u32 count, u8 cause) {
        (void)cause;
        u32 bins = m.bins;
        for (u32 k = 0; k < count; ++k)
            KeepBin(m.bin, &bins, Bins, changed[k]);
        m.bins = u8(bins);
        const s32 i = TakeSlot();
        if (i < 0)
            return;
        GMemberData* g = New<GMemberData>(i);
        g->member = MakeMember(i, m);
        g->flags = New<u32>(i);
        g->flags_before = New<u32>(i);
        g->team = New<u8>(i);
        *g->flags = m.flags;
        *g->flags_before = flags_before;
        *g->team = m.team;
        g->bin = New<GDatedBin*>(i, count);
        for (u32 k = 0; k < count && g->bin; ++k)
            for (u32 b = 0; b < g->member->bins; ++b)
                if (g->member->bin[b].bin.id == changed[k].id)
                    g->bin[g->bins++] = &g->member->bin[b];
        if (!g->bins)
            g->bin = nullptr;
        Tell({RoomEvent, MemberData, 0, 0, 0, room.room, 0, room_callback, room_arg, g, 0}, i);
    }
    // NotifyRoomEvent
    void OnRoomEvent(const u8* p, u32 n) {
        ProtoIn in(p, n);
        u64 id = 0, password_slots = 0;
        u32 what = 0, flags = 0, bins = 0;
        u8 cause = 0;
        s32 error = 0;
        bool has_password = false;
        Member m;
        memset(&m, 0, sizeof(m));
        Bin bin[2];
        while (in.Next())
            switch (in.field) {
            case 2:
                id = in.number;
                break;
            case 3:
                what = u32(in.number);
                break;
            case 4:
                cause = u8(in.number);
                break;
            case 5:
                error = s32(in.number);
                break;
            case 6:
                if (in.data)
                    ReadMember(in.data, in.bytes, &m);
                break;
            case 7: {
                Bin b;
                if (in.data && ReadBin(in.data, in.bytes, &b))
                    KeepBin(bin, &bins, 2, b);
                break;
            }
            case 8:
                flags = u32(in.number);
                break;
            case 9:
                has_password = in.number != 0;
                break;
            case 10:
                password_slots = in.number;
                break;
            }
        if (!room.room || id != room.room)
            return;
        if (what == Joined && m.used) {
            Member* to = FindMember(m.id);
            for (Member& o : member)
                if (!to && !o.used)
                    to = &o;
            const s32 i = to ? TakeSlot() : -1;
            if (i < 0)
                return;
            *to = m;
            GMemberUpdate* g = New<GMemberUpdate>(i);
            g->member = MakeMember(i, m);
            g->cause = cause;
            Tell({RoomEvent, Joined, 0, 0, 0, id, 0, room_callback, room_arg, g, 0}, i);
            Contact(*to);
        } else if (what == Left) {
            Member* gone = FindMember(m.id);
            if (!gone)
                return;
            const s32 i = TakeSlot();
            if (gone->id != me)
                TellSignal(*gone, SignalDead, ByPeer);
            RoomsForget(gone->name);
            if (i >= 0) {
                GMemberUpdate* g = New<GMemberUpdate>(i);
                g->member = MakeMember(i, *gone);
                g->cause = cause;
                Tell({RoomEvent, Left, 0, 0, 0, id, 0, room_callback, room_arg, g, 0}, i);
            }
            gone->used = 0;
        } else if (what == MemberData) {
            Member* to = FindMember(m.id);
            if (!to)
                return;
            const u32 before = to->flags;
            to->team = m.team;
            to->flags = m.flags;
            Changed(*to, before, m.bin, m.bins, cause);
        } else if (what == KickedOut || what == Destroyed) {
            const s32 i = TakeSlot();
            if (i < 0)
                return;
            GRoomEnd* g = New<GRoomEnd>(i);
            g->cause = cause;
            g->error = error;
            EndRoom(ByMyself);
            Tell({RoomEvent, u16(what), 0, 0, 0, id, 0, room_callback, room_arg, g, 0}, i);
        } else if (what == RoomData) {
            ChangedRoom(flags, has_password ? &password_slots : nullptr, bin, bins);
        }
    }
    void ChangedRoom(u32 flags, const u64* password_slots, const Bin* bin, u32 bins) {
        const s32 i = TakeSlot();
        if (i < 0)
            return;
        GRoomData* g = New<GRoomData>(i);
        g->flags = New<u32>(i);
        g->flags_before = New<u32>(i);
        g->password_slots = New<u64>(i);
        g->password_slots_before = New<u64>(i);
        *g->flags_before = room.flags;
        *g->password_slots_before = room.password_slots;
        room.flags = flags;
        if (password_slots)
            room.password_slots = *password_slots;
        *g->flags = room.flags;
        *g->password_slots = room.password_slots;
        for (u32 k = 0; k < bins; ++k)
            KeepBin(room_bin, &room_bins, 2, bin[k]);
        g->room = MakeRoom(i);
        g->bin = New<GRoomBin*>(i, bins);
        for (u32 k = 0; k < bins && g->bin; ++k)
            for (u32 b = 0; b < g->room->bins; ++b)
                if (g->room->bin[b].bin.id == bin[k].id)
                    g->bin[g->bins++] = &g->room->bin[b];
        if (!g->bins)
            g->bin = nullptr;
        Tell({RoomEvent, RoomData, 0, 0, 0, room.room, 0, room_callback, room_arg, g, 0}, i);
    }
    // The connection to the server is gone. A match goes on without it.
    void OnLost() {
        for (Request& w : waiting)
            if (w.event)
                Answer(w, ConnectionClosed, nullptr, 0);
    }

    // ---- from link.h
    void OnLink(const char* name, bool open, u64 now) {
        for (Member& m : member) {
            if (!m.used || m.id == me || !SameName(m.name, name))
                continue;
            if (open) {
                m.open = 1;
                m.open_since = now;
                continue;
            }
            if (m.told || !m.open)
                TellSignal(m, SignalDead, m.told ? ByPeer : s32(0x80550e11));
            m.open = m.told = 0;
        }
    }
    static constexpr u64 RequestTime =
        20000000; // the server has to answer in; the game asks for the same
    void Tick(u64 now) {
        for (Request& w : waiting) {
            if (!w.event)
                continue;
            if (!w.asked)
                w.asked = now;
            else if (now - w.asked >= RequestTime)
                Answer(w, s32(0x80550c1c), nullptr, 0);
        }
        for (Member& m : member) // the server did not know the address yet
            if (m.used && m.id != me && !(m.addr && m.port) && now - m.asked >= 1000000) {
                m.asked = now;
                Contact(m);
            }
        for (Member& m : member)
            if (m.used && m.open && !m.told && now - m.open_since >= SettleTime) {
                m.told = 1;
                TellSignal(m, SignalOpen, 0);
            }
    }

    // ---- the game's calls
    s32 Initialize() {
        if (ready)
            return AlreadyInitialized;
        ready = 1;
        next_request = 1;
        return 0;
    }
    s32 Terminate() {
        if (!ready)
            return NotInitialized;
        EndRoom(0);
        ready = context = started = 0;
        memset(waiting, 0, sizeof(waiting));
        for (; event_count; --event_count) {
            Done(event[event_first]);
            event_first = (event_first + 1) % Events;
        }
        room_callback = signal_callback = request_callback = nullptr;
        return 0;
    }
    s32 Check(u16 id) const {
        return !ready ? NotInitialized : !context || id != 1 ? BadContext : 0;
    }
    s32 CreateContext(const char* name, u16* id) {
        if (!ready)
            return NotInitialized;
        if (!id)
            return BadArgument;
        if (context)
            return ContextMax;
        memset(own, 0, 16);
        for (u32 i = 0; i < 16 && name[i]; ++i)
            own[i] = name[i];
        context = 1;
        *id = 1;
        return 0;
    }
    s32 DestroyContext(u16 id) {
        if (const s32 e = Check(id))
            return e;
        EndRoom(0);
        context = started = 0;
        return 0;
    }
    // A place for a request, or null with nothing changed.
    Request* Ask(u16 what, const GOption* option) {
        for (Request& w : waiting) {
            if (w.event)
                continue;
            memset(&w, 0, sizeof(w));
            w.event = what;
            w.number = 1000 + next_number++;
            w.callback = option && option->callback ? option->callback : request_callback;
            w.arg = option && option->callback ? option->arg : request_arg;
            w.id = what == Started || what == Stopped ? 0 : next_request++;
            return &w;
        }
        return nullptr;
    }
    // Always answers 0 like the console: whether it worked comes with the callback.
    s32 Submit(Request& q, u16 command, const ProtoOut& o) {
        if (o.full)
            Answer(q, BadArgument, nullptr, 0);
        else if (!RoomsSend(command, q.number, out, o.size))
            Answer(q, NotAvailable, nullptr, 0);
        return 0;
    }
    s32 Start(u16 id, bool stop) {
        if (const s32 e = Check(id))
            return e;
        if (!stop && started)
            return AlreadyStarted;
        if (stop && !started)
            return NotStarted;
        Request* q = Ask(stop ? Stopped : Started, nullptr);
        if (!q)
            return NotAvailable;
        started = !stop;
        if (stop)
            EndRoom(ByMyself);
        ProtoOut o(out, sizeof(out));
        o.Number(1, id);
        return Submit(*q, stop ? 106 : 100, o);
    }
    static void PutBin(ProtoOut& o, u32 field, const GBin& b) {
        u8 text[BinBytes + 16];
        ProtoOut m(text, sizeof(text));
        m.Number(1, b.id);
        if (b.data && b.bytes)
            m.Bytes(2, b.data, u32(b.bytes));
        o.Message(field, m);
    }
    static void PutInt(ProtoOut& o, u32 field, u32 id, u32 value) {
        u8 text[16];
        ProtoOut m(text, sizeof(text));
        m.Number(1, id);
        m.Number(2, value);
        o.Message(field, m);
    }
    s32 Worlds(u16 id, const u16* server, const GOption* option, u32* request) {
        if (const s32 e = Check(id))
            return e;
        if (!server || !request)
            return BadArgument;
        Request* q = Ask(GetWorlds, option);
        if (!q)
            return NotAvailable;
        *request = q->id;
        ProtoOut o(out, sizeof(out));
        o.Number(1, *server);
        return Submit(*q, 111, o);
    }
    s32 Create(u16 id, const GCreate* c, const GOption* option, u32* request) {
        if (const s32 e = Check(id))
            return e;
        if (!c || !request)
            return BadArgument;
        Request* q = Ask(CreateJoin, option);
        if (!q)
            return NotAvailable;
        *request = q->id;
        ProtoOut o(out, sizeof(out));
        o.Number(1, q->id);
        o.Number(2, c->slots);
        o.Number(3, c->team);
        o.Number(4, c->world);
        o.Number(5, u32(c->lobby));
        o.Number(6, c->flags);
        o.Number(7, c->groups);
        o.Number(8, c->alloweds);
        o.Number(9, c->blockeds);
        o.Number(10, c->bins);
        bool tagged = false;
        for (u64 i = 0; i < c->int_count; ++i) {
            PutInt(o, 11, c->ints[i].id, c->ints[i].value);
            tagged |= c->ints[i].id == NetcodeAttribute || c->ints[i].id == HostAttribute;
        }
        if (!tagged) {
            PutInt(o, 11, NetcodeAttribute, NetcodeVersion);
            PutInt(o, 11, HostAttribute, host_open ? HostOpen : HostBlocked);
        }
        const struct {
            const GBin* bin;
            u64 count;
        } lists[3] = {
            {c->bin, c->bins}, {c->search_bin, c->search_bins}, {c->outer_bin, c->outer_bins}};
        for (const auto& l : lists)
            for (u64 i = 0; i < l.count; ++i) {
                const u32 a = l.bin[i].id;
                if (a == 0x57 || a == 0x58)
                    PutBin(o, 20, l.bin[i]);
                if (a == 0x55 || a == 0x56)
                    PutBin(o, 13, l.bin[i]);
                if (a == 0x54)
                    PutBin(o, 12, l.bin[i]);
            }
        for (u64 i = 0; i < c->member_bins; ++i)
            PutBin(o, 14, c->member_bin[i]);
        o.Number(15, c->join_label != nullptr);
        o.Number(16, c->password != nullptr);
        if (c->signal) {
            o.Number(17, c->signal->type);
            o.Number(18, c->signal->flag);
            o.Number(19, c->signal->member);
        }
        for (u64 i = 0; c->allowed && i < c->alloweds; ++i)
            o.Text(22, c->allowed[i], 16);
        for (u64 i = 0; c->blocked && i < c->blockeds; ++i)
            o.Text(23, c->blocked[i], 16);
        for (u64 i = 0; c->group && i < c->groups; ++i) {
            u8 text[32];
            ProtoOut m(text, sizeof(text));
            m.Number(1, c->group[i].slots);
            m.Number(2, c->group[i].labeled);
            if (c->group[i].labeled)
                m.Bytes(3, c->group[i].label, 8);
            m.Number(4, c->group[i].passworded);
            o.Message(26, m);
        }
        if (c->password)
            o.Bytes(27, c->password, 8);
        if (c->password_slots) {
            o.Number(28, 1);
            o.Number(29, *c->password_slots);
        }
        if (c->join_label)
            o.Bytes(30, c->join_label, 8);
        return Submit(*q, 101, o);
    }
    s32 Join(u16 id, const GJoin* j, const GOption* option, u32* request) {
        if (const s32 e = Check(id))
            return e;
        if (!j || !request)
            return BadArgument;
        Request* q = Ask(JoinRoom, option);
        if (!q)
            return NotAvailable;
        *request = q->id;
        q->room = j->room;
        ProtoOut o(out, sizeof(out));
        o.Number(1, j->room);
        o.Number(2, q->id);
        o.Number(3, j->team);
        o.Number(4, j->flags);
        o.Number(5, j->blockeds);
        for (u64 i = 0; i < j->member_bins; ++i)
            PutBin(o, 6, j->member_bin[i]);
        o.Number(7, j->password != nullptr);
        o.Number(8, j->label != nullptr);
        for (u64 i = 0; j->blocked && i < j->blockeds; ++i)
            o.Text(10, j->blocked[i], 16);
        return Submit(*q, 102, o);
    }
    s32 Leave(u16 id, const u64* which, const GOption* option, u32* request) {
        if (const s32 e = Check(id))
            return e;
        if (!which || !request)
            return BadArgument;
        Request* q = Ask(LeaveRoom, option);
        if (!q)
            return NotAvailable;
        *request = q->id;
        q->room = *which;
        ProtoOut o(out, sizeof(out));
        o.Number(1, *which);
        o.Number(2, q->id);
        return Submit(*q, 103, o);
    }
    s32 Find(u16 id, const GSearch* f, const GOption* option, u32* request) {
        if (const s32 e = Check(id))
            return e;
        if (!f || !request)
            return BadArgument;
        Request* q = Ask(Search, option);
        if (!q)
            return NotAvailable;
        *request = q->id;
        ProtoOut o(out, sizeof(out));
        o.Number(1, f->world);
        o.Number(2, f->lobby);
        o.Number(3, f->start);
        o.Number(4, f->most);
        o.Number(5, f->flags_filter);
        o.Number(6, f->flags);
        bool tagged = false;
        const auto filter = [&](u32 op, u32 a, u32 v) {
            u8 text[24];
            ProtoOut m(text, sizeof(text));
            m.Number(1, op);
            m.Number(2, a);
            m.Number(3, v);
            o.Message(7, m);
        };
        for (u64 i = 0; i < f->int_count; ++i) {
            filter(f->ints[i].op, f->ints[i].with.id, f->ints[i].with.value);
            tagged |= f->ints[i].with.id == NetcodeAttribute;
        }
        if (!tagged)
            filter(1, NetcodeAttribute,
                   NetcodeVersion); // only players our fights stay the same with
        for (u64 i = 0; i < f->bin_count; ++i) {
            u8 text[BinBytes + 24];
            ProtoOut m(text, sizeof(text));
            const GBin& b = f->bins[i].with;
            m.Number(1, f->bins[i].op);
            m.Number(2, b.id);
            if (b.data && b.bytes)
                m.Bytes(3, b.data, u32(b.bytes));
            o.Message(8, m);
        }
        if (f->attributes) {
            u8 text[128];
            ProtoOut m(text, sizeof(text));
            for (u64 i = 0; i < f->attributes; ++i)
                m.Varint(f->attribute[i]);
            o.Message(9, m);
        }
        return Submit(*q, 104, o);
    }
    s32 SetMemberData(u16 id, const GSetMember* s, const GOption* option, u32* request, u64 date) {
        if (const s32 e = Check(id))
            return e;
        if (!s || !request || (s->bins && !s->bin))
            return BadArgument;
        Request* q = Ask(SetMember, option);
        if (!q)
            return NotAvailable;
        *request = q->id;
        q->set = *s;
        if (!q->set.member)
            q->set.member = me; // 0: the caller
        ProtoOut o(out, sizeof(out));
        o.Number(1, q->id);
        o.Number(2, s->room);
        o.Number(3, q->set.member);
        o.Number(4, s->team);
        o.Number(5, s->flags_filter);
        o.Number(6, s->flags);
        for (u64 i = 0; i < s->bins; ++i) {
            PutBin(o, 7, s->bin[i]);
            KeepSent(*q, s->bin[i], q->set.member, date);
        }
        return Submit(*q, 116, o);
    }
    s32 SetRoomData(u16 id, const GSetRoom* s, const GOption* option, u32* request, u64 date) {
        if (const s32 e = Check(id))
            return e;
        if (!s || !request || (s->bins && !s->bin))
            return BadArgument;
        Request* q = Ask(SetRoom, option);
        if (!q)
            return NotAvailable;
        *request = q->id;
        q->room = s->room;
        q->set.flags_filter = s->flags_filter;
        q->set.flags = s->flags;
        ProtoOut o(out, sizeof(out));
        o.Number(1, q->id);
        o.Number(2, s->room);
        o.Number(3, s->flags_filter);
        o.Number(4, s->flags);
        for (u64 i = 0; i < s->bins; ++i) {
            PutBin(o, 5, s->bin[i]);
            KeepSent(*q, s->bin[i], me, date);
        }
        if (s->password_slots) {
            q->has_password = true;
            q->password_slots = *s->password_slots;
            o.Number(6, 1);
            o.Number(7, *s->password_slots);
        }
        return Submit(*q, 108, o);
    }
    static void KeepSent(Request& q, const GBin& from, u16 who, u64 date) {
        if (q.bins == 2)
            return;
        Bin& b = q.bin[q.bins++];
        b.id = from.id;
        b.member = who;
        b.updated = date;
        b.bytes = from.data ? from.bytes < BinBytes ? u32(from.bytes) : BinBytes : 0;
        if (b.bytes)
            memcpy(b.data, from.data, b.bytes);
    }
    s32 Ping(u16 id, const u64* which, const GOption* option, u32* request) {
        if (const s32 e = Check(id))
            return e;
        if (!which || !request)
            return BadArgument;
        Request* q = Ask(PingInfo, option);
        if (!q)
            return NotAvailable;
        *request = q->id;
        q->event = 0;
        const s32 i = TakeSlot();
        if (i < 0)
            return NotAvailable;
        GPing* g = New<GPing>(i);
        g->server = 1;
        g->world = room.world;
        g->room = *which;
        Tell({RequestEvent, PingInfo, 0, 0, q->id, 0, 0, q->callback, q->arg, g, 0}, i);
        return 0;
    }
    s32 ConnectionStatus(u16 id, u64 which, u16 who, s32* status, u32* addr, u16* port) {
        if (const s32 e = Check(id))
            return e;
        const Member* m = which == room.room && which ? FindMember(who) : nullptr;
        if (status)
            *status = !m ? 0 : m->told ? 2 : 1;
        if (m && addr)
            *addr = m->addr;
        if (m && port)
            *port = m->port;
        return 0;
    }
    s32 ConnectionInfo(u16 id, u64 which, u16 who, u32 type, void* to) {
        if (const s32 e = Check(id))
            return e;
        if (!to)
            return BadArgument;
        memset(to, 0, 0x24);
        const Member* m = which == room.room && which ? FindMember(who) : nullptr;
        if (type < 1 || type > 7)
            return BadSignalArgument;
        if (!m)
            return 0;
        if (type == 1)
            *(u32*)to = m->round_trip;
        if (type == 3 || type == 7)
            memcpy(to, m->name, 16);
        if (type == 4) {
            memcpy(to, &m->addr, 4);
            memcpy((u8*)to + 4, &m->port, 2);
        }
        if (type == 5)
            memcpy(to, &own_addr, 4);
        return 0;
    }
    s32 NetInfo(
        u8* to) const { // u64 size, u32 own address at home, u32 outside, s32 kind of router
        if (!to || *(u64*)to != 0x18)
            return BadArgument;
        memcpy(to + 8, &local_addr, 4);
        memcpy(to + 12, own_addr ? &own_addr : &local_addr, 4);
        memset(to + 16, 0, 8);
        return 0;
    }
};
