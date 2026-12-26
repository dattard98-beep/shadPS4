// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// The players' kaiju files, from one to the other before a fight. The PS4 patch and the PC build
// have this same file. GPL-2.0-or-later. Without libraries and without allocating: the owner clears
// and locks it, gives it what comes in, reads and writes the files, and has `void ShareSend(u32
// peer, const u8* data, u32 bytes);`.
//
// Everybody tells the others which file his kaiju is (its size and a hash) until they say that they
// know. Who has no such file asks for its pieces by number, again for those that did not come;
// whoever is asked keeps no state about it. Packets begin with "SHAD", 0x40, "GZF1" and a letter.
// No file name ever comes from another player.
#pragma once

void ShareSend(u32 peer, const u8* data, u32 bytes);

struct FileMark { // what tells two files apart
    u32 size;
    u64 hash[2];
    bool operator==(const FileMark& o) const {
        return size == o.size && hash[0] == o.hash[0] && hash[1] == o.hash[1];
    }
};
struct FileHash {
    u64 a, b;
    u32 size;
    void Begin() {
        a = 0x9e3779b97f4a7c15ull;
        b = 0xc2b2ae3d27d4eb4full;
        size = 0;
    }
    static u64 Turn(u64 v, u32 n) {
        return v << n | v >> (64 - n);
    }
    static u64 Mix(u64 v) {
        v = (v ^ v >> 30) * 0xbf58476d1ce4e5b9ull;
        v = (v ^ v >> 27) * 0x94d049bb133111ebull;
        return v ^ v >> 31;
    }
    void Add(const u8* p, u32 bytes) { // a multiple of 8, but for the last
        size += bytes;
        for (; bytes >= 8; bytes -= 8, p += 8) {
            u64 v;
            memcpy(&v, p, 8);
            Step(v);
        }
        if (bytes) {
            u64 v = 0;
            memcpy(&v, p, bytes);
            Step(v);
        }
    }
    void Step(u64 v) {
        a = Turn(a ^ v * 0x87c37b91114253d5ull, 31) * 0x4cf5ad432745937full + b;
        b = Turn(b + (v ^ a), 27) * 0x9fb21c651e98df25ull;
    }
    FileMark End() const {
        return {size, {Mix(a ^ size), Mix(b + a)}};
    }
};

struct Share {
    static constexpr u32 Peers = 4, Block = 1200, Blocks = 32, Chunk = Block * Blocks, Ring = 48,
                         Asks = 64, MostEntries = 8, MostBytes = 96u << 20, HeadBytes = 10,
                         OfferBytes = 56;
    static constexpr u64 Second = 1000000, OfferEvery = Second / 4, Silent = 4 * Second,
                         Hashing = 20 * Second, Stuck = 12 * Second, Longest = 150 * Second;
    enum : u8 { HasThis = 1, NoFile = 2 }; // in an offer
    enum State : u8 {
        Nobody,
        Waiting,
        Lookup,
        Fetch,
        Have,
        Failed
    }; // what we know of a player's file

    struct Them {
        u8 state, heard, silent, monster, letter,
            bad; // letter: of his file; silent: he has said that he shares nothing; bad: downloads
                 // that were not his file in the end
        char local;          // the letter of our own file that is the same, 0: it is a download
        FileMark mark, told; // told: he knows this of ours
        u64 since, offered, last, asked_first;
    };
    struct Ask {
        u8 peer;
        u32 chunk, mask;
    }; // pieces somebody wants of our file
    struct Piece {
        u32 have;
        u64 asked;
        u8 tries;
    };

    // The owner's: our kaiju, 0 if none is picked, and its file. size 0: not read yet.
    u8 platform, monster, letter, no_file; // no_file: it cannot be read
    FileMark mine;
    u8* room; // Ring * Chunk bytes for what has not been written yet
    Them them[Peers];
    // the one download at a time
    s32 from;                        // the player, or -1
    u32 chunks, next, window, grown; // next: the first one that is not written
    u64 began, moved, rtt;
    Piece piece[Ring];
    FileHash hash;
    Ask ask[Asks];
    u32 ask_first, ask_count;
    u32 lost, run; // run: counts the downloads

    static void Put(u8* p, u64 v, u32 n) {
        while (n--) {
            *p++ = u8(v);
            v >>= 8;
        }
    }
    static u64 Get(const u8* p, u32 n) {
        u64 v = 0;
        while (n--)
            v = v << 8 | p[n];
        return v;
    }
    static void Head(u8* p, char what) {
        static constexpr char tag[] = "SHAD@GZF1";
        memcpy(p, tag, 9);
        p[9] = u8(what);
    }
    static bool IsOurs(const u8* p, u32 bytes) {
        return bytes > HeadBytes && p[0] == 'S' && p[1] == 'H' && p[2] == 'A' && p[3] == 'D' &&
               p[4] == '@' && p[5] == 'G' && p[6] == 'Z' && p[7] == 'F' && p[8] == '1';
    }
    static u32 ChunksOf(u32 size) {
        return (size + Chunk - 1) / Chunk;
    }
    static u32 BytesOf(u32 size, u32 chunk) {
        const u64 at = u64(chunk) * Chunk;
        return at >= size ? 0 : size - at < Chunk ? u32(size - at) : Chunk;
    }
    static u32 MaskOf(u32 bytes) {
        const u32 n = (bytes + Block - 1) / Block;
        return n >= 32 ? 0xffffffffu : (1u << n) - 1;
    }

    void Reset() { // another room
        for (Them& t : them)
            t = {};
        monster = letter = no_file = 0;
        mine = {};
        from = -1;
        ask_first = ask_count = 0;
    }
    void SetMine(u8 m, u8 l, const FileMark& f, bool unreadable = false) {
        monster = m;
        letter = l;
        mine = f;
        no_file = unreadable;
    }
    // A player we reach, from now on; and one who left.
    void Meet(u32 i, u64 now) {
        if (them[i].state == Nobody) {
            them[i] = {};
            them[i].state = Waiting;
            them[i].since = now;
        }
    }
    void Part(u32 i) {
        if (from == s32(i))
            from = -1;
        them[i] = {};
    }
    void SharesNothing(u32 i) {
        if (!them[i].heard)
            them[i].silent = 1;
    }

    void OnPacket(u32 i, const u8* p, u32 bytes, u64 now) {
        if (i >= Peers || !IsOurs(p, bytes))
            return;
        Meet(i, now);
        Them& t = them[i];
        if (p[9] == 'O' && bytes == OfferBytes) {
            FileMark f, his;
            f.size = u32(Get(p + 16, 4));
            f.hash[0] = Get(p + 20, 8);
            f.hash[1] = Get(p + 28, 8);
            his.size = u32(Get(p + 36, 4));
            his.hash[0] = Get(p + 40, 8);
            his.hash[1] = Get(p + 48, 8);
            t.told = his;
            t.last = now;
            if (p[10] != 1)
                return;
            const bool other =
                !t.heard || t.monster != p[12] || t.letter != p[13] || !(f == t.mark);
            t.heard = 1;
            if (p[14] & NoFile) {
                if (from == s32(i))
                    from = -1;
                t.state = Failed;
            }
            if (!other)
                return;
            if (from == s32(i))
                from = -1;
            t.monster = p[12];
            t.letter = p[13];
            t.mark = f;
            t.local = 0;
            t.bad = 0;
            t.state = p[14] & NoFile       ? Failed
                      : !f.size            ? Waiting
                      : f.size > MostBytes ? Failed
                                           : Lookup;
            if (!f.size)
                t.since = now;
        } else if (p[9] == 'R' && bytes >= HeadBytes + 9) {
            const u32 n = p[HeadBytes + 8];
            if (!mine.size || Get(p + HeadBytes, 8) != mine.hash[0] ||
                bytes != HeadBytes + 9 + n * 8)
                return;
            for (u32 k = 0; k < n; ++k) {
                const u8* e = p + HeadBytes + 9 + k * 8;
                Ask a = {u8(i), u32(Get(e, 4)), u32(Get(e + 4, 4))};
                a.mask &= MaskOf(BytesOf(mine.size, a.chunk));
                if (a.chunk >= ChunksOf(mine.size) || !a.mask)
                    continue;
                bool there = false;
                for (u32 q = 0; q < ask_count && !there; ++q) {
                    Ask& o = ask[(ask_first + q) % Asks];
                    if (o.peer == a.peer && o.chunk == a.chunk) {
                        o.mask |= a.mask;
                        there = true;
                    }
                }
                if (!there && ask_count < Asks)
                    ask[(ask_first + ask_count++) % Asks] = a;
            }
        } else if (p[9] == 'D' && bytes > HeadBytes + 12) {
            if (from != s32(i) || Get(p + HeadBytes, 8) != t.mark.hash[0])
                return;
            const u32 block = u32(Get(p + HeadBytes + 8, 4)), chunk = block / Blocks,
                      bit = block % Blocks, got = bytes - HeadBytes - 12;
            if (chunk < next || chunk >= next + Ring || chunk >= chunks)
                return;
            const u32 all = BytesOf(t.mark.size, chunk), at = bit * Block;
            if (at >= all || got != (all - at < Block ? all - at : Block))
                return;
            Piece& c = piece[chunk % Ring];
            if (c.have >> bit & 1)
                return;
            memcpy(room + (chunk % Ring) * Chunk + at, p + HeadBytes + 12, got);
            c.have |= 1u << bit;
            moved = now;
            if (c.have != MaskOf(all))
                return;
            if (c.tries == 1) {
                const u64 r = now - c.asked;
                rtt = rtt ? (rtt * 7 + r) / 8 : r;
            }
            if (window < Ring && ++grown >= window) {
                ++window;
                grown = 0;
            }
        }
    }

    // ---- our file for the others: takes what is asked, the owner reads it and gives it back
    bool NextAsk(Ask* a) {
        while (ask_count) {
            *a = ask[ask_first];
            ask_first = (ask_first + 1) % Asks;
            --ask_count;
            if (them[a->peer].state != Nobody && a->chunk < ChunksOf(mine.size))
                return true;
        }
        return false;
    }
    static void SendBlocks(u32 peer, const FileMark& f, u32 chunk, u32 mask, const u8* data,
                           u32 bytes) { // needs no lock
        u8 p[HeadBytes + 12 + Block];
        Head(p, 'D');
        Put(p + HeadBytes, f.hash[0], 8);
        for (u32 k = 0; k * Block < bytes; ++k) {
            if (!(mask >> k & 1))
                continue;
            const u32 n = bytes - k * Block < Block ? bytes - k * Block : Block;
            Put(p + HeadBytes + 8, chunk * Blocks + k, 4);
            memcpy(p + HeadBytes + 12, data + k * Block, n);
            ShareSend(peer, p, HeadBytes + 12 + n);
        }
    }

    // ---- a player's file: do we have it ourselves?
    s32 NextLookup() const {
        for (u32 i = 0; i < Peers; ++i)
            if (them[i].state == Lookup)
                return s32(i);
        return -1;
    }
    // letter: of our file that is the same; 0: we have none. skip: it is not needed.
    void Looked(u32 i, const FileMark& f, char letter_, bool skip) {
        Them& t = them[i];
        if (t.state != Lookup || !(t.mark == f))
            return; // he picked another one meanwhile
        t.local = letter_;
        t.state = letter_ || skip ? Have : Fetch;
        t.asked_first = 0;
    }
    // True: the owner begins an empty file for that player.
    bool Begin(u64 now) {
        if (from >= 0 || !room)
            return false;
        for (u32 i = 0; i < Peers; ++i) {
            if (them[i].state != Fetch)
                continue;
            from = s32(i);
            chunks = ChunksOf(them[i].mark.size);
            next = grown = lost = 0;
            window = 4;
            rtt = 0;
            began = moved = now;
            for (Piece& c : piece)
                c = {};
            hash.Begin();
            ++run;
            return true;
        }
        return false;
    }
    // The next bytes to write, in the file's order. Written() when they are in the file.
    const u8* NextWrite(u32* bytes) const {
        if (from < 0 || next >= chunks)
            return nullptr;
        *bytes = BytesOf(them[from].mark.size, next);
        return piece[next % Ring].have == MaskOf(*bytes) ? room + (next % Ring) * Chunk : nullptr;
    }
    enum Result : u8 { More, Done, Bad };
    Result Written(bool ok, u64 now) {
        Them& t = them[from];
        const u32 bytes = BytesOf(t.mark.size, next);
        if (ok)
            hash.Add(room + (next % Ring) * Chunk, bytes);
        piece[next % Ring] = {};
        ++next;
        moved = now;
        if (ok && next < chunks)
            return More;
        ok = ok && hash.End() == t.mark;
        t.state = ok ? Have : ++t.bad < 3 ? Fetch : Failed; // once more, from the start
        from = -1;
        return ok ? Done : Bad;
    }

    void Offer(u32 i, u64 now) {
        Them& t = them[i];
        u8 p[OfferBytes];
        memset(p, 0, sizeof(p));
        Head(p, 'O');
        p[10] = 1;
        p[11] = platform;
        p[12] = monster;
        p[13] = letter;
        p[14] = u8((t.state == Have ? HasThis : 0) | (no_file ? NoFile : 0));
        Put(p + 16, mine.size, 4);
        Put(p + 20, mine.hash[0], 8);
        Put(p + 28, mine.hash[1], 8);
        Put(p + 36, t.mark.size, 4);
        Put(p + 40, t.mark.hash[0], 8);
        Put(p + 48, t.mark.hash[1], 8);
        t.offered = now;
        ShareSend(i, p, sizeof(p));
    }
    void Request(u64 now) {
        const u64 again = (rtt ? rtt * 2 : 250000) + 60000;
        u8 p[HeadBytes + 9 + MostEntries * 8];
        u32 n = 0;
        bool less = false;
        const Them& t = them[from];
        const auto flush = [&] {
            if (!n)
                return;
            Head(p, 'R');
            Put(p + HeadBytes, t.mark.hash[0], 8);
            p[HeadBytes + 8] = u8(n);
            ShareSend(u32(from), p, HeadBytes + 9 + n * 8);
            n = 0;
        };
        for (u32 c = next; c < next + window && c < chunks; ++c) {
            Piece& k = piece[c % Ring];
            const u32 want = MaskOf(BytesOf(t.mark.size, c)) & ~k.have;
            if (!want || (k.asked && now - k.asked < again))
                continue;
            if (k.asked) {
                ++lost;
                less |= __builtin_popcount(want) > 5;
            } // single ones get lost anywhere
            k.asked = now;
            if (k.tries < 255)
                ++k.tries;
            u8* e = p + HeadBytes + 9 + n * 8;
            Put(e, c, 4);
            Put(e + 4, want, 4);
            if (++n == MostEntries)
                flush();
        }
        flush();
        if (less && window > 2) {
            window = window * 3 / 4;
            grown = 0;
        }
    }
    void Tick(u64 now) {
        for (u32 i = 0; i < Peers; ++i) {
            Them& t = them[i];
            if (t.state == Nobody || t.silent)
                continue;
            // Until he knows ours and we know his; then now and then, in case that he picks
            // another.
            const bool settled = t.heard && mine.size && t.told == mine && t.state >= Have;
            if (monster && now - t.offered >= (settled ? 4 * OfferEvery : OfferEvery))
                Offer(i, now);
        }
        if (from < 0)
            return;
        if (now - moved > Stuck || now - began > Longest) {
            them[from].state = Failed;
            from = -1;
            return;
        }
        Request(now);
    }
    // True while we should not say that we are ready.
    bool Hold(u64 now) const {
        for (const Them& t : them) {
            if (t.state == Lookup || t.state == Fetch)
                return true;
            if (t.state != Waiting || t.silent)
                continue;
            if (now - t.since < (t.heard ? Hashing : Silent))
                return true;
        }
        return false;
    }
};
