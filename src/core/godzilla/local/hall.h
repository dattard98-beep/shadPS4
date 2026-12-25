// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Local Versus: a small ShadNet server inside the game of one of the players, for matches on the
// home network without the internet. It answers what GODZILLA (and shadPS4 when it runs GODZILLA)
// asks a server for a match, in ShadNet's own protocol, so that both use the same code as online.
// No accounts: whoever is on the home network may come in. GPL-2.0-or-later. Shared by the PS4
// patch and the PC build. Without libraries. The owner clears and locks it, sets `now`
// (microseconds), hands it what connects, comes in and closes, and has `void HallSend(u32 client,
// const u8* data, u32 bytes);`: into the TCP connection of that client, whole; `void HallAnswer(u32
// addr, u16 port, const u8* data, u32 bytes);`: a datagram back. Addresses and ports are in network
// order.
#pragma once
#include "rooms.h"

void HallSend(u32 client, const u8* data, u32 bytes);
void HallAnswer(u32 addr, u16 port, const u8* data, u32 bytes);

struct Hall {
    static constexpr u32 Clients = 8, RoomCount = 8, Members = 8, Ints = 8, Outer = 3,
                         HeadBytes = 15, MostBytes = 8192;
    using Bin = Rooms::Bin;
    enum : u8 { Request = 0, Reply = 1, Notification = 2, ServerInfo = 3 };
    enum : u8 {
        Fine = 0,
        Malformed = 1,
        InvalidInput = 3,
        LoginError = 5,
        NameInUse = 6,
        NoSuchRoom = 14,
        AlreadyThere = 15,
        Full = 16,
        WrongPassword = 17,
        NoPassword = 18,
        NotAllowed = 23,
        NotFound = 26,
        Unsupported = 33
    };
    static constexpr u32 AutoGrant = 0x80000000, Closed = 0x40000000, FullFlag = 0x20000000,
                         Hidden = 0x10000000;

    struct Client {
        u8 used, in;
        char name[16];
        u32 from, addr; // what the connection comes from; where the others reach it
        u32 reached;    // at which of this machine's addresses, if known
        u16 port;       // 0: not known yet
        // Two who look for a room at the same moment would both find none and both wait in one of
        // their own. So whoever finds none is expected to make one, and the next who finds none is
        // told a little later. Whoever makes or joins a room before we know his port waits for that
        // as well: the others are told only once.
        u64 expected, held; // until when; 0: not
        u64 held_number;
        u16 held_command;
        u32 held_bytes;
        u8 held_request[1536];
        u32 got;
        u8 data[MostBytes];
    };
    struct Member {
        u8 used, client, team;
        u16 id;
        u32 flags, bins;
        u64 joined;
        Bin bin[Rooms::Bins];
    };
    struct Room {
        u64 id, password_slots; // 0: free
        u32 slots, flags, world, lobby, ints, outer_bins, bins;
        u16 next_member, owner;
        u8 passworded, password[8];
        GInt value[Ints];
        Bin outer[Outer], bin[2]; // 0x54 to 0x56, 0x57 and 0x58
        Member member[Members];
    };
    u64 now, last_room;
    u32 own_addr; // this machine's on the home network, for a client on the machine itself
    Client client[Clients];
    Room room[RoomCount];
    u8 out[HeadBytes + 5 + MostBytes], part[MostBytes], tiny[1400], bin_text[Rooms::BinBytes + 40];

    static bool Loopback(u32 addr) {
        return (addr & 0xff) == 127;
    }
    static u32 Get(const u8* p, u32 n) {
        u32 v = 0;
        for (u32 i = 0; i < n; ++i)
            v |= u32(p[i]) << 8 * i;
        return v;
    }
    static void Put(u8* p, u64 v, u32 n) {
        for (u32 i = 0; i < n; ++i)
            p[i] = u8(v >> 8 * i);
    }

    // ---- sending
    void Packet(u32 c, u8 type, u16 command, u64 number, s32 error, const ProtoOut* message) {
        u32 n = HeadBytes;
        if (message && message->full) {
            error = Malformed;
            message = nullptr;
        }
        if (error >= 0)
            out[n++] = u8(error);
        if (!error || error < 0) {
            const u32 bytes = message ? message->size : 0;
            Put(out + n, bytes, 4);
            n += 4;
            if (bytes)
                memcpy(out + n, message->to, bytes);
            n += bytes;
        }
        out[0] = type;
        Put(out + 1, command, 2);
        Put(out + 3, n, 4);
        Put(out + 7, number, 8);
        HallSend(c, out, n);
    }
    void Refuse(u32 c, u16 command, u64 number, u8 error) {
        Packet(c, Reply, command, number, error, nullptr);
    }
    void PutBin(ProtoOut& o, u32 field, const Bin& b) {
        ProtoOut m(bin_text, sizeof(bin_text));
        m.Number(1, b.id);
        if (b.bytes)
            m.Bytes(2, b.data, b.bytes);
        m.Number(3, b.updated);
        m.Number(4, b.member);
        o.Message(field, m);
    }
    static void PutAddress(ProtoOut& o, u32 field, u32 addr) {
        char t[16];
        u32 n = 0;
        for (u32 i = 0; i < 4; ++i) {
            const u32 v = addr >> 8 * i & 255;
            if (i)
                t[n++] = '.';
            if (v >= 100)
                t[n++] = char('0' + v / 100);
            if (v >= 10)
                t[n++] = char('0' + v / 10 % 10);
            t[n++] = char('0' + v % 10);
        }
        o.Bytes(field, t, n);
    }
    // A player on this machine: the others reach him where they reached us.
    u32 AddressFor(u32 viewer, const Client& k) const {
        const u32 reached = client[viewer].reached;
        return Loopback(k.from) && reached && !Loopback(reached) ? reached : k.addr;
    }
    void PutMember(ProtoOut& o, u32 field, const Room& r, const Member& m,
                   u32 viewer) { // through `small`
        const Client& c = client[m.client];
        ProtoOut t(tiny, sizeof(tiny));
        t.Text(1, c.name, 16);
        t.Number(2, m.id);
        t.Number(3, m.team);
        t.Number(4, m.id == r.owner);
        for (u32 i = 0; i < m.bins; ++i)
            PutBin(t, 6, m.bin[i]);
        t.Number(7, m.joined);
        t.Number(8, 2);
        t.Number(9, m.flags);
        if (c.port) {
            PutAddress(t, 10, AddressFor(viewer, c));
            t.Number(11, Rooms::Swap(c.port));
        }
        t.Number(13, 1 + m.client);
        t.Number(14, 2);
        o.Message(field, t);
    }
    static u32 Count(const Room& r) {
        u32 n = 0;
        for (const Member& m : r.member)
            n += m.used;
        return n;
    }
    void PutDetails(ProtoOut& to, u32 field, const Room& r, const Member& me) { // through `part`
        static constexpr u32 Data = 1400;
        ProtoOut d(part + Data, sizeof(part) - Data);
        ProtoOut q(part, Data);
        const u32 count = Count(r);
        q.Number(1, r.slots);
        q.Number(3, r.slots - count);
        q.Number(5, r.slots);
        q.Number(6, 1);
        q.Number(7, r.world);
        q.Number(8, r.lobby);
        q.Number(9, r.id);
        q.Number(10, r.password_slots);
        q.Number(11, (1u << count) - 1);
        q.Number(13, r.flags);
        for (u32 i = 0; i < r.bins; ++i)
            PutBin(q, 14, r.bin[i]);
        d.Message(1, q);
        for (const Member& m : r.member)
            if (m.used)
                PutMember(d, 2, r, m, me.client);
        d.Number(3, me.id);
        d.Number(4, r.owner);
        to.Message(field, d);
    }
    // An event for the members but one; `m`, or the room's data.
    void TellRoom(const Room& r, const Member* but, u16 event, u8 cause, const Member* m,
                  const Bin* bin, u32 bins, bool password) {
        for (const Member& to : r.member) {
            if (!to.used || &to == but)
                continue;
            ProtoOut o(part, sizeof(part));
            o.Number(1, 1);
            o.Number(2, r.id);
            o.Number(3, event);
            o.Number(4, cause);
            if (m)
                PutMember(o, 6, r, *m, to.client);
            for (u32 i = 0; i < bins; ++i)
                PutBin(o, 7, bin[i]);
            if (event == Rooms::RoomData)
                o.Number(8, r.flags);
            if (password) {
                o.Number(9, 1);
                o.Number(10, r.password_slots);
            }
            Packet(to.client, Notification, 10, 0, -1, &o);
        }
    }

    // ---- who comes and goes
    // The connection the owner calls `c`. False: no room for it, close it.
    bool OnConnect(u32 c, u32 from, u32 reached = 0) {
        if (c >= Clients)
            return false;
        OnClose(c);
        Client& k = client[c];
        memset(&k, 0, sizeof(k));
        k.used = 1;
        k.from = from;
        k.addr = Loopback(from) ? own_addr : from;
        k.reached = reached;
        u8 b[HeadBytes + 4];
        memset(b, 0, sizeof(b));
        b[0] = ServerInfo;
        b[3] = sizeof(b);
        b[HeadBytes] = 1; // the protocol's version
        HallSend(c, b, sizeof(b));
        return true;
    }
    void OnClose(u32 c) {
        if (c >= Clients || !client[c].used)
            return;
        for (Room& r : room)
            if (Member* m = Find(r, c))
                Remove(r, *m, 5);
        client[c].used = client[c].in = 0;
        client[c].expected = client[c].held = 0;
    }
    Member* Find(Room& r, u32 c) {
        if (r.id)
            for (Member& m : r.member)
                if (m.used && m.client == c)
                    return &m;
        return nullptr;
    }
    Room* FindRoom(u64 id) {
        if (id)
            for (Room& r : room)
                if (r.id == id)
                    return &r;
        return nullptr;
    }
    void Remove(Room& r, Member& m, u8 cause) {
        const bool owner = m.id == r.owner;
        Member gone = m;
        m.used = 0;
        const Member* next = nullptr;
        for (const Member& o : r.member)
            if (o.used && (!next || o.id < next->id))
                next = &o;
        if (!next) {
            r.id = 0;
            return;
        }
        if (owner)
            r.owner = next->id;
        TellRoom(r, nullptr, Rooms::Left, cause, &gone, nullptr, 0, false);
    }
    static constexpr u64 Patience = 4000000;
    bool Expecting(u32 but) const {
        for (u32 i = 0; i < Clients; ++i)
            if (i != but && client[i].in && client[i].expected > now)
                return true;
        return false;
    }
    void Tick() {
        for (u32 c = 0; c < Clients; ++c)
            if (client[c].in && client[c].held &&
                (client[c].held <= now ||
                 (client[c].held_command == 104 ? !Expecting(c) : client[c].port != 0)))
                Release(c);
    }
    bool Hold(u32 c, u16 command, u64 number, const ProtoIn& in) {
        Client& k = client[c];
        const u32 bytes = u32(in.end - in.at);
        if (bytes > sizeof(k.held_request))
            return false;
        k.held = now + Patience;
        k.held_number = number;
        k.held_command = command;
        k.held_bytes = bytes;
        memcpy(k.held_request, in.at, bytes);
        return true;
    }
    void Release(u32 c) {
        Client& k = client[c];
        k.held = 0;
        const ProtoIn in(k.held_request, k.held_bytes);
        if (k.held_command == 101)
            Create(c, k.held_number, in, false);
        else if (k.held_command == 102)
            Join(c, k.held_number, in, false);
        else
            Search(c, k.held_number, in, false);
    }
    // Bytes of a connection, as they come. False: close it.
    bool OnBytes(u32 c, const u8* p, u32 n) {
        if (c >= Clients || !client[c].used)
            return false;
        Client& k = client[c];
        while (n) {
            const u32 total = k.got >= HeadBytes ? Get(k.data + 3, 4) : HeadBytes;
            const u32 take = total - k.got < n ? total - k.got : n;
            memcpy(k.data + k.got, p, take);
            k.got += take;
            p += take;
            n -= take;
            if (k.got < HeadBytes)
                return true;
            const u32 whole = Get(k.data + 3, 4);
            if (whole < HeadBytes || whole > MostBytes)
                return false;
            if (k.got < whole)
                continue;
            k.got = 0;
            if (k.data[0] != Request)
                return false;
            if (!OnRequest(c, u16(Get(k.data + 1, 2)),
                           Get(k.data + 7, 4) | u64(Get(k.data + 11, 4)) << 32, k.data + HeadBytes,
                           whole - HeadBytes))
                return false;
        }
        return true;
    }
    // On the UDP port beside the TCP one (its number + 1): players ask for their address there,
    // which tells us the port of their fights.
    void OnDatagram(u32 addr, u16 port, const u8* d, u32 n) {
        if (n != 27 || d[0] != 0xff || d[1] != 0x83 || d[4] != 0xff || d[5] != 0xff || d[6] != 1)
            return;
        char name[16];
        Rooms::CopyName(name, d + 7, 16);
        u32 local;
        memcpy(&local, d + 23, 4);
        u32 seen = addr;
        for (Client& k : client) {
            if (!k.in || !Rooms::SameName(k.name, name) || k.from != addr)
                continue;
            if (Loopback(addr))
                seen = own_addr ? own_addr : local && !Loopback(local) ? local : addr;
            k.addr = seen;
            k.port = port;
        }
        u8 b[12] = {0xff, 0x83, 0xff, 0xff, 0xff, 0xff};
        memcpy(b + 6, &seen, 4);
        memcpy(b + 10, &port, 2);
        HallAnswer(addr, port, b, sizeof(b));
    }

    // ---- requests
    bool OnRequest(u32 c, u16 command, u64 number, const u8* p, u32 n) {
        Client& k = client[c];
        u32 bytes = 0;
        if (n >= 4) {
            bytes = Get(p, 4);
            if (bytes > n - 4) { // trophies and the like begin with a title's number
                if (!k.in)
                    return false;
                Refuse(c, command, number, Unsupported);
                return true;
            }
            p += 4;
        }
        if (command == 0)
            return !k.in && Login(c, number, p, bytes);
        if (!k.in)
            return false;
        ProtoIn in(p, bytes);
        ProtoOut o(part, sizeof(part));
        switch (command) {
        case 1:
            return false;
        case 12:
            o.Number(1, 1);
            break; // there are rooms, no trophies
        case 13:
        case 40:
            break;
        case 100:
            break;
        case 106:
            for (Room& r : room)
                if (Member* m = Find(r, c))
                    Remove(r, *m, 1);
            break;
        case 111: {
            u32 rooms = 0, people = 0;
            for (const Room& r : room)
                if (r.id) {
                    ++rooms;
                    people += Count(r);
                }
            ProtoOut w(tiny, sizeof(tiny));
            w.Number(1, 1);
            w.Number(5, rooms);
            w.Number(6, people);
            o.Message(1, w);
            break;
        }
        case 101:
            Create(c, number, in);
            return true;
        case 102:
            Join(c, number, in);
            return true;
        case 103:
            Leave(c, number, in);
            return true;
        case 104:
            Search(c, number, in);
            return true;
        case 105:
            Where(c, number, in);
            return true;
        case 108:
            SetRoom(c, number, in);
            return true;
        case 116:
            SetMember(c, number, in);
            return true;
        default:
            Refuse(c, command, number, Unsupported);
            return true;
        }
        Packet(c, Reply, command, number, Fine, &o);
        return true;
    }
    bool Login(u32 c, u64 number, const u8* p, u32 n) {
        Client& k = client[c];
        ProtoIn in(p, n);
        while (in.Next())
            if (in.field == 1 && in.data)
                Rooms::CopyName(k.name, in.data, in.bytes);
        if (!k.name[0]) {
            Refuse(c, 0, number, LoginError);
            return false;
        }
        for (u32 i = 0; i < Clients; ++i) {
            if (i == c || !client[i].in || !Rooms::SameName(client[i].name, k.name))
                continue;
            if (client[i].from != k.from || Loopback(k.from)) {
                Refuse(c, 0, number, NameInUse);
                return false;
            }
            OnClose(i); // the same machine again: its old connection is dead
        }
        k.in = 1;
        ProtoOut o(part, sizeof(part));
        o.Number(2, 1 + c);
        Packet(c, Reply, 0, number, Fine, &o);
        return true;
    }
    static void Stamp(Bin& b, u16 who, u64 when) {
        b.member = who;
        b.updated = when;
    }
    Member* Enter(Room& r, u32 c, u32 team) {
        for (Member& m : r.member) {
            if (m.used)
                continue;
            memset(&m, 0, sizeof(m));
            m.used = 1;
            m.client = u8(c);
            m.team = u8(team);
            m.id = r.next_member;
            m.joined = now;
            r.next_member = u16(r.next_member + 17 ? r.next_member + 17 : 1);
            return &m;
        }
        return nullptr;
    }
    void LeaveAll(u32 c) {
        for (Room& r : room)
            if (Member* m = Find(r, c))
                Remove(r, *m, 1);
    }
    void Create(u32 c, u64 number, ProtoIn in, bool may_hold = true) {
        if (may_hold && !client[c].port && Hold(c, 101, number, in))
            return;
        LeaveAll(c);
        Room* r = nullptr;
        for (Room& q : room)
            if (!q.id)
                r = &q;
        if (!r) {
            Refuse(c, 101, number, NotAllowed);
            return;
        }
        memset(r, 0, sizeof(*r));
        r->next_member = r->owner = 17;
        Member* m = Enter(*r, c, 0);
        Bin b;
        while (in.Next())
            switch (in.field) {
            case 2:
                r->slots = u32(in.number);
                break;
            case 3:
                m->team = u8(in.number);
                break;
            case 4:
                r->world = u32(in.number);
                break;
            case 5:
                r->lobby = u32(in.number);
                break;
            case 6:
                r->flags = u32(in.number);
                break;
            case 11:
                if (in.data && r->ints < Ints) {
                    ReadInt(in, &r->value[r->ints]);
                    ++r->ints;
                }
                break;
            case 12:
            case 13:
                if (in.data && Rooms::ReadBin(in.data, in.bytes, &b)) {
                    Stamp(b, 0, 0);
                    Rooms::KeepBin(r->outer, &r->outer_bins, Outer, b);
                }
                break;
            case 14:
                if (in.data && Rooms::ReadBin(in.data, in.bytes, &b)) {
                    Stamp(b, m->id, now);
                    Rooms::KeepBin(m->bin, &m->bins, Rooms::Bins, b);
                }
                break;
            case 20:
                if (in.data && Rooms::ReadBin(in.data, in.bytes, &b)) {
                    Stamp(b, m->id, now);
                    Rooms::KeepBin(r->bin, &r->bins, 2, b);
                }
                break;
            case 27:
                if (in.data && in.bytes == 8) {
                    r->passworded = 1;
                    memcpy(r->password, in.data, 8);
                }
                break;
            case 29:
                r->password_slots = in.number;
                break;
            }
        if (!r->slots || r->slots > Members) {
            Refuse(c, 101, number, InvalidInput);
            return;
        }
        if (!r->world)
            r->world = 1;
        r->id = ++last_room;
        client[c].expected = 0;
        AnswerRoom(c, 101, number, *r, *m, 9);
        for (u32 i = 0; i < Clients; ++i)
            if (client[i].in && client[i].held && client[i].held_command == 104)
                Release(i);
    }
    // CreateRoomReply and JoinRoomReply: the same with other numbers for the fields.
    void AnswerRoom(u32 c, u16 command, u64 number, Room& r, Member& me, u32 details) {
        const bool made = command == 101;
        u8* text = out + HeadBytes + 5; // where Packet puts it
        ProtoOut o(text, MostBytes);
        o.Number(1, r.id);
        if (made) {
            o.Number(2, 1);
            o.Number(3, r.world);
            o.Number(4, r.lobby);
        }
        o.Number(made ? 5 : 2, me.id);
        o.Number(made ? 6 : 3, r.slots);
        o.Number(made ? 7 : 4, r.flags);
        o.Number(made ? 8 : 5, Count(r));
        PutDetails(o, details, r, me);
        if (o.full) {
            Remove(r, me, 1);
            Refuse(c, command, number, Malformed);
            return;
        }
        out[HeadBytes] = Fine;
        Put(out + HeadBytes + 1, o.size, 4);
        out[0] = Reply;
        Put(out + 1, command, 2);
        Put(out + 3, HeadBytes + 5 + o.size, 4);
        Put(out + 7, number, 8);
        HallSend(c, out, HeadBytes + 5 + o.size);
    }
    static void ReadInt(const ProtoIn& in, GInt* v) {
        ProtoIn a(in.data, in.bytes);
        while (a.Next()) {
            if (a.field == 1)
                v->id = u16(a.number);
            if (a.field == 2)
                v->value = u32(a.number);
        }
    }
    void Join(u32 c, u64 number, ProtoIn in, bool may_hold = true) {
        if (may_hold && !client[c].port && Hold(c, 102, number, in))
            return;
        ProtoIn first = in;
        u64 id = 0;
        u32 team = 0;
        while (first.Next()) {
            if (first.field == 1)
                id = first.number;
            if (first.field == 3)
                team = u32(first.number);
        }
        Room* r = FindRoom(id);
        if (!r) {
            Refuse(c, 102, number, NoSuchRoom);
            return;
        }
        if (Find(*r, c)) {
            Refuse(c, 102, number, AlreadyThere);
            return;
        }
        if (Count(*r) >= r->slots) {
            Refuse(c, 102, number, Full);
            return;
        }
        if (r->flags & Closed || r->passworded) {
            Refuse(c, 102, number, r->passworded ? NoPassword : NotAllowed);
            return;
        }
        LeaveAll(c);
        Member* m = Enter(*r, c, team);
        Bin b;
        while (in.Next())
            if (in.field == 6 && in.data && Rooms::ReadBin(in.data, in.bytes, &b)) {
                Stamp(b, m->id, now);
                Rooms::KeepBin(m->bin, &m->bins, Rooms::Bins, b);
            }
        const u16 me = m->id;
        AnswerRoom(c, 102, number, *r, *m, 6);
        if (m->used && m->id == me)
            TellRoom(*r, m, Rooms::Joined, 1, m, nullptr, 0, false);
    }
    void Leave(u32 c, u64 number, ProtoIn in) {
        u64 id = 0;
        while (in.Next())
            if (in.field == 1)
                id = in.number;
        Room* r = FindRoom(id);
        Member* m = r ? Find(*r, c) : nullptr;
        if (!m) {
            Refuse(c, 103, number, NoSuchRoom);
            return;
        }
        AnswerId(c, 103, number, id);
        Remove(*r, *m, 1);
    }
    void AnswerId(u32 c, u16 command, u64 number, u64 id) {
        ProtoOut o(part, sizeof(part));
        o.Number(1, id);
        Packet(c, Reply, command, number, Fine, &o);
    }
    static bool Compare(u32 op, u32 a, u32 b) {
        switch (op) {
        case 1:
            return a == b;
        case 2:
            return a != b;
        case 3:
            return a < b;
        case 4:
            return a <= b;
        case 5:
            return a > b;
        case 6:
            return a >= b;
        }
        return false;
    }
    bool Fits(const Room& r, ProtoIn in) {
        u32 filter = 0, flags = 0;
        while (in.Next()) {
            if (in.field == 1 && in.number && in.number != r.world)
                return false;
            if (in.field == 5)
                filter = u32(in.number);
            if (in.field == 6)
                flags = u32(in.number);
            if (in.field == 7 && in.data) {
                ProtoIn f(in.data, in.bytes);
                u32 op = 0, id = 0, value = 0;
                while (f.Next()) {
                    if (f.field == 1)
                        op = u32(f.number);
                    if (f.field == 2)
                        id = u32(f.number);
                    if (f.field == 3)
                        value = u32(f.number);
                }
                bool fits = false;
                for (u32 i = 0; i < r.ints; ++i)
                    fits |= r.value[i].id == id && Compare(op, r.value[i].value, value);
                if (!fits)
                    return false;
            }
            if (in.field == 8 && in.data) {
                ProtoIn f(in.data, in.bytes);
                u32 op = 0, id = 0, bytes = 0;
                const u8* data = nullptr;
                while (f.Next()) {
                    if (f.field == 1)
                        op = u32(f.number);
                    if (f.field == 2)
                        id = u32(f.number);
                    if (f.field == 3) {
                        data = f.data;
                        bytes = f.bytes;
                    }
                }
                bool same = false;
                for (u32 i = 0; i < r.outer_bins; ++i) {
                    if (r.outer[i].id != id || r.outer[i].bytes != bytes)
                        continue;
                    same = true;
                    for (u32 b = 0; b < bytes; ++b)
                        same &= data && r.outer[i].data[b] == data[b];
                }
                if (same != (op == 1))
                    return false;
            }
        }
        return (r.flags & filter) == (flags & filter);
    }
    static bool Wanted(ProtoIn in, u32 id) { // attr_ids: packed, or one by one
        bool any = false;
        while (in.Next()) {
            if (in.field != 9)
                continue;
            any = true;
            if (!in.data) {
                if (in.number == id)
                    return true;
                continue;
            }
            ProtoIn list(in.data, in.bytes);
            u64 v;
            while (list.at < list.end && list.Varint(&v))
                if (v == id)
                    return true;
        }
        return !any;
    }
    void Search(u32 c, u64 number, ProtoIn in, bool may_hold = true) {
        ProtoIn first = in;
        u32 start = 1, most = 20, total = 0, sent = 0;
        while (first.Next()) {
            if (first.field == 3 && first.number)
                start = u32(first.number);
            if (first.field == 4 && first.number)
                most = u32(first.number);
        }
        ProtoOut o(part, sizeof(part));
        for (const Room& r : room) {
            const u32 count = r.id ? Count(r) : 0;
            if (!r.id || r.flags & (Hidden | Closed) || count >= r.slots || !Fits(r, in))
                continue;
            if (++total < start || sent == most)
                continue;
            ProtoOut e(tiny, sizeof(tiny));
            e.Number(1, r.slots);
            e.Number(2, count);
            e.Number(3, r.flags);
            e.Number(4, 1);
            e.Number(5, r.world);
            e.Number(6, r.lobby);
            e.Number(7, r.id);
            e.Number(8, r.password_slots);
            e.Number(9, (1u << count) - 1);
            e.Number(10, r.slots);
            e.Number(12, r.slots - count);
            for (u32 i = 0; i < r.ints; ++i) {
                const u32 id = r.value[i].id;
                if (!Wanted(in, id) && id != Rooms::HostAttribute)
                    continue;
                u8 text[16];
                ProtoOut a(text, sizeof(text));
                a.Number(1, id);
                a.Number(2, r.value[i].value);
                e.Message(15, a);
            }
            for (u32 i = 0; i < r.outer_bins; ++i)
                if (Wanted(in, r.outer[i].id))
                    PutBin(e, r.outer[i].id == 0x54 ? 16 : 17, r.outer[i]);
            for (const Member& m : r.member)
                if (m.used && m.id == r.owner) {
                    e.Text(18, client[m.client].name, 16);
                    e.Number(19, 1 + m.client);
                    e.Number(20, 2);
                }
            const ProtoOut before = o;
            o.Message(1, e);
            if (o.full) {
                o = before;
                continue;
            }
            ++sent;
        }
        Client& k = client[c];
        if (!total && may_hold && Expecting(c) && Hold(c, 104, number, in))
            return;
        k.expected = total ? 0 : now + Patience;
        o.Number(2, start);
        o.Number(3, total);
        o.Number(4, sent);
        Packet(c, Reply, 104, number, Fine, &o);
    }
    void Where(u32 c, u64 number, ProtoIn in) {
        char name[16] = {};
        while (in.Next())
            if (in.field == 1 && in.data)
                Rooms::CopyName(name, in.data, in.bytes);
        for (Room& r : room) {
            if (!Find(r, c))
                continue; // only of players in the same room
            for (const Member& m : r.member) {
                const Client& k = client[m.client];
                if (!m.used || !k.port || !Rooms::SameName(k.name, name))
                    continue;
                ProtoOut o(part, sizeof(part));
                o.Text(1, k.name, 16);
                PutAddress(o, 2, AddressFor(c, k));
                o.Number(3, Rooms::Swap(k.port));
                o.Number(4, m.id);
                Packet(c, Reply, 105, number, Fine, &o);
                return;
            }
        }
        Refuse(c, 105, number, NotFound);
    }
    void SetRoom(u32 c, u64 number, ProtoIn in) {
        ProtoIn first = in;
        u64 id = 0, slots = 0;
        u32 filter = 0, flags = 0, bins = 0;
        bool password = false;
        while (first.Next())
            switch (first.field) {
            case 2:
                id = first.number;
                break;
            case 3:
                filter = u32(first.number);
                break;
            case 4:
                flags = u32(first.number);
                break;
            case 6:
                password = first.number != 0;
                break;
            case 7:
                slots = first.number;
                break;
            }
        Room* r = FindRoom(id);
        Member* m = r ? Find(*r, c) : nullptr;
        if (!m) {
            Refuse(c, 108, number, NoSuchRoom);
            return;
        }
        if (m->id != r->owner) {
            Refuse(c, 108, number, NotAllowed);
            return;
        }
        filter &= ~FullFlag;
        r->flags = (r->flags & ~filter) | (flags & filter);
        if (password)
            r->password_slots = slots;
        Bin b, changed[2];
        while (in.Next())
            if (in.field == 5 && in.data && Rooms::ReadBin(in.data, in.bytes, &b)) {
                Stamp(b, m->id, now);
                Rooms::KeepBin(r->bin, &r->bins, 2, b);
                Rooms::KeepBin(changed, &bins, 2, b);
            }
        AnswerId(c, 108, number, id);
        TellRoom(*r, m, Rooms::RoomData, 4, nullptr, changed, bins, password);
    }
    void SetMember(u32 c, u64 number, ProtoIn in) {
        ProtoIn first = in;
        u64 id = 0;
        u32 who = 0, team = 0, filter = 0, flags = 0;
        while (first.Next())
            switch (first.field) {
            case 2:
                id = first.number;
                break;
            case 3:
                who = u32(first.number);
                break;
            case 4:
                team = u32(first.number);
                break;
            case 5:
                filter = u32(first.number);
                break;
            case 6:
                flags = u32(first.number);
                break;
            }
        Room* r = FindRoom(id);
        Member* me = r ? Find(*r, c) : nullptr;
        if (!me) {
            Refuse(c, 116, number, NoSuchRoom);
            return;
        }
        Member* m = nullptr;
        for (Member& o : r->member)
            if (o.used && o.id == (who ? who : me->id))
                m = &o;
        if (!m || (m != me && me->id != r->owner)) {
            Refuse(c, 116, number, m ? NotAllowed : NotFound);
            return;
        }
        filter &= 0x7fffffff;
        m->team = u8(team);
        m->flags = (m->flags & ~filter) | (flags & filter);
        Bin b;
        while (in.Next())
            if (in.field == 7 && in.data && Rooms::ReadBin(in.data, in.bytes, &b)) {
                Stamp(b, me->id, now);
                Rooms::KeepBin(m->bin, &m->bins, Rooms::Bins, b);
            }
        AnswerId(c, 116, number, id);
        TellRoom(*r, me, Rooms::MemberData, 4, m, nullptr, 0, false);
    }
};
