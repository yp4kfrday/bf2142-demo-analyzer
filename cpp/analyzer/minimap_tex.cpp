#include "minimap_tex.h"

#include "game_state.h"
#include "safe_mem.h"

#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

namespace ui {

namespace {

std::string ToLowerAsciiStr(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back((ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + ('a' - 'A')) : static_cast<char>(ch));
    }
    return out;
}

std::string NormalizeZipPath(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        if (ch == '\\') {
            out.push_back('/');
        } else if (ch >= 'A' && ch <= 'Z') {
            out.push_back(static_cast<char>(ch + ('a' - 'A')));
        } else {
            out.push_back(static_cast<char>(ch));
        }
    }
    while (!out.empty() && out.front() == '/') {
        out.erase(out.begin());
    }
    return out;
}

bool ReadWholeFile(const std::string& path, std::vector<uint8_t>& out) {
    out.clear();
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f.is_open()) {
        return false;
    }
    const std::streamoff sz = f.tellg();
    if (sz <= 0 || sz > 64 * 1024 * 1024) {
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

// ============================================================================
// Self-contained RFC-1951 Raw Deflate Decompressor (zero external dependencies)
// ============================================================================

struct BitReader {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t bytePos = 0;
    uint32_t bitBuf = 0;
    int bitCount = 0;

    bool EnsureBits(int n) {
        while (bitCount < n) {
            if (bytePos >= size) {
                return false;
            }
            bitBuf |= static_cast<uint32_t>(data[bytePos++]) << bitCount;
            bitCount += 8;
        }
        return true;
    }

    bool ReadBits(int n, uint32_t& out) {
        if (n == 0) {
            out = 0;
            return true;
        }
        if (!EnsureBits(n)) {
            return false;
        }
        out = bitBuf & ((1u << n) - 1u);
        bitBuf >>= n;
        bitCount -= n;
        return true;
    }

    void AlignToByte() {
        const int drop = bitCount & 7;
        bitBuf >>= drop;
        bitCount -= drop;
    }

    bool ReadAlignedU16(uint16_t& out) {
        AlignToByte();
        uint32_t lo = 0, hi = 0;
        if (!ReadBits(8, lo) || !ReadBits(8, hi)) {
            return false;
        }
        out = static_cast<uint16_t>(lo | (hi << 8));
        return true;
    }
};

struct HuffTable {
    static constexpr int kMaxBits = 15;
    int counts[kMaxBits + 1] = {};
    int offsets[kMaxBits + 1] = {};
    uint16_t symbols[288] = {};
    int maxLen = 0;

    bool Build(const uint8_t* lengths, int numSymbols) {
        std::memset(counts, 0, sizeof(counts));
        maxLen = 0;
        for (int i = 0; i < numSymbols; ++i) {
            const int len = lengths[i];
            if (len > kMaxBits) {
                return false;
            }
            if (len > 0) {
                ++counts[len];
                if (len > maxLen) maxLen = len;
            }
        }
        if (maxLen == 0) {
            return true;
        }
        int total = 0;
        for (int bits = 1; bits <= kMaxBits; ++bits) {
            offsets[bits] = total;
            total += counts[bits];
        }
        if (total > 288) {
            return false;
        }
        int nextPos[kMaxBits + 1];
        std::memcpy(nextPos, offsets, sizeof(nextPos));
        for (int i = 0; i < numSymbols; ++i) {
            const int len = lengths[i];
            if (len > 0) {
                symbols[nextPos[len]++] = static_cast<uint16_t>(i);
            }
        }
        return true;
    }

    bool Decode(BitReader& br, int& outSym) const {
        int code = 0;
        int first = 0;
        for (int len = 1; len <= maxLen; ++len) {
            uint32_t bit = 0;
            if (!br.ReadBits(1, bit)) {
                return false;
            }
            code |= static_cast<int>(bit);
            const int count = counts[len];
            if (code - count < first) {
                outSym = symbols[offsets[len] + (code - first)];
                return true;
            }
            first = (first + count) << 1;
            code <<= 1;
        }
        return false;
    }
};

bool InflateRaw(const uint8_t* src, size_t srcSize, std::vector<uint8_t>& out, size_t maxOutSize) {
    out.clear();
    if (maxOutSize > 0 && maxOutSize <= 64u * 1024u * 1024u) {
        out.reserve(maxOutSize);
    }

    static constexpr uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    static constexpr uint8_t kCodeLenOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    BitReader br{src, srcSize, 0, 0, 0};
    uint32_t bfinal = 0;

    do {
        uint32_t btype = 0;
        if (!br.ReadBits(1, bfinal) || !br.ReadBits(2, btype)) {
            return false;
        }

        if (btype == 0) {
            uint16_t len = 0, nlen = 0;
            if (!br.ReadAlignedU16(len) || !br.ReadAlignedU16(nlen)) {
                return false;
            }
            if (static_cast<uint16_t>(len ^ 0xFFFFu) != nlen) {
                return false;
            }
            if (out.size() + len > maxOutSize) {
                return false;
            }
            for (uint16_t i = 0; i < len; ++i) {
                uint32_t b = 0;
                if (!br.ReadBits(8, b)) {
                    return false;
                }
                out.push_back(static_cast<uint8_t>(b));
            }
        } else if (btype == 1 || btype == 2) {
            HuffTable litLenTbl{};
            HuffTable distTbl{};

            if (btype == 1) {
                uint8_t litLens[288];
                for (int i = 0; i <= 143; ++i) litLens[i] = 8;
                for (int i = 144; i <= 255; ++i) litLens[i] = 9;
                for (int i = 256; i <= 279; ++i) litLens[i] = 7;
                for (int i = 280; i <= 287; ++i) litLens[i] = 8;
                uint8_t distLens[32];
                std::memset(distLens, 5, sizeof(distLens));
                if (!litLenTbl.Build(litLens, 288) || !distTbl.Build(distLens, 32)) {
                    return false;
                }
            } else {
                uint32_t hlit = 0, hdist = 0, hclen = 0;
                if (!br.ReadBits(5, hlit) || !br.ReadBits(5, hdist) || !br.ReadBits(4, hclen)) {
                    return false;
                }
                const int numLit = static_cast<int>(hlit) + 257;
                const int numDist = static_cast<int>(hdist) + 1;
                const int numCodeLen = static_cast<int>(hclen) + 4;
                if (numLit > 286 || numDist > 30) {
                    return false;
                }

                uint8_t codeLens[19] = {};
                for (int i = 0; i < numCodeLen; ++i) {
                    uint32_t v = 0;
                    if (!br.ReadBits(3, v)) {
                        return false;
                    }
                    codeLens[kCodeLenOrder[i]] = static_cast<uint8_t>(v);
                }
                HuffTable clTbl{};
                if (!clTbl.Build(codeLens, 19)) {
                    return false;
                }

                uint8_t allLens[286 + 32] = {};
                int idx = 0;
                const int totalCodes = numLit + numDist;
                while (idx < totalCodes) {
                    int sym = 0;
                    if (!clTbl.Decode(br, sym)) {
                        return false;
                    }
                    if (sym < 16) {
                        allLens[idx++] = static_cast<uint8_t>(sym);
                    } else if (sym == 16) {
                        if (idx == 0) return false;
                        uint32_t rep = 0;
                        if (!br.ReadBits(2, rep)) return false;
                        const int count = static_cast<int>(rep) + 3;
                        const uint8_t prev = allLens[idx - 1];
                        if (idx + count > totalCodes) return false;
                        for (int k = 0; k < count; ++k) allLens[idx++] = prev;
                    } else if (sym == 17) {
                        uint32_t rep = 0;
                        if (!br.ReadBits(3, rep)) return false;
                        const int count = static_cast<int>(rep) + 3;
                        if (idx + count > totalCodes) return false;
                        for (int k = 0; k < count; ++k) allLens[idx++] = 0;
                    } else if (sym == 18) {
                        uint32_t rep = 0;
                        if (!br.ReadBits(7, rep)) return false;
                        const int count = static_cast<int>(rep) + 11;
                        if (idx + count > totalCodes) return false;
                        for (int k = 0; k < count; ++k) allLens[idx++] = 0;
                    } else {
                        return false;
                    }
                }
                if (!litLenTbl.Build(allLens, numLit) || !distTbl.Build(allLens + numLit, numDist)) {
                    return false;
                }
            }

            while (true) {
                int sym = 0;
                if (!litLenTbl.Decode(br, sym)) {
                    return false;
                }
                if (sym < 256) {
                    if (out.size() >= maxOutSize) return false;
                    out.push_back(static_cast<uint8_t>(sym));
                } else if (sym == 256) {
                    break;
                } else if (sym <= 285) {
                    const int lenIdx = sym - 257;
                    uint32_t extra = 0;
                    if (!br.ReadBits(kLenExtra[lenIdx], extra)) return false;
                    const size_t length = static_cast<size_t>(kLenBase[lenIdx]) + extra;

                    int distSym = 0;
                    if (!distTbl.Decode(br, distSym) || distSym >= 30) return false;
                    uint32_t dExtra = 0;
                    if (!br.ReadBits(kDistExtra[distSym], dExtra)) return false;
                    const size_t dist = static_cast<size_t>(kDistBase[distSym]) + dExtra;

                    if (dist == 0 || dist > out.size() || out.size() + length > maxOutSize) {
                        return false;
                    }
                    for (size_t k = 0; k < length; ++k) {
                        out.push_back(out[out.size() - dist]);
                    }
                } else {
                    return false;
                }
            }
        } else {
            return false;
        }
    } while (bfinal == 0);

    return true;
}

// ============================================================================
// Minimal ZIP Reader (Stored + Deflate, case-insensitive entry lookup)
// ============================================================================

inline uint16_t ReadU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t ReadU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool ExtractEntryFromZip(const std::string& zipPath, const std::string& targetEntry, std::vector<uint8_t>& outData) {
    outData.clear();
    std::ifstream f(zipPath, std::ios::binary | std::ios::ate);
    if (!f.is_open()) {
        return false;
    }
    const std::streamoff fileSizeOff = f.tellg();
    if (fileSizeOff < 22) {
        return false;
    }
    const size_t fileSize = static_cast<size_t>(fileSizeOff);

    // Search backwards for End of Central Directory (0x06054B50)
    const size_t searchLen = std::min<size_t>(fileSize, 65557u);
    std::vector<uint8_t> tail(searchLen);
    f.seekg(static_cast<std::streamoff>(fileSize - searchLen), std::ios::beg);
    if (!f.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(searchLen))) {
        return false;
    }

    size_t eocdPos = std::string::npos;
    for (size_t i = searchLen - 22; ; --i) {
        if (ReadU32LE(tail.data() + i) == 0x06054B50u) {
            eocdPos = i;
            break;
        }
        if (i == 0) break;
    }
    if (eocdPos == std::string::npos) {
        return false;
    }

    const uint16_t totalEntries = ReadU16LE(tail.data() + eocdPos + 10);
    const uint32_t cdSize = ReadU32LE(tail.data() + eocdPos + 12);
    const uint32_t cdOffset = ReadU32LE(tail.data() + eocdPos + 16);
    if (static_cast<size_t>(cdOffset) + static_cast<size_t>(cdSize) > fileSize || cdSize > 32u * 1024u * 1024u) {
        return false;
    }

    std::vector<uint8_t> cd(cdSize);
    f.seekg(static_cast<std::streamoff>(cdOffset), std::ios::beg);
    if (!f.read(reinterpret_cast<char*>(cd.data()), static_cast<std::streamsize>(cdSize))) {
        return false;
    }

    const std::string want = NormalizeZipPath(targetEntry);
    size_t pos = 0;
    for (uint16_t idx = 0; idx < totalEntries && pos + 46 <= cdSize; ++idx) {
        if (ReadU32LE(cd.data() + pos) != 0x02014B50u) {
            break;
        }
        const uint16_t method = ReadU16LE(cd.data() + pos + 10);
        const uint32_t compSize = ReadU32LE(cd.data() + pos + 20);
        const uint32_t uncompSize = ReadU32LE(cd.data() + pos + 24);
        const uint16_t nameLen = ReadU16LE(cd.data() + pos + 28);
        const uint16_t extraLen = ReadU16LE(cd.data() + pos + 30);
        const uint16_t commentLen = ReadU16LE(cd.data() + pos + 32);
        const uint32_t localHdrOff = ReadU32LE(cd.data() + pos + 42);

        if (pos + 46 + nameLen > cdSize) {
            break;
        }
        std::string entryName(reinterpret_cast<const char*>(cd.data() + pos + 46), nameLen);
        pos += 46u + nameLen + extraLen + commentLen;

        if (NormalizeZipPath(entryName) != want) {
            continue;
        }
        if (uncompSize == 0 || uncompSize > 32u * 1024u * 1024u || compSize > 32u * 1024u * 1024u) {
            return false;
        }
        if (static_cast<size_t>(localHdrOff) + 30 > fileSize) {
            return false;
        }

        uint8_t lfh[30];
        f.seekg(static_cast<std::streamoff>(localHdrOff), std::ios::beg);
        if (!f.read(reinterpret_cast<char*>(lfh), sizeof(lfh)) || ReadU32LE(lfh) != 0x04034B50u) {
            return false;
        }
        const uint16_t lNameLen = ReadU16LE(lfh + 26);
        const uint16_t lExtraLen = ReadU16LE(lfh + 28);
        const size_t dataOff = static_cast<size_t>(localHdrOff) + 30u + lNameLen + lExtraLen;
        if (dataOff + compSize > fileSize) {
            return false;
        }

        std::vector<uint8_t> compBuf(compSize);
        f.seekg(static_cast<std::streamoff>(dataOff), std::ios::beg);
        if (!f.read(reinterpret_cast<char*>(compBuf.data()), static_cast<std::streamsize>(compSize))) {
            return false;
        }

        if (method == 0) {
            outData = std::move(compBuf);
            return true;
        }
        if (method == 8) {
            return InflateRaw(compBuf.data(), compBuf.size(), outData, static_cast<size_t>(uncompSize) + 64u);
        }
        return false;
    }
    return false;
}

// ============================================================================
// Heightdata.con Parser (Exact BF2142 Playable World XZ Bounds)
// ============================================================================

bool ParseHeightdataBounds(const std::vector<uint8_t>& bytes, MapWorldBounds& outBounds) {
    if (bytes.empty()) {
        return false;
    }
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::istringstream iss(text);
    std::string line;

    bool gotSize = false;
    bool gotScale = false;
    int sizeX = 0, sizeZ = 0;
    float scaleX = 0.0f, scaleY = 0.0f, scaleZ = 0.0f;

    while (std::getline(iss, line)) {
        const std::string lower = ToLowerAsciiStr(line);
        if (!gotSize) {
            const size_t p = lower.find("heightmap.setsize");
            if (p != std::string::npos) {
                int sx = 0, sz = 0;
                if (std::sscanf(line.c_str() + p + 17, "%d %d", &sx, &sz) == 2 && sx >= 65 && sz >= 65) {
                    sizeX = sx;
                    sizeZ = sz;
                    gotSize = true;
                }
            }
        }
        if (gotSize && !gotScale) {
            const size_t p = lower.find("heightmap.setscale");
            if (p != std::string::npos) {
                float rx = 0.0f, ry = 0.0f, rz = 0.0f;
                if (std::sscanf(line.c_str() + p + 18, "%f/%f/%f", &rx, &ry, &rz) == 3 && rx > 0.0f && rz > 0.0f) {
                    scaleX = rx;
                    scaleY = ry;
                    scaleZ = rz;
                    gotScale = true;
                    break;
                }
            }
        }
    }

    if (!gotSize || !gotScale) {
        return false;
    }
    const float worldW = static_cast<float>(sizeX - 1) * scaleX;
    const float worldD = static_cast<float>(sizeZ - 1) * scaleZ;
    if (worldW < 64.0f || worldW > 16384.0f || worldD < 64.0f || worldD > 16384.0f) {
        return false;
    }
    outBounds.minX = -worldW * 0.5f;
    outBounds.maxX = worldW * 0.5f;
    outBounds.minZ = -worldD * 0.5f;
    outBounds.maxZ = worldD * 0.5f;
    outBounds.fromHeightdata = true;
    return true;
}

// ============================================================================
// Native DDS Mip-0 Uploader -> IDirect3DTexture9 (D3DPOOL_MANAGED)
// ============================================================================

IDirect3DTexture9* CreateD3D9TextureFromDDS(IDirect3DDevice9* device, const std::vector<uint8_t>& dds) {
    if (!device || dds.size() < 128) {
        return nullptr;
    }
    if (ReadU32LE(dds.data()) != 0x20534444u) { // "DDS "
        return nullptr;
    }
    const uint32_t hdrSize = ReadU32LE(dds.data() + 4);
    const uint32_t height = ReadU32LE(dds.data() + 12);
    const uint32_t width = ReadU32LE(dds.data() + 16);
    if (hdrSize != 124 || width == 0 || height == 0 || width > 4096 || height > 4096) {
        return nullptr;
    }

    // DDS_PIXELFORMAT starts at byte offset 76 (4-byte magic + 72-byte offset in DDS_HEADER)
    const uint32_t pfFlags = ReadU32LE(dds.data() + 80);
    const uint32_t fourCC = ReadU32LE(dds.data() + 84);
    const uint32_t rgbBitCount = ReadU32LE(dds.data() + 88);
    const uint32_t rMask = ReadU32LE(dds.data() + 92);
    const uint32_t bMask = ReadU32LE(dds.data() + 100);

    const uint8_t* pixelData = dds.data() + 128;
    const size_t availBytes = dds.size() - 128;

    D3DFORMAT d3dFmt = D3DFMT_UNKNOWN;
    bool isBlockCompressed = false;
    uint32_t blockBytes = 0;
    bool expand24To32 = false;
    bool swapRB = false;

    constexpr uint32_t kDdpfFourCC = 0x4u;
    constexpr uint32_t kDdpfRgb = 0x40u;

    if ((pfFlags & kDdpfFourCC) != 0) {
        if (fourCC == 0x31545844u) { // "DXT1"
            d3dFmt = D3DFMT_DXT1;
            isBlockCompressed = true;
            blockBytes = 8;
        } else if (fourCC == 0x33545844u) { // "DXT3"
            d3dFmt = D3DFMT_DXT3;
            isBlockCompressed = true;
            blockBytes = 16;
        } else if (fourCC == 0x35545844u) { // "DXT5"
            d3dFmt = D3DFMT_DXT5;
            isBlockCompressed = true;
            blockBytes = 16;
        } else {
            return nullptr;
        }
    } else if ((pfFlags & kDdpfRgb) != 0) {
        if (rgbBitCount == 32) {
            d3dFmt = D3DFMT_A8R8G8B8;
            swapRB = (rMask == 0x000000FFu && bMask == 0x00FF0000u);
        } else if (rgbBitCount == 24) {
            d3dFmt = D3DFMT_A8R8G8B8;
            expand24To32 = true;
            swapRB = (rMask == 0x000000FFu && bMask == 0x00FF0000u);
        } else {
            return nullptr;
        }
    } else {
        return nullptr;
    }

    IDirect3DTexture9* tex = nullptr;
    if (FAILED(device->CreateTexture(width, height, 1, 0, d3dFmt, D3DPOOL_MANAGED, &tex, nullptr)) || !tex) {
        return nullptr;
    }

    D3DLOCKED_RECT lr{};
    if (FAILED(tex->LockRect(0, &lr, nullptr, 0))) {
        tex->Release();
        return nullptr;
    }

    bool ok = false;
    if (isBlockCompressed) {
        const uint32_t blocksW = std::max(1u, (width + 3u) / 4u);
        const uint32_t blocksH = std::max(1u, (height + 3u) / 4u);
        const size_t srcRowBytes = static_cast<size_t>(blocksW) * blockBytes;
        const size_t needBytes = srcRowBytes * blocksH;
        if (availBytes >= needBytes && lr.Pitch >= static_cast<INT>(srcRowBytes)) {
            uint8_t* dst = static_cast<uint8_t*>(lr.pBits);
            for (uint32_t row = 0; row < blocksH; ++row) {
                std::memcpy(dst + static_cast<size_t>(row) * lr.Pitch,
                            pixelData + static_cast<size_t>(row) * srcRowBytes,
                            srcRowBytes);
            }
            ok = true;
        }
    } else if (expand24To32) {
        const size_t srcRowBytes = static_cast<size_t>(width) * 3u;
        const size_t needBytes = srcRowBytes * height;
        if (availBytes >= needBytes && lr.Pitch >= static_cast<INT>(width * 4u)) {
            uint8_t* dst = static_cast<uint8_t*>(lr.pBits);
            for (uint32_t y = 0; y < height; ++y) {
                const uint8_t* sRow = pixelData + static_cast<size_t>(y) * srcRowBytes;
                uint8_t* dRow = dst + static_cast<size_t>(y) * lr.Pitch;
                for (uint32_t x = 0; x < width; ++x) {
                    const uint8_t c0 = sRow[x * 3 + 0];
                    const uint8_t c1 = sRow[x * 3 + 1];
                    const uint8_t c2 = sRow[x * 3 + 2];
                    if (swapRB) {
                        dRow[x * 4 + 0] = c2;
                        dRow[x * 4 + 1] = c1;
                        dRow[x * 4 + 2] = c0;
                    } else {
                        dRow[x * 4 + 0] = c0;
                        dRow[x * 4 + 1] = c1;
                        dRow[x * 4 + 2] = c2;
                    }
                    dRow[x * 4 + 3] = 255;
                }
            }
            ok = true;
        }
    } else {
        const size_t srcRowBytes = static_cast<size_t>(width) * 4u;
        const size_t needBytes = srcRowBytes * height;
        if (availBytes >= needBytes && lr.Pitch >= static_cast<INT>(srcRowBytes)) {
            uint8_t* dst = static_cast<uint8_t*>(lr.pBits);
            for (uint32_t y = 0; y < height; ++y) {
                const uint8_t* sRow = pixelData + static_cast<size_t>(y) * srcRowBytes;
                uint8_t* dRow = dst + static_cast<size_t>(y) * lr.Pitch;
                if (!swapRB) {
                    std::memcpy(dRow, sRow, srcRowBytes);
                } else {
                    for (uint32_t x = 0; x < width; ++x) {
                        dRow[x * 4 + 0] = sRow[x * 4 + 2];
                        dRow[x * 4 + 1] = sRow[x * 4 + 1];
                        dRow[x * 4 + 2] = sRow[x * 4 + 0];
                        dRow[x * 4 + 3] = sRow[x * 4 + 3];
                    }
                }
            }
            ok = true;
        }
    }

    tex->UnlockRect(0);
    if (!ok) {
        tex->Release();
        return nullptr;
    }
    return tex;
}

bool DirExists(const std::string& path) {
    const DWORD attrs = GetFileAttributesA(path.c_str());
    return (attrs != INVALID_FILE_ATTRIBUTES) && ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

} // namespace

MinimapTextureManager::~MinimapTextureManager() {
    Release();
}

void MinimapTextureManager::Release() {
    if (m_texture) {
        m_texture->Release();
        m_texture = nullptr;
    }
    m_device = nullptr;
    m_loadedLevel.clear();
    m_loadedLevelLower.clear();
    m_bounds = MapWorldBounds{};
}

std::string MinimapTextureManager::GetGameRootDir() {
    char buf[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return {};
    }
    std::string p(buf, len);
    const size_t slash = p.find_last_of("\\/");
    if (slash == std::string::npos) {
        return {};
    }
    return p.substr(0, slash);
}

std::string MinimapTextureManager::ReadActiveLevelName(uintptr_t bf2142Base) {
    if (bf2142Base == 0) {
        return {};
    }
    uintptr_t gamePtr = 0;
    if (!safemem::SafeRead<uintptr_t>(bf2142Base + game::offsets::kGameStatic, gamePtr) ||
        !safemem::IsReadableRange(gamePtr, 0x20)) {
        return {};
    }
    // Verified BF2142.exe v1.51: Game->vt[0xF4]() returns const std::string* of the active level name
    // (called at 0x0077A58D for "Levels/%s/HUD/Minimap/supplyline_%02d.tga")
    uintptr_t strPtr = 0;
    if (!safemem::SafeVCallPtr0(gamePtr, 0xF4, strPtr) || strPtr < safemem::kMinUserAddr) {
        return {};
    }
    std::string raw = safemem::SafeReadStdString(strPtr, 64);
    // Strip any path prefix if present (e.g. "Levels/Camp_Gibraltar" -> "Camp_Gibraltar")
    const size_t slash = raw.find_last_of("\\/");
    if (slash != std::string::npos) {
        raw = raw.substr(slash + 1);
    }
    // Validate simple level folder characters only
    for (unsigned char ch : raw) {
        if (!(std::isalnum(ch) || ch == '_' || ch == '-' || ch == ' ')) {
            return {};
        }
    }
    return raw;
}

bool MinimapTextureManager::LoadForLevel(IDirect3DDevice9* device, const std::string& levelName) {
    if (!device || levelName.empty()) {
        return false;
    }

    const std::string gameRoot = GetGameRootDir();
    if (gameRoot.empty()) {
        return false;
    }

    // Candidate level directories: mods/bf2142/Levels/<level>, plus any other mods/*/Levels/<level>
    std::vector<std::string> levelDirs;
    levelDirs.push_back(gameRoot + "\\mods\\bf2142\\Levels\\" + levelName);
    levelDirs.push_back(gameRoot + "\\mods\\bf2142\\levels\\" + levelName);

    WIN32_FIND_DATAA fd{};
    HANDLE hFind = FindFirstFileA((gameRoot + "\\mods\\*").c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
                std::strcmp(fd.cFileName, ".") != 0 &&
                std::strcmp(fd.cFileName, "..") != 0 &&
                ToLowerAsciiStr(fd.cFileName) != "bf2142") {
                levelDirs.push_back(gameRoot + "\\mods\\" + fd.cFileName + "\\Levels\\" + levelName);
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }

    std::string chosenDir;
    for (const auto& dir : levelDirs) {
        if (DirExists(dir)) {
            chosenDir = dir;
            break;
        }
    }
    if (chosenDir.empty()) {
        return false;
    }

    // 1. Load Heightdata.con for exact world XZ bounds (loose -> server.zip -> client.zip)
    MapWorldBounds bounds{};
    std::vector<uint8_t> hdBytes;
    if (ReadWholeFile(chosenDir + "\\Heightdata.con", hdBytes) ||
        ExtractEntryFromZip(chosenDir + "\\server.zip", "Heightdata.con", hdBytes) ||
        ExtractEntryFromZip(chosenDir + "\\client.zip", "Heightdata.con", hdBytes)) {
        ParseHeightdataBounds(hdBytes, bounds);
    }
    m_bounds = bounds;

    // 2. Load Hud/Minimap/ingameMap.dds (loose -> client.zip)
    std::vector<uint8_t> ddsBytes;
    const bool gotDds =
        ReadWholeFile(chosenDir + "\\Hud\\Minimap\\ingameMap.dds", ddsBytes) ||
        ExtractEntryFromZip(chosenDir + "\\client.zip", "Hud/Minimap/ingameMap.dds", ddsBytes);
    if (!gotDds) {
        return false;
    }

    IDirect3DTexture9* tex = CreateD3D9TextureFromDDS(device, ddsBytes);
    if (!tex) {
        return false;
    }
    m_texture = tex;
    m_device = device;
    return true;
}

void MinimapTextureManager::Update(IDirect3DDevice9* device, uintptr_t bf2142Base) {
    if (!device || bf2142Base == 0) {
        return;
    }
    if (m_device != nullptr && m_device != device) {
        Release();
    }

    const std::string levelName = ReadActiveLevelName(bf2142Base);
    if (levelName.empty()) {
        if (m_texture != nullptr) {
            Release();
        }
        m_loadedLevel.clear();
        m_loadedLevelLower.clear();
        return;
    }

    const std::string levelLower = ToLowerAsciiStr(levelName);
    if (levelLower == m_loadedLevelLower) {
        return; // Already loaded (or attempted) for this level
    }

    Release();
    m_loadedLevel = levelName;
    m_loadedLevelLower = levelLower;
    LoadForLevel(device, levelName);
}

} // namespace ui
