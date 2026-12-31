#include "ImageIO.h"
#include "PathUtf8.h"
#include "HababIO.h"
#include <fstream>

namespace hg {

namespace {

void be32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x >> 24)); v.push_back(static_cast<uint8_t>(x >> 16));
    v.push_back(static_cast<uint8_t>(x >> 8)); v.push_back(static_cast<uint8_t>(x));
}

void pngChunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
    be32(out, static_cast<uint32_t>(data.size()));
    size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    be32(out, crc32(&out[start], out.size() - start));
}

// zlib stream using fixed-Huffman deflate with a simple LZ77 (hash chain of depth 1).
class BitWriter {
public:
    std::vector<uint8_t> out;
    void bits(uint32_t v, int n) {  // LSB-first
        acc_ |= static_cast<uint64_t>(v) << nbits_;
        nbits_ += n;
        while (nbits_ >= 8) { out.push_back(static_cast<uint8_t>(acc_)); acc_ >>= 8; nbits_ -= 8; }
    }
    void huff(uint32_t code, int n) {  // Huffman codes are MSB-first
        uint32_t r = 0;
        for (int i = 0; i < n; ++i) r |= ((code >> i) & 1u) << (n - 1 - i);
        bits(r, n);
    }
    void flush() { if (nbits_ > 0) { out.push_back(static_cast<uint8_t>(acc_)); acc_ = 0; nbits_ = 0; } }
private:
    uint64_t acc_ = 0;
    int nbits_ = 0;
};

void fixedLit(BitWriter& bw, int sym) {
    if (sym < 144) bw.huff(0x30 + sym, 8);
    else if (sym < 256) bw.huff(0x190 + (sym - 144), 9);
    else if (sym < 280) bw.huff(sym - 256, 7);
    else bw.huff(0xC0 + (sym - 280), 8);
}

void emitLength(BitWriter& bw, int len) {
    static const int base[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const int extra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    int i = 28;
    while (base[i] > len) --i;
    fixedLit(bw, 257 + i);
    if (extra[i]) bw.bits(static_cast<uint32_t>(len - base[i]), extra[i]);
}

void emitDist(BitWriter& bw, int d) {
    static const int base[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const int extra[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    int i = 29;
    while (base[i] > d) --i;
    bw.huff(static_cast<uint32_t>(i), 5);
    if (extra[i]) bw.bits(static_cast<uint32_t>(d - base[i]), extra[i]);
}

std::vector<uint8_t> zlibCompress(const std::vector<uint8_t>& in) {
    BitWriter bw;
    bw.out.push_back(0x78); bw.out.push_back(0x01);
    bw.bits(1, 1);  // BFINAL
    bw.bits(1, 2);  // BTYPE = fixed Huffman
    const size_t n = in.size();
    const int kHashBits = 15;
    std::vector<int64_t> head(1u << kHashBits, -1);
    auto hash = [&](size_t i) {
        uint32_t v = in[i] | (in[i + 1] << 8) | (in[i + 2] << 16);
        return (v * 2654435761u) >> (32 - kHashBits);
    };
    size_t i = 0;
    while (i < n) {
        int bestLen = 0, bestDist = 0;
        if (i + 3 <= n) {
            uint32_t h = hash(i);
            int64_t cand = head[h];
            head[h] = static_cast<int64_t>(i);
            if (cand >= 0 && i - static_cast<size_t>(cand) <= 32768) {
                size_t c = static_cast<size_t>(cand);
                int len = 0;
                while (len < 258 && i + len < n && in[c + len] == in[i + len]) ++len;
                if (len >= 3) { bestLen = len; bestDist = static_cast<int>(i - c); }
            }
        }
        if (bestLen) {
            emitLength(bw, bestLen);
            emitDist(bw, bestDist);
            for (size_t k = 1; k < static_cast<size_t>(bestLen) && i + k + 3 <= n; ++k) head[hash(i + k)] = static_cast<int64_t>(i + k);
            i += bestLen;
        } else {
            fixedLit(bw, in[i]);
            ++i;
        }
    }
    fixedLit(bw, 256);
    bw.flush();
    uint32_t a = 1, b = 0;
    for (uint8_t c : in) { a = (a + c) % 65521; b = (b + a) % 65521; }
    be32(bw.out, (b << 16) | a);
    return bw.out;
}

} // namespace

std::vector<uint8_t> encodePng(const uint8_t* rgba, int w, int h) {
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    be32(ihdr, static_cast<uint32_t>(w)); be32(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8); ihdr.push_back(6); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    pngChunk(out, "IHDR", ihdr);
    // Filter type 1 (Sub) per row improves LZ matches on smooth gradients.
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (w * 4 + 1));
    for (int y = 0; y < h; ++y) {
        raw.push_back(1);
        const uint8_t* row = rgba + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w * 4; ++x) raw.push_back(static_cast<uint8_t>(row[x] - (x >= 4 ? row[x - 4] : 0)));
    }
    pngChunk(out, "IDAT", zlibCompress(raw));
    pngChunk(out, "IEND", {});
    return out;
}

bool writePng(const std::string& path, const uint8_t* rgba, int w, int h, std::string& err) {
    if (w <= 0 || h <= 0) { err = "invalid image size"; return false; }
    std::vector<uint8_t> png = encodePng(rgba, w, h);
    std::ofstream f(u8(path), std::ios::binary);
    if (!f) { err = "cannot write " + path; return false; }
    f.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    return static_cast<bool>(f);
}

bool writePpm(const std::string& path, const uint8_t* rgba, int w, int h, std::string& err) {
    std::ofstream f(u8(path), std::ios::binary);
    if (!f) { err = "cannot write " + path; return false; }
    f << "P6\n" << w << ' ' << h << "\n255\n";
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) f.write(reinterpret_cast<const char*>(rgba + i * 4), 3);
    return static_cast<bool>(f);
}

} // namespace hg
