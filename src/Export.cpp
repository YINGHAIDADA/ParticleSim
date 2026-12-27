#include "Export.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>

namespace psim {
namespace {

// ---------------------------------------------------------------- shared helpers

constexpr uint32_t kGifHashSize = 8192;
constexpr uint32_t kGifEmptyKey = 0xFFFFFFFFu;
constexpr int kGifMaxCode = 4096;
constexpr int kGifColorBins = 32 * 32 * 32;  // 5 bits per channel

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

// Straight-alpha RGBA pixel composited over the opaque export background -> RGB bytes.
inline uint32_t compositeChannel(uint8_t channel, uint32_t alpha, uint8_t background) {
    return (uint32_t(channel) * alpha + uint32_t(background) * (255u - alpha) + 127u) / 255u;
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
        dst[0] = uint8_t(compositeChannel(src[0], alpha, kExportBackground[0]));
        dst[1] = uint8_t(compositeChannel(src[1], alpha, kExportBackground[1]));
        dst[2] = uint8_t(compositeChannel(src[2], alpha, kExportBackground[2]));
        dst[3] = 255;
    }
}

// ------------------------------------------------------------------------- GIF

GifEncoder::GifEncoder(int width, int height, int delayCentiseconds)
    : m_width(width), m_height(height), m_delay(delayCentiseconds) {
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) return;
    if (delayCentiseconds < 1 || delayCentiseconds > 65535) return;
    m_valid = true;
    const size_t pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    m_rgb.resize(pixels * 3);
    m_indices.resize(pixels);
    m_bins.assign(kGifColorBins, ColorBin{});
    m_nearest.assign(kGifColorBins, int16_t(-1));
    m_order.reserve(4096);
    m_palette.assign(256 * 3, 0);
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
    // No global colour table (each frame carries its own local table), 8-bit colour resolution.
    m_out.push_back(0x70);
    m_out.push_back(0);  // background colour index (unused: every frame covers the full canvas)
    m_out.push_back(0);  // pixel aspect ratio (unspecified)

    // NETSCAPE2.0 application extension: loop forever.
    static constexpr uint8_t kLoop[] = {
        0x21, 0xFF, 0x0B, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
        0x03, 0x01, 0x00, 0x00, 0x00,
    };
    m_out.insert(m_out.end(), std::begin(kLoop), std::end(kLoop));
}

void GifEncoder::computeBox(ColorBox& box) const {
    box.count = 0;
    box.sumR = box.sumG = box.sumB = 0;
    box.minR = box.minG = box.minB = 255;
    box.maxR = box.maxG = box.maxB = 0;
    for (int i = box.begin; i < box.end; ++i) {
        const ColorBin& bin = m_bins[static_cast<size_t>(m_order[static_cast<size_t>(i)])];
        box.count += bin.count;
        box.sumR += bin.sumR;
        box.sumG += bin.sumG;
        box.sumB += bin.sumB;
        box.minR = std::min(box.minR, bin.cr);
        box.maxR = std::max(box.maxR, bin.cr);
        box.minG = std::min(box.minG, bin.cg);
        box.maxG = std::max(box.maxG, bin.cg);
        box.minB = std::min(box.minB, bin.cb);
        box.maxB = std::max(box.maxB, bin.cb);
    }
}

void GifEncoder::buildPalette(std::span<const uint8_t> rgba) {
    const size_t pixels = m_indices.size();
    for (ColorBin& bin : m_bins) bin = ColorBin{};

    // 1) Composite over the background and histogram the result in 5-5-5 bins.
    for (size_t i = 0; i < pixels; ++i) {
        const uint8_t* src = rgba.data() + i * 4;
        const uint32_t alpha = src[3];
        const uint32_t r = compositeChannel(src[0], alpha, kExportBackground[0]);
        const uint32_t g = compositeChannel(src[1], alpha, kExportBackground[1]);
        const uint32_t b = compositeChannel(src[2], alpha, kExportBackground[2]);
        m_rgb[i * 3 + 0] = uint8_t(r);
        m_rgb[i * 3 + 1] = uint8_t(g);
        m_rgb[i * 3 + 2] = uint8_t(b);
        ColorBin& bin = m_bins[((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)];
        ++bin.count;
        bin.sumR += r;
        bin.sumG += g;
        bin.sumB += b;
    }

    m_order.clear();
    for (int index = 0; index < kGifColorBins; ++index) {
        ColorBin& bin = m_bins[static_cast<size_t>(index)];
        if (bin.count == 0) continue;
        bin.cr = uint8_t((bin.sumR + bin.count / 2) / bin.count);
        bin.cg = uint8_t((bin.sumG + bin.count / 2) / bin.count);
        bin.cb = uint8_t((bin.sumB + bin.count / 2) / bin.count);
        m_order.push_back(index);
    }

    // 2) Median cut: repeatedly split the box with the largest (range * population) score
    //    along its widest channel until 256 boxes exist or nothing can be split further.
    std::vector<ColorBox> boxes;
    boxes.reserve(256);
    ColorBox root;
    root.begin = 0;
    root.end = int(m_order.size());
    computeBox(root);
    boxes.push_back(root);
    while (boxes.size() < 256) {
        int best = -1;
        int bestChannel = 0;
        uint64_t bestScore = 0;
        for (int i = 0; i < int(boxes.size()); ++i) {
            const ColorBox& box = boxes[static_cast<size_t>(i)];
            if (box.end - box.begin < 2) continue;
            const int rangeR = box.maxR - box.minR;
            const int rangeG = box.maxG - box.minG;
            const int rangeB = box.maxB - box.minB;
            const int range = std::max(rangeR, std::max(rangeG, rangeB));
            const int channel = (rangeR >= rangeG && rangeR >= rangeB) ? 0 : (rangeG >= rangeB ? 1 : 2);
            const uint64_t score = uint64_t(range + 1) * box.count;
            if (score > bestScore) {
                bestScore = score;
                best = i;
                bestChannel = channel;
            }
        }
        if (best < 0) break;

        const ColorBox box = boxes[static_cast<size_t>(best)];
        const auto channelOf = [&](int binIndex) -> uint8_t {
            const ColorBin& bin = m_bins[static_cast<size_t>(binIndex)];
            return bestChannel == 0 ? bin.cr : (bestChannel == 1 ? bin.cg : bin.cb);
        };
        std::sort(m_order.begin() + box.begin, m_order.begin() + box.end, [&](int lhs, int rhs) {
            const uint8_t lv = channelOf(lhs);
            const uint8_t rv = channelOf(rhs);
            if (lv != rv) return lv < rv;
            return lhs < rhs;  // deterministic tie-break
        });
        const uint32_t half = box.count / 2;
        uint32_t accumulated = 0;
        int split = box.end - 1;
        for (int i = box.begin; i < box.end - 1; ++i) {
            accumulated += m_bins[static_cast<size_t>(m_order[static_cast<size_t>(i)])].count;
            if (accumulated >= half) {
                split = i + 1;
                break;
            }
        }
        split = std::clamp(split, box.begin + 1, box.end - 1);
        ColorBox left;
        left.begin = box.begin;
        left.end = split;
        ColorBox right;
        right.begin = split;
        right.end = box.end;
        computeBox(left);
        computeBox(right);
        boxes[static_cast<size_t>(best)] = left;
        boxes.push_back(right);
    }

    // 3) Palette = average colour of each box. Pad unused entries with the last colour.
    for (size_t i = 0; i < 256; ++i) {
        const ColorBox& box = boxes[std::min(i, boxes.size() - 1)];
        m_palette[i * 3 + 0] = uint8_t((box.sumR + box.count / 2) / box.count);
        m_palette[i * 3 + 1] = uint8_t((box.sumG + box.count / 2) / box.count);
        m_palette[i * 3 + 2] = uint8_t((box.sumB + box.count / 2) / box.count);
    }

    // 4) Map every pixel to its nearest palette colour. The nearest entry is computed once
    //    per occupied 5-5-5 bin and cached, so the O(256) search runs only for seen colours.
    std::fill(m_nearest.begin(), m_nearest.end(), int16_t(-1));
    for (size_t i = 0; i < pixels; ++i) {
        const uint8_t r = m_rgb[i * 3 + 0];
        const uint8_t g = m_rgb[i * 3 + 1];
        const uint8_t b = m_rgb[i * 3 + 2];
        const int binIndex = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
        int16_t& cached = m_nearest[static_cast<size_t>(binIndex)];
        if (cached < 0) {
            int bestIndex = 0;
            uint32_t bestDistance = std::numeric_limits<uint32_t>::max();
            for (int p = 0; p < 256; ++p) {
                const int dr = int(r) - int(m_palette[size_t(p) * 3 + 0]);
                const int dg = int(g) - int(m_palette[size_t(p) * 3 + 1]);
                const int db = int(b) - int(m_palette[size_t(p) * 3 + 2]);
                const uint32_t distance = uint32_t(dr * dr + dg * dg + db * db);
                if (distance < bestDistance) {
                    bestDistance = distance;
                    bestIndex = p;
                }
            }
            cached = int16_t(bestIndex);
        }
        m_indices[i] = uint8_t(cached);
    }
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

bool GifEncoder::addFrame(std::span<const uint8_t> rgba, int delayCentiseconds) {
    if (!m_valid || m_finished || m_frames >= kMaxFrames) return false;
    if (rgba.size() != m_indices.size() * 4) return false;
    const int delay = std::clamp(delayCentiseconds < 0 ? m_delay : delayCentiseconds, 1, 65535);

    buildPalette(rgba);

    // Graphic Control Extension: disposal = 1 (do not dispose), per-frame delay, no transparency.
    const uint8_t gce[] = {
        0x21, 0xF9, 0x04, 0x04,
        uint8_t(delay & 0xFF), uint8_t((delay >> 8) & 0xFF),
        0x00, 0x00,
    };
    m_out.insert(m_out.end(), gce, gce + sizeof(gce));
    // Image Descriptor: whole frame, local colour table of 256 entries, not interlaced.
    m_out.push_back(0x2C);
    appendLe16(m_out, 0);
    appendLe16(m_out, 0);
    appendLe16(m_out, uint16_t(m_width));
    appendLe16(m_out, uint16_t(m_height));
    m_out.push_back(0x87);
    m_out.insert(m_out.end(), m_palette.begin(), m_palette.end());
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
