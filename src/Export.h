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

// Animated GIF89a encoder: fixed global palette (6x6x6 RGB cube + 40-step grey ramp for
// neutrals), LZW compression, NETSCAPE2.0 infinite loop. Frames are composited over
// kExportBackground and then quantized; disposal method 1 keeps the previous frame intact.
class GifEncoder {
public:
    static constexpr int kMaxFrames = 900;  // 90 s at 10 fps

    GifEncoder(int width, int height, int delayCentiseconds);

    bool valid() const { return m_valid; }
    int width() const { return m_width; }
    int height() const { return m_height; }
    int frameCount() const { return m_frames; }
    bool finished() const { return m_finished; }

    // Adds one straight-alpha RGBA frame. Returns false on a size mismatch, after
    // finish(), or once kMaxFrames frames have been written.
    bool addFrame(std::span<const uint8_t> rgba);

    // Appends the GIF trailer and returns the complete file. Idempotent.
    std::vector<uint8_t> finish();
    const std::vector<uint8_t>& data() const { return m_out; }

private:
    void writeHeader();
    void encodeFrame(std::span<const uint8_t> indices);
    void resetDictionary();
    int findCode(uint32_t key) const;
    void insertCode(uint32_t key, int code);
    void emitCode(int code, int bits);
    void flushBits();

    int m_width = 0;
    int m_height = 0;
    int m_delay = 10;
    int m_frames = 0;
    bool m_valid = false;
    bool m_finished = false;
    std::vector<uint8_t> m_out;
    std::vector<uint8_t> m_indices;
    std::vector<uint8_t> m_block;
    std::vector<uint32_t> m_keys;
    std::vector<uint16_t> m_codes;
    uint32_t m_bitBuffer = 0;
    int m_bitCount = 0;
};

}  // namespace psim
