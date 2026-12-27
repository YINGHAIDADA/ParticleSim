#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Headless export encoders (PNG / animated GIF). No SDL or third-party dependency,
// so everything here is covered by the CTest suite like the rest of particlesim_core.
namespace psim {

// Opaque formats (GIF, WebM raw frames) composite straight-alpha pixels over this tone,
// matching the page behind the web canvas and the desktop clear colour.
constexpr uint8_t kExportBackground[3] = {25, 25, 25};

// Encodes straight-alpha RGBA8 pixels as an 8-bit RGBA PNG (stored deflate blocks, no
// external zlib). Alpha is preserved verbatim, so empty cells stay transparent.
// Returns an empty vector for invalid dimensions or a mismatched pixel buffer.
std::vector<uint8_t> encodePng(std::span<const uint8_t> rgba, int width, int height);

// Writes width*height*4 opaque RGBA bytes: `rgba` composited over kExportBackground.
// `outRgba` must have the same size as `rgba`.
void compositeOverBackground(std::span<const uint8_t> rgba, std::span<uint8_t> outRgba);

// Animated GIF89a encoder with LZW compression and NETSCAPE2.0 infinite loop.
// Every frame is composited over kExportBackground and quantized to its own 256-colour
// palette (median cut over a 5-5-5 histogram), stored as a local colour table. That keeps
// hues faithful instead of snapping to a coarse fixed cube. Disposal method 1 keeps the
// previous frame intact; frames carry individual delays so 30 fps playback stays accurate.
class GifEncoder {
public:
    static constexpr int kMaxFrames = 1800;  // 60 s at 30 fps

    // delayCentiseconds is used by addFrame() calls that do not pass their own delay.
    GifEncoder(int width, int height, int delayCentiseconds = 3);

    bool valid() const { return m_valid; }
    int width() const { return m_width; }
    int height() const { return m_height; }
    int frameCount() const { return m_frames; }
    bool finished() const { return m_finished; }

    // Adds one straight-alpha RGBA frame. delayCentiseconds < 0 uses the constructor
    // default. Returns false on a size mismatch, after finish(), or once kMaxFrames
    // frames have been written.
    bool addFrame(std::span<const uint8_t> rgba, int delayCentiseconds = -1);

    // Appends the GIF trailer and returns the complete file. Idempotent.
    std::vector<uint8_t> finish();
    const std::vector<uint8_t>& data() const { return m_out; }

private:
    struct ColorBin {
        uint32_t count = 0;
        uint32_t sumR = 0, sumG = 0, sumB = 0;
        uint8_t cr = 0, cg = 0, cb = 0;  // average colour of the bin
    };
    struct ColorBox {
        int begin = 0, end = 0;
        uint32_t count = 0;
        uint64_t sumR = 0, sumG = 0, sumB = 0;
        uint8_t minR = 0, maxR = 0, minG = 0, maxG = 0, minB = 0, maxB = 0;
    };

    void writeHeader();
    void buildPalette(std::span<const uint8_t> rgba);
    void computeBox(ColorBox& box) const;
    void encodeFrame(std::span<const uint8_t> indices);
    void resetDictionary();
    int findCode(uint32_t key) const;
    void insertCode(uint32_t key, int code);
    void emitCode(int code, int bits);
    void flushBits();

    int m_width = 0;
    int m_height = 0;
    int m_delay = 3;
    int m_frames = 0;
    bool m_valid = false;
    bool m_finished = false;
    std::vector<uint8_t> m_out;
    std::vector<uint8_t> m_rgb;        // composited opaque RGB scratch (width*height*3)
    std::vector<uint8_t> m_indices;    // palette indices scratch (width*height)
    std::vector<uint8_t> m_palette;    // 256*3 local colour table of the current frame
    std::vector<ColorBin> m_bins;      // 32768-entry 5-5-5 histogram
    std::vector<int> m_order;          // non-empty bins, reordered by median cut
    std::vector<int16_t> m_nearest;    // 32768-entry cache: bin -> palette index (-1 = unknown)
    std::vector<uint8_t> m_block;      // LZW sub-block accumulator (max 255 bytes)
    std::vector<uint32_t> m_keys;
    std::vector<uint16_t> m_codes;
    uint32_t m_bitBuffer = 0;
    int m_bitCount = 0;
};

}  // namespace psim
