#include "Export.h"

#include <algorithm>
#include <array>
#include <iterator>

namespace psim {
namespace {

// ---------------------------------------------------------------- shared helpers

constexpr uint32_t kGifHashSize = 8192;
constexpr uint32_t kGifEmptyKey = 0xFFFFFFFFu;
constexpr int kGifMaxCode = 4096;

void appendBe32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(uint8_t((value >> 24) & 0xFFu));
    out.push_back(uint8_t((value >> 16) & 0xFFu));
    out.push_back(uint8_t((value >> 8) & 0xFFu));
    out.push_back(uint8_t(value & 0xFFu));
}

void appendLe16(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(uint8_t(value & 0xFFu));
    out.push_back(uint8_t((value >> 8) & 0xFFu));
}

uint32_t crc32(std::span<const uint8_t> data) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> result{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            result[i] = c;
        }
        return result;
    }();
    uint32_t crc = 0xFFFFFFFFu;
    for (const uint8_t byte : data) crc = table[(crc ^ byte) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

uint32_t adler32(std::span<const uint8_t> data) {
    constexpr uint32_t kMod = 65521;
    uint32_t a = 1;
    uint32_t b = 0;
    size_t offset = 0;
    while (offset < data.size()) {
        // 5552 is the largest chunk that cannot overflow a 32-bit accumulator.
        const size_t chunk = std::min<size_t>(data.size() - offset, 5552);
        for (size_t i = 0; i < chunk; ++i) {
            a += data[offset + i];
            b += a;
        }
        a %= kMod;
        b %= kMod;
        offset += chunk;
    }
    return (b << 16) | a;
}

void appendPngChunk(std::vector<uint8_t>& out, const char type[4], std::span<const uint8_t> data) {
    appendBe32(out, uint32_t(data.size()));
    const size_t crcStart = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    appendBe32(out, crc32(std::span<const uint8_t>(out.data() + crcStart, out.size() - crcStart)));
}

}  // namespace

// ------------------------------------------------------------------------- PNG

std::vector<uint8_t> encodePng(std::span<const uint8_t> rgba, int width, int height) {
    if (width <= 0 || height <= 0 || width > (1 << 20) || height > (1 << 20)) return {};
    const size_t w = static_cast<size_t>(width);
    const size_t h = static_cast<size_t>(height);
    if (rgba.size() != w * h * 4) return {};

    // Raw scanlines: every row is prefixed with filter type 0 (None).
    std::vector<uint8_t> raw;
    raw.reserve((w * 4 + 1) * h);
    for (size_t y = 0; y < h; ++y) {
        raw.push_back(0);
        const uint8_t* row = rgba.data() + y * w * 4;
        raw.insert(raw.end(), row, row + w * 4);
    }

    // zlib stream made of stored (uncompressed) deflate blocks: header 0x78 0x01, blocks, Adler-32.
    std::vector<uint8_t> zlib;
    zlib.reserve(raw.size() + (raw.size() / 65535 + 1) * 5 + 6);
    zlib.push_back(0x78);
    zlib.push_back(0x01);
    size_t offset = 0;
    do {
        const size_t count = std::min<size_t>(65535, raw.size() - offset);
        const bool last = offset + count >= raw.size();
        zlib.push_back(last ? 0x01 : 0x00);
        appendLe16(zlib, uint16_t(count));
        appendLe16(zlib, uint16_t(~uint16_t(count)));
        zlib.insert(zlib.end(), raw.begin() + std::ptrdiff_t(offset), raw.begin() + std::ptrdiff_t(offset + count));
        offset += count;
    } while (offset < raw.size());
    appendBe32(zlib, adler32(raw));

    std::array<uint8_t, 13> ihdr{};
    ihdr[0] = uint8_t((uint32_t(width) >> 24) & 0xFFu);
    ihdr[1] = uint8_t((uint32_t(width) >> 16) & 0xFFu);
    ihdr[2] = uint8_t((uint32_t(width) >> 8) & 0xFFu);
    ihdr[3] = uint8_t(uint32_t(width) & 0xFFu);
    ihdr[4] = uint8_t((uint32_t(height) >> 24) & 0xFFu);
    ihdr[5] = uint8_t((uint32_t(height) >> 16) & 0xFFu);
    ihdr[6] = uint8_t((uint32_t(height) >> 8) & 0xFFu);
    ihdr[7] = uint8_t(uint32_t(height) & 0xFFu);
    ihdr[8] = 8;   // bit depth
    ihdr[9] = 6;   // colour type: truecolour with alpha (RGBA)
    ihdr[10] = 0;  // compression: deflate
    ihdr[11] = 0;  // filter method 0
    ihdr[12] = 0;  // no interlace

    std::vector<uint8_t> out;
    out.reserve(zlib.size() + 64);
    static constexpr uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    out.insert(out.end(), std::begin(kSignature), std::end(kSignature));
    appendPngChunk(out, "IHDR", ihdr);
    appendPngChunk(out, "IDAT", zlib);
    appendPngChunk(out, "IEND", {});
    return out;
}

void compositeOverBackground(std::span<const uint8_t> rgba, std::span<uint8_t> outRgba) {
    const size_t pixels = rgba.size() / 4;
    for (size_t i = 0; i < pixels; ++i) {
        const uint8_t* src = rgba.data() + i * 4;
        uint8_t* dst = outRgba.data() + i * 4;
        const uint32_t alpha = src[3];
        const uint32_t keep = 255u - alpha;
        dst[0] = uint8_t((uint32_t(src[0]) * alpha + uint32_t(kExportBackground[0]) * keep + 127u) / 255u);
        dst[1] = uint8_t((uint32_t(src[1]) * alpha + uint32_t(kExportBackground[1]) * keep + 127u) / 255u);
        dst[2] = uint8_t((uint32_t(src[2]) * alpha + uint32_t(kExportBackground[2]) * keep + 127u) / 255u);
        dst[3] = 255;
    }
}

// ------------------------------------------------------------------------- GIF

GifEncoder::GifEncoder(int width, int height, int delayCentiseconds)
    : m_width(width), m_height(height), m_delay(delayCentiseconds) {
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) return;
    if (delayCentiseconds < 1 || delayCentiseconds > 65535) return;
    m_valid = true;
    m_indices.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    m_block.reserve(256);
    m_keys.assign(kGifHashSize, kGifEmptyKey);
    m_codes.assign(kGifHashSize, 0);
    writeHeader();
}

void GifEncoder::writeHeader() {
    static constexpr char kMagic[6] = {'G', 'I', 'F', '8', '9', 'a'};
    m_out.insert(m_out.end(), kMagic, kMagic + 6);
    appendLe16(m_out, uint16_t(m_width));
    appendLe16(m_out, uint16_t(m_height));
    m_out.push_back(0xF7);  // global colour table present, 256 entries, 8-bit colour resolution
    m_out.push_back(0);     // background colour index
    m_out.push_back(0);     // pixel aspect ratio (unspecified)

    // Fixed palette: entries 0..215 are a 6x6x6 RGB cube (51 per step), entries
    // 216..255 are a 40-step grey ramp for neutrals (background, smoke, steam, glass).
    for (int r = 0; r < 6; ++r) {
        for (int g = 0; g < 6; ++g) {
            for (int b = 0; b < 6; ++b) {
                m_out.push_back(uint8_t(r * 51));
                m_out.push_back(uint8_t(g * 51));
                m_out.push_back(uint8_t(b * 51));
            }
        }
    }
    for (int i = 0; i < 40; ++i) {
        const uint8_t grey = uint8_t((i * 255 + 19) / 39);
        m_out.push_back(grey);
        m_out.push_back(grey);
        m_out.push_back(grey);
    }

    // NETSCAPE2.0 application extension: loop forever.
    static constexpr uint8_t kLoop[] = {
        0x21, 0xFF, 0x0B, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
        0x03, 0x01, 0x00, 0x00, 0x00,
    };
    m_out.insert(m_out.end(), std::begin(kLoop), std::end(kLoop));
}

void GifEncoder::resetDictionary() {
    std::fill(m_keys.begin(), m_keys.end(), kGifEmptyKey);
}

int GifEncoder::findCode(uint32_t key) const {
    uint32_t slot = (key * 2654435761u) >> 19;  // top 13 bits of a Knuth multiplicative hash
    for (;;) {
        const uint32_t stored = m_keys[slot];
        if (stored == key) return m_codes[slot];
        if (stored == kGifEmptyKey) return -1;
        slot = (slot + 1) & (kGifHashSize - 1);
    }
}

void GifEncoder::insertCode(uint32_t key, int code) {
    uint32_t slot = (key * 2654435761u) >> 19;
    while (m_keys[slot] != kGifEmptyKey) slot = (slot + 1) & (kGifHashSize - 1);
    m_keys[slot] = key;
    m_codes[slot] = uint16_t(code);
}

void GifEncoder::emitCode(int code, int bits) {
    m_bitBuffer |= uint32_t(code) << m_bitCount;
    m_bitCount += bits;
    while (m_bitCount >= 8) {
        m_block.push_back(uint8_t(m_bitBuffer & 0xFFu));
        m_bitBuffer >>= 8;
        m_bitCount -= 8;
        if (m_block.size() == 255) {
            m_out.push_back(0xFF);
            m_out.insert(m_out.end(), m_block.begin(), m_block.end());
            m_block.clear();
        }
    }
}

void GifEncoder::flushBits() {
    if (m_bitCount > 0) {
        m_block.push_back(uint8_t(m_bitBuffer & 0xFFu));
        m_bitBuffer = 0;
        m_bitCount = 0;
        if (m_block.size() == 255) {
            m_out.push_back(0xFF);
            m_out.insert(m_out.end(), m_block.begin(), m_block.end());
            m_block.clear();
        }
    }
}

void GifEncoder::encodeFrame(std::span<const uint8_t> indices) {
    constexpr int kClearCode = 256;
    constexpr int kEndCode = 257;
    resetDictionary();
    m_block.clear();
    m_bitBuffer = 0;
    m_bitCount = 0;

    int codeSize = 9;
    int nextCode = 258;
    int maxCode = (1 << codeSize) - 1;
    // Emit one code, then widen the code size once the next free dictionary entry no
    // longer fits (the classic GIF LZW "late change" rule every decoder expects).
    const auto output = [&](int code) {
        emitCode(code, codeSize);
        if (nextCode > maxCode && codeSize < 12) {
            ++codeSize;
            maxCode = (1 << codeSize) - 1;
        }
    };
    output(kClearCode);

    int prefix = indices[0];
    for (size_t i = 1; i < indices.size(); ++i) {
        const int suffix = indices[i];
        const uint32_t key = (uint32_t(prefix) << 8) | uint32_t(suffix);
        const int found = findCode(key);
        if (found >= 0) {
            prefix = found;
            continue;
        }
        output(prefix);
        if (nextCode < kGifMaxCode) {
            insertCode(key, nextCode);
            ++nextCode;
        } else {
            // Dictionary full: send a clear code at the current width, then reset to 9 bits.
            emitCode(kClearCode, codeSize);
            resetDictionary();
            nextCode = 258;
            codeSize = 9;
            maxCode = (1 << codeSize) - 1;
        }
        prefix = suffix;
    }
    output(prefix);
    output(kEndCode);
    flushBits();
    if (!m_block.empty()) {
        m_out.push_back(uint8_t(m_block.size()));
        m_out.insert(m_out.end(), m_block.begin(), m_block.end());
        m_block.clear();
    }
    m_out.push_back(0x00);  // zero-length sub-block terminates the image data
}

bool GifEncoder::addFrame(std::span<const uint8_t> rgba) {
    if (!m_valid || m_finished || m_frames >= kMaxFrames) return false;
    const size_t pixels = m_indices.size();
    if (rgba.size() != pixels * 4) return false;

    for (size_t i = 0; i < pixels; ++i) {
        const uint8_t* src = rgba.data() + i * 4;
        const uint32_t alpha = src[3];
        const uint32_t keep = 255u - alpha;
        const uint32_t r = (uint32_t(src[0]) * alpha + uint32_t(kExportBackground[0]) * keep + 127u) / 255u;
        const uint32_t g = (uint32_t(src[1]) * alpha + uint32_t(kExportBackground[1]) * keep + 127u) / 255u;
        const uint32_t b = (uint32_t(src[2]) * alpha + uint32_t(kExportBackground[2]) * keep + 127u) / 255u;
        // Colour cube index: nearest of 6 levels per channel.
        const uint32_t r6 = (r * 5u + 127u) / 255u;
        const uint32_t g6 = (g * 5u + 127u) / 255u;
        const uint32_t b6 = (b * 5u + 127u) / 255u;
        uint8_t index = uint8_t(r6 * 36u + g6 * 6u + b6);
        // Near-neutral pixels use the finer grey ramp instead of the coarse cube.
        const uint32_t high = std::max(r, std::max(g, b));
        const uint32_t low = std::min(r, std::min(g, b));
        if (high - low <= 24u) {
            const uint32_t mean = (r + g + b) / 3u;
            index = uint8_t(216u + (mean * 39u + 127u) / 255u);
        }
        m_indices[i] = index;
    }

    // Graphic Control Extension: disposal = 1 (do not dispose), delay, no transparency.
    const uint8_t gce[] = {
        0x21, 0xF9, 0x04, 0x04,
        uint8_t(m_delay & 0xFF), uint8_t((m_delay >> 8) & 0xFF),
        0x00, 0x00,
    };
    m_out.insert(m_out.end(), gce, gce + sizeof(gce));
    // Image Descriptor: whole frame, no local colour table, not interlaced.
    m_out.push_back(0x2C);
    appendLe16(m_out, 0);
    appendLe16(m_out, 0);
    appendLe16(m_out, uint16_t(m_width));
    appendLe16(m_out, uint16_t(m_height));
    m_out.push_back(0x00);
    m_out.push_back(8);  // LZW minimum code size
    encodeFrame(m_indices);
    ++m_frames;
    return true;
}

std::vector<uint8_t> GifEncoder::finish() {
    if (m_valid && !m_finished) {
        m_out.push_back(0x3B);  // trailer
        m_finished = true;
    }
    return m_out;
}

}  // namespace psim
