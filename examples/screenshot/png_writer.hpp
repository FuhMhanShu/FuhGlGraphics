#pragma once

// Minimal dependency-free PNG writer for the doc/CI screenshots (no libpng/zlib).
//
// Writes 8-bit RGB (when every alpha is 255) or RGBA with per-row adaptive filtering
// (None/Sub/Up/Average/Paeth, smallest sum of absolute residuals) and a real DEFLATE
// stream: greedy LZ77 over a 32 KiB window with hash chains + dynamic Huffman blocks.
// Lossless: the pixels are byte-identical to the frame buffer, so the CI perceptual
// diff (docs/screenshot_diff.py) is unaffected. A 1280x720 render is typically
// 0.1-1 MB instead of the 3.7 MB of uncompressed ("stored") blocks this file used to emit.
//
// Every successful write prints one uniform line, so each demo reports how long it took:
//   [demo] wrote out.png  1280x720  412 KB  after 3.85 s
// (time since process start: scene build + bake + render + encode).

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <queue>
#include <vector>

namespace fuhglgraphics::screenshot {

namespace detail {

/// Process start (static initialisation happens before main), for the timing line.
inline const std::chrono::steady_clock::time_point kProcessStart = std::chrono::steady_clock::now();

inline uint32_t crc32(const unsigned char* data, size_t len) {
    static uint32_t table[256];
    static bool filled = false;
    if (!filled) {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
            table[n] = c;
        }
        filled = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

inline uint32_t adler32(const unsigned char* data, size_t len) {
    uint32_t a = 1, b = 0;
    while (len > 0) {
        const size_t n = len < 5552 ? len : 5552; // no overflow before the modulo
        for (size_t i = 0; i < n; ++i) {
            a += data[i];
            b += a;
        }
        a %= 65521;
        b %= 65521;
        data += n;
        len -= n;
    }
    return (b << 16) | a;
}

inline void putU32(std::vector<unsigned char>& out, uint32_t v) {
    out.push_back(static_cast<unsigned char>(v >> 24));
    out.push_back(static_cast<unsigned char>(v >> 16));
    out.push_back(static_cast<unsigned char>(v >> 8));
    out.push_back(static_cast<unsigned char>(v));
}

inline void putChunk(std::vector<unsigned char>& out, const char type[4], const std::vector<unsigned char>& data) {
    putU32(out, static_cast<uint32_t>(data.size()));
    const size_t typePos = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    putU32(out, crc32(out.data() + typePos, 4 + data.size()));
}

// ---- DEFLATE (RFC 1951) ---------------------------------------------------------------

struct BitWriter {
    std::vector<unsigned char>& out;
    uint64_t acc = 0;
    int n = 0;
    explicit BitWriter(std::vector<unsigned char>& o) : out(o) {}
    void put(uint32_t bits, int count) { // LSB first
        acc |= static_cast<uint64_t>(bits) << n;
        n += count;
        while (n >= 8) {
            out.push_back(static_cast<unsigned char>(acc));
            acc >>= 8;
            n -= 8;
        }
    }
    void putCode(uint32_t code, int len) { // Huffman codes are sent MSB first
        uint32_t r = 0;
        for (int i = 0; i < len; ++i) r |= ((code >> i) & 1u) << (len - 1 - i);
        put(r, len);
    }
    void flush() {
        if (n > 0) out.push_back(static_cast<unsigned char>(acc));
        acc = 0;
        n = 0;
    }
};

/// Huffman code lengths (limited to maxLen) for the given frequencies. At least two
/// symbols get a code, so every tree is complete.
inline std::vector<int> huffmanLengths(std::vector<uint32_t> freq, int maxLen) {
    const int n = static_cast<int>(freq.size());
    int used = 0;
    for (uint32_t f : freq) used += f ? 1 : 0;
    for (int i = 0; i < n && used < 2; ++i)
        if (!freq[i]) {
            freq[i] = 1;
            ++used;
        }
    std::vector<int> len(n, 0);
    for (;;) {
        struct Node {
            uint64_t w;
            int id;
        };
        auto cmp = [](const Node& a, const Node& b) { return a.w > b.w || (a.w == b.w && a.id > b.id); };
        std::priority_queue<Node, std::vector<Node>, decltype(cmp)> pq(cmp);
        std::vector<int> parent(2 * n, -1);
        for (int i = 0; i < n; ++i)
            if (freq[i]) pq.push({freq[i], i});
        int next = n;
        while (pq.size() > 1) {
            const Node a = pq.top();
            pq.pop();
            const Node b = pq.top();
            pq.pop();
            parent[a.id] = next;
            parent[b.id] = next;
            pq.push({a.w + b.w, next++});
        }
        int longest = 0;
        for (int i = 0; i < n; ++i) {
            len[i] = 0;
            if (!freq[i]) continue;
            for (int p = parent[i]; p != -1; p = parent[p]) ++len[i];
            longest = std::max(longest, len[i]);
        }
        if (longest <= maxLen) return len;
        for (uint32_t& f : freq) // flatten the distribution and retry
            if (f) f = (f >> 1) | 1u;
    }
}

inline std::vector<uint32_t> canonicalCodes(const std::vector<int>& len) {
    int maxLen = 0;
    for (int l : len) maxLen = std::max(maxLen, l);
    std::vector<uint32_t> count(maxLen + 2, 0), next(maxLen + 2, 0);
    for (int l : len)
        if (l) ++count[l];
    uint32_t code = 0;
    for (int b = 1; b <= maxLen + 1; ++b) {
        code = (code + count[b - 1]) << 1;
        next[b] = code;
    }
    std::vector<uint32_t> codes(len.size(), 0);
    for (size_t i = 0; i < len.size(); ++i)
        if (len[i]) codes[i] = next[len[i]]++;
    return codes;
}

struct Token {
    uint16_t litOrLen; // literal byte, or match length 3..258
    uint16_t dist;     // 0 = literal
};

inline int lengthSymbol(int len, int& extraBits, int& extraVal) {
    static const int base[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const int ext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    int i = 28;
    while (base[i] > len) --i;
    extraBits = ext[i];
    extraVal = len - base[i];
    return 257 + i;
}

inline int distSymbol(int dist, int& extraBits, int& extraVal) {
    static const int base[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    int i = 29;
    while (base[i] > dist) --i;
    extraBits = i < 4 ? 0 : (i / 2 - 1);
    extraVal = dist - base[i];
    return i;
}

inline std::vector<Token> lz77(const std::vector<unsigned char>& in) {
    constexpr int kWindow = 32768, kHashBits = 16, kMaxChain = 48, kNice = 128;
    const size_t n = in.size();
    std::vector<int32_t> head(1u << kHashBits, -1), prev(n, -1);
    auto hash = [&](size_t i) {
        return ((static_cast<uint32_t>(in[i]) << 16 | static_cast<uint32_t>(in[i + 1]) << 8 | in[i + 2]) * 2654435761u) >>
               (32 - kHashBits);
    };
    auto insert = [&](size_t i) {
        if (i + 2 >= n) return;
        const uint32_t h = hash(i);
        prev[i] = head[h];
        head[h] = static_cast<int32_t>(i);
    };
    std::vector<Token> tokens;
    tokens.reserve(n / 2);
    size_t i = 0;
    while (i < n) {
        int bestLen = 0, bestDist = 0;
        if (i + 2 < n) {
            const size_t maxLen = std::min<size_t>(258, n - i);
            int chain = kMaxChain;
            for (int32_t c = head[hash(i)]; c >= 0 && i - static_cast<size_t>(c) <= kWindow && chain-- > 0; c = prev[c]) {
                if (in[c + bestLen] != in[i + bestLen]) continue;
                size_t l = 0;
                while (l < maxLen && in[c + l] == in[i + l]) ++l;
                if (static_cast<int>(l) > bestLen) {
                    bestLen = static_cast<int>(l);
                    bestDist = static_cast<int>(i - c);
                    if (bestLen >= kNice || l == maxLen) break;
                }
            }
        }
        if (bestLen >= 3) {
            tokens.push_back({static_cast<uint16_t>(bestLen), static_cast<uint16_t>(bestDist)});
            for (int k = 0; k < bestLen; ++k) insert(i + k);
            i += bestLen;
        } else {
            tokens.push_back({in[i], 0});
            insert(i);
            ++i;
        }
    }
    return tokens;
}

inline void writeDynamicBlock(BitWriter& bw, const Token* t, size_t count, bool final) {
    std::vector<uint32_t> lf(286, 0), df(30, 0);
    int eb, ev;
    for (size_t k = 0; k < count; ++k) {
        if (t[k].dist == 0) ++lf[t[k].litOrLen];
        else {
            ++lf[lengthSymbol(t[k].litOrLen, eb, ev)];
            ++df[distSymbol(t[k].dist, eb, ev)];
        }
    }
    lf[256] = 1;
    const std::vector<int> ll = huffmanLengths(lf, 15), dl = huffmanLengths(df, 15);
    int hlit = 286, hdist = 30;
    while (hlit > 257 && ll[hlit - 1] == 0) --hlit;
    while (hdist > 1 && dl[hdist - 1] == 0) --hdist;

    // Run-length encode the concatenated code lengths (symbols 16/17/18).
    std::vector<int> all(ll.begin(), ll.begin() + hlit);
    all.insert(all.end(), dl.begin(), dl.begin() + hdist);
    struct Cl {
        int sym, extra;
    };
    std::vector<Cl> cls;
    for (size_t k = 0; k < all.size();) {
        size_t run = 1;
        while (k + run < all.size() && all[k + run] == all[k]) ++run;
        if (all[k] == 0 && run >= 3) {
            const size_t r = std::min<size_t>(run, 138);
            cls.push_back(r <= 10 ? Cl{17, static_cast<int>(r - 3)} : Cl{18, static_cast<int>(r - 11)});
            k += r;
        } else if (all[k] != 0 && run >= 4) {
            cls.push_back({all[k], 0});
            const size_t r = std::min<size_t>(run - 1, 6);
            cls.push_back({16, static_cast<int>(r - 3)});
            k += 1 + r;
        } else {
            cls.push_back({all[k], 0});
            ++k;
        }
    }
    std::vector<uint32_t> cf(19, 0);
    for (const Cl& c : cls) ++cf[c.sym];
    const std::vector<int> cl = huffmanLengths(cf, 7);
    static const int order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    int hclen = 19;
    while (hclen > 4 && cl[order[hclen - 1]] == 0) --hclen;

    const std::vector<uint32_t> lc = canonicalCodes(ll), dc = canonicalCodes(dl), cc = canonicalCodes(cl);
    bw.put(final ? 1 : 0, 1);
    bw.put(2, 2); // dynamic Huffman
    bw.put(static_cast<uint32_t>(hlit - 257), 5);
    bw.put(static_cast<uint32_t>(hdist - 1), 5);
    bw.put(static_cast<uint32_t>(hclen - 4), 4);
    for (int k = 0; k < hclen; ++k) bw.put(static_cast<uint32_t>(cl[order[k]]), 3);
    for (const Cl& c : cls) {
        bw.putCode(cc[c.sym], cl[c.sym]);
        if (c.sym == 16) bw.put(static_cast<uint32_t>(c.extra), 2);
        else if (c.sym == 17) bw.put(static_cast<uint32_t>(c.extra), 3);
        else if (c.sym == 18) bw.put(static_cast<uint32_t>(c.extra), 7);
    }
    for (size_t k = 0; k < count; ++k) {
        if (t[k].dist == 0) {
            bw.putCode(lc[t[k].litOrLen], ll[t[k].litOrLen]);
        } else {
            const int ls = lengthSymbol(t[k].litOrLen, eb, ev);
            bw.putCode(lc[ls], ll[ls]);
            if (eb) bw.put(static_cast<uint32_t>(ev), eb);
            const int ds = distSymbol(t[k].dist, eb, ev);
            bw.putCode(dc[ds], dl[ds]);
            if (eb) bw.put(static_cast<uint32_t>(ev), eb);
        }
    }
    bw.putCode(lc[256], ll[256]);
}

/// zlib stream (RFC 1950) of `raw`.
inline std::vector<unsigned char> zlibCompress(const std::vector<unsigned char>& raw) {
    std::vector<unsigned char> z;
    z.push_back(0x78);
    z.push_back(0xDA); // deflate, 32K window, "max compression" level hint
    const std::vector<Token> tokens = lz77(raw);
    BitWriter bw(z);
    constexpr size_t kBlock = 1u << 16;
    if (tokens.empty()) {
        writeDynamicBlock(bw, nullptr, 0, true);
    } else {
        for (size_t s = 0; s < tokens.size(); s += kBlock) {
            const size_t c = std::min(kBlock, tokens.size() - s);
            writeDynamicBlock(bw, tokens.data() + s, c, s + c == tokens.size());
        }
    }
    bw.flush();
    putU32(z, adler32(raw.data(), raw.size()));
    return z;
}

inline int paeth(int a, int b, int c) {
    const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

} // namespace detail

/// @brief Writes an 8-bit RGBA image as PNG (bottom-up `rgba` buffer, row 0 = bottom).
/// Stored as RGB when the image is fully opaque. Returns false on I/O error.
inline bool writePng(const char* path, const unsigned char* rgba, int width, int height) {
    if (!path || !rgba || width <= 0 || height <= 0) return false;
    const size_t pixels = static_cast<size_t>(width) * height;
    bool opaque = true;
    for (size_t i = 0; i < pixels && opaque; ++i) opaque = rgba[4 * i + 3] == 255;
    const int bpp = opaque ? 3 : 4;
    const size_t stride = static_cast<size_t>(width) * bpp;

    // Scanlines top row first, each with the filter that gives the smallest residuals.
    std::vector<unsigned char> raw;
    raw.reserve(static_cast<size_t>(height) * (1 + stride));
    std::vector<unsigned char> cur(stride), prev(stride, 0), cand(stride), best(stride);
    for (int y = height - 1; y >= 0; --y) {
        const unsigned char* src = rgba + static_cast<size_t>(y) * 4 * width;
        for (int x = 0; x < width; ++x)
            for (int c = 0; c < bpp; ++c) cur[static_cast<size_t>(x) * bpp + c] = src[4 * x + c];
        uint64_t bestCost = ~0ull;
        int bestType = 0;
        for (int type = 0; type < 5; ++type) {
            uint64_t cost = 0;
            for (size_t i = 0; i < stride; ++i) {
                const int a = i >= static_cast<size_t>(bpp) ? cur[i - bpp] : 0;
                const int b = prev[i];
                const int c = i >= static_cast<size_t>(bpp) ? prev[i - bpp] : 0;
                int pred = 0;
                switch (type) {
                case 1: pred = a; break;
                case 2: pred = b; break;
                case 3: pred = (a + b) >> 1; break;
                case 4: pred = detail::paeth(a, b, c); break;
                default: break;
                }
                const unsigned char v = static_cast<unsigned char>(cur[i] - pred);
                cand[i] = v;
                cost += v < 128 ? v : 256 - v;
            }
            if (cost < bestCost) {
                bestCost = cost;
                bestType = type;
                best.swap(cand);
            }
        }
        raw.push_back(static_cast<unsigned char>(bestType));
        raw.insert(raw.end(), best.begin(), best.end());
        prev.swap(cur);
    }

    std::vector<unsigned char> png;
    const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    png.insert(png.end(), sig, sig + 8);

    std::vector<unsigned char> ihdr;
    detail::putU32(ihdr, static_cast<uint32_t>(width));
    detail::putU32(ihdr, static_cast<uint32_t>(height));
    ihdr.push_back(8);                          // bit depth
    ihdr.push_back(opaque ? 2 : 6);             // color type RGB / RGBA
    ihdr.push_back(0);                          // compression
    ihdr.push_back(0);                          // filter
    ihdr.push_back(0);                          // interlace
    detail::putChunk(png, "IHDR", ihdr);
    detail::putChunk(png, "IDAT", detail::zlibCompress(raw));
    detail::putChunk(png, "IEND", {});

    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    if (ok) {
        const double secs =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - detail::kProcessStart).count();
        std::printf("[demo] wrote %s  %dx%d  %zu KB  after %.2f s\n", path, width, height, png.size() / 1024, secs);
        std::fflush(stdout);
    }
    return ok;
}

} // namespace fuhglgraphics::screenshot
