// Reads the ZIP of a release and writes a ZIP of logs. Only what those two need.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace zip {

inline uint32_t Crc(const uint8_t* p, size_t n) {
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    uint32_t c = ~0u;
    while (n--) c = table[(c ^ *p++) & 255] ^ (c >> 8);
    return ~c;
}

// ---- Deflate (RFC 1951) ----
struct Bits {
    const uint8_t *at, *end;
    uint64_t hold = 0;
    int count = 0, past = 0;
    void Fill() {
        while (count <= 56) {
            if (at < end) hold |= (uint64_t)*at++ << count;
            else past += 8;
            count += 8;
        }
    }
    uint32_t Take(int n) {
        if (count < n) Fill();
        const uint32_t v = (uint32_t)(hold & ((1ull << n) - 1));
        hold >>= n, count -= n;
        return v;
    }
    bool Over() const { return past > count; } // read more than there was
};

struct Codes {
    static constexpr int FAST = 10;
    uint16_t fast[1 << FAST], count[16], symbol[288];
    bool Build(const uint8_t* length, int n) {
        memset(count, 0, sizeof(count));
        for (int i = 0; i < n; i++) count[length[i]]++;
        count[0] = 0;
        int left = 1;
        for (int i = 1; i < 16; i++) if ((left = left * 2 - count[i]) < 0) return false;
        uint16_t first[16], next[16];
        first[1] = 0;
        for (int i = 1; i < 15; i++) first[i + 1] = first[i] + count[i];
        uint32_t code = 0;
        for (int i = 1; i < 16; i++) next[i] = (uint16_t)code, code = (code + count[i]) << 1;
        memset(fast, 0, sizeof(fast));
        for (int i = 0; i < n; i++) {
            const int len = length[i];
            if (!len) continue;
            symbol[first[len]++] = (uint16_t)i;
            uint32_t c = next[len]++, turned = 0;
            if (len > FAST) continue;
            for (int k = 0; k < len; k++) turned |= (c >> k & 1) << (len - 1 - k);
            for (; turned < 1u << FAST; turned += 1u << len) fast[turned] = (uint16_t)(i << 4 | len);
        }
        return true;
    }
    int Read(Bits& in) const {
        if (in.count < 16) in.Fill();
        if (const uint16_t f = fast[in.hold & ((1 << FAST) - 1)]) {
            in.hold >>= f & 15, in.count -= f & 15;
            return f >> 4;
        }
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; len++) {
            code |= in.Take(1);
            if (code - first < count[len]) return symbol[index + code - first];
            index += count[len], first = (first + count[len]) << 1, code <<= 1;
        }
        return -1;
    }
};

inline bool Inflate(const uint8_t* from, size_t size, uint8_t* to, size_t room) {
    static constexpr uint16_t LEN[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr uint8_t LEN_MORE[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr uint16_t FAR_[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static constexpr uint8_t FAR_MORE[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    Bits in{from, from + size};
    size_t out = 0;
    Codes words, fars;
    for (bool last = false; !last;) {
        last = in.Take(1);
        const uint32_t kind = in.Take(2);
        if (kind == 0) {
            in.Take(in.count & 7);
            const uint32_t n = in.Take(16), inverse = in.Take(16);
            if ((n ^ 0xFFFF) != inverse || n > room - out) return false;
            for (uint32_t i = 0; i < n; i++) to[out++] = (uint8_t)in.Take(8);
            if (in.Over()) return false;
            continue;
        }
        uint8_t length[320] = {};
        if (kind == 1) {
            for (int i = 0; i < 288; i++) length[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            words.Build(length, 288);
            memset(length, 5, 30);
            fars.Build(length, 30);
        } else if (kind == 2) {
            const int nw = in.Take(5) + 257, nf = in.Take(5) + 1, nc = in.Take(4) + 4;
            static constexpr uint8_t ORDER[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            for (int i = 0; i < nc; i++) length[ORDER[i]] = (uint8_t)in.Take(3);
            if (nw > 286 || nf > 30 || !words.Build(length, 19)) return false;
            memset(length, 0, sizeof(length));
            for (int i = 0; i < nw + nf;) {
                const int s = words.Read(in);
                if (s < 0 || in.Over()) return false;
                if (s < 16) { length[i++] = (uint8_t)s; continue; }
                if (s == 16 && !i) return false;
                const uint8_t v = s == 16 ? length[i - 1] : 0;
                int n = s == 16 ? 3 + in.Take(2) : s == 17 ? 3 + in.Take(3) : 11 + in.Take(7);
                if (i + n > nw + nf) return false;
                while (n--) length[i++] = v;
            }
            uint8_t far_[30] = {};
            memcpy(far_, length + nw, nf);
            if (!words.Build(length, nw) || !fars.Build(far_, nf)) return false;
        } else return false;
        for (;;) {
            int s = words.Read(in);
            if (s < 0 || in.Over()) return false;
            if (s < 256) {
                if (out >= room) return false;
                to[out++] = (uint8_t)s;
                continue;
            }
            if (s == 256) break;
            if ((s -= 257) >= 29) return false;
            const size_t n = LEN[s] + in.Take(LEN_MORE[s]);
            const int f = fars.Read(in);
            if (f < 0 || f >= 30) return false;
            const size_t back = FAR_[f] + in.Take(FAR_MORE[f]);
            if (back > out || n > room - out) return false;
            for (size_t i = 0; i < n; i++, out++) to[out] = to[out - back];
        }
    }
    return out == room && !in.Over();
}

// ---- Archives ----
struct Entry {
    std::string name;
    uint32_t method = 0, packed = 0, size = 0, crc = 0, at = 0;
};
template <typename T> T Get(const uint8_t* p) { T v; memcpy(&v, p, sizeof(v)); return v; }

inline bool List(const uint8_t* data, size_t size, std::vector<Entry>* out) {
    if (size < 22) return false;
    size_t end = size - 22;
    for (size_t low = size > 70000 ? size - 70000 : 0; Get<uint32_t>(data + end) != 0x06054B50; end--) if (end == low) return false;
    size_t at = Get<uint32_t>(data + end + 16);
    for (int n = Get<uint16_t>(data + end + 10); n--;) {
        if (at + 46 > size || Get<uint32_t>(data + at) != 0x02014B50) return false;
        const uint32_t name = Get<uint16_t>(data + at + 28), rest = Get<uint16_t>(data + at + 30) + Get<uint16_t>(data + at + 32);
        if (at + 46 + name + rest > size) return false;
        Entry e{std::string((const char*)data + at + 46, name), Get<uint16_t>(data + at + 10), Get<uint32_t>(data + at + 20), Get<uint32_t>(data + at + 24), Get<uint32_t>(data + at + 16), Get<uint32_t>(data + at + 42)};
        out->push_back(std::move(e));
        at += 46 + name + rest;
    }
    return true;
}

inline bool Unpack(const uint8_t* data, size_t size, const Entry& e, std::vector<uint8_t>* out) {
    if ((size_t)e.at + 30 > size || Get<uint32_t>(data + e.at) != 0x04034B50) return false;
    const size_t from = (size_t)e.at + 30 + Get<uint16_t>(data + e.at + 26) + Get<uint16_t>(data + e.at + 28);
    if (from + e.packed > size || e.size > 256u << 20) return false;
    out->resize(e.size);
    if (e.method == 0) {
        if (e.packed != e.size) return false;
        memcpy(out->data(), data + from, e.size);
    } else if (e.method != 8 || !Inflate(data + from, e.packed, out->data(), e.size)) return false;
    return Crc(out->data(), out->size()) == e.crc;
}

// Stored, not packed.
struct Writer {
    std::string file, index;
    int count = 0;
    void Add(const std::string& name, const std::string& data) {
        std::string h;
        auto put = [&h](uint32_t v, int n) { h.append((const char*)&v, n); };
        const uint32_t at = (uint32_t)file.size(), crc = Crc((const uint8_t*)data.data(), data.size());
        auto common = [&] { put(20, 2), put(0x800, 2), put(0, 2), put(0, 2), put(0x21, 2), put(crc, 4), put((uint32_t)data.size(), 4), put((uint32_t)data.size(), 4), put((uint32_t)name.size(), 2), put(0, 2); };
        put(0x04034B50, 4), common();
        file += h + name + data, h.clear();
        put(0x02014B50, 4), put(20, 2), common(), put(0, 2), put(0, 2), put(0, 2), put(0, 4), put(at, 4);
        index += h + name, count++;
    }
    std::string Done() {
        std::string h;
        auto put = [&h](uint32_t v, int n) { h.append((const char*)&v, n); };
        put(0x06054B50, 4), put(0, 4), put(count, 2), put(count, 2), put((uint32_t)index.size(), 4), put((uint32_t)file.size(), 4), put(0, 2);
        return file + index + h;
    }
};

} // namespace zip
