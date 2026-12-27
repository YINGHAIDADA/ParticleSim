// Headless regression tests for the ParticleSim simulation core.
// Build: cmake --build <build-dir> --target particlesim_tests
// Run:   ctest --test-dir <build-dir> --output-on-failure
//        or run particlesim_tests directly.

#include "ParticleSim.h"
#include "Export.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(expr)                                                          \
    do {                                                                     \
        ++g_checks;                                                          \
        if (!(expr)) {                                                       \
            ++g_failures;                                                    \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #expr);    \
        }                                                                    \
    } while (0)

ParticleSimulator freshSim() {
    ParticleSimulator sim(640, 420);
    sim.cancelIntro();
    sim.clear();
    return sim;
}

// Stone chamber with a solid fill inside. Walls are `thickness` cells wide.
void buildChamber(ParticleSimulator& sim, int left, int top, int right, int bottom, int thickness, Material fill) {
    sim.paintShape(left, top, right, bottom, ShapeForm::Rect, ShapeStyle::Stroke, thickness, Material::Stone);
    sim.paintShape(left + thickness, top + thickness, right - thickness, bottom - thickness,
                   ShapeForm::Rect, ShapeStyle::Solid, 1, fill);
}

void testMaterialMetadata() {
    for (int i = 0; i <= int(Material::Count); ++i) {
        const Material material = Material(i);
        CHECK(materialName(material) != nullptr);
        CHECK(std::strlen(materialName(material)) > 0);
    }
    const auto sim = freshSim();
    uint8_t r = 0, g = 0, b = 0;
    sim.materialRgb(Material::Sand, r, g, b);
    CHECK(r == 150 && g == 100 && b == 50);
    sim.materialRgb(Material::Fire, r, g, b);
    CHECK(r == 220 && g == 70 && b == 16);
}

void testGravityAndPause() {
    auto sim = freshSim();
    CHECK(sim.cellCount() == 0);
    sim.paint(10, 10, 0, Material::Sand);
    CHECK(sim.materialAt(10, 10) == Material::Sand);
    sim.stepOnce();
    CHECK(sim.materialAt(10, 10) == Material::Empty);
    CHECK(sim.materialAt(10, 13) == Material::Sand);
    CHECK(sim.countMaterial(Material::Sand) == 1);

    sim.setRunning(false);
    const uint32_t frozen = sim.frame();
    CHECK(!sim.update(1.f));
    CHECK(sim.frame() == frozen);
    sim.stepOnce();
    CHECK(sim.frame() == frozen + 1);
    CHECK(!sim.update(1.f));
    CHECK(sim.frame() == frozen + 1);
    std::string why;
    CHECK(sim.checkInvariants(&why));
}

void testFixedTimestepAndSpeed() {
    {
        auto sim = freshSim();
        sim.setRunning(true);
        const uint32_t f0 = sim.frame();
        CHECK(!sim.update(0.5f / 60.f));
        CHECK(sim.frame() == f0);
        CHECK(sim.update(0.5f / 60.f));
        CHECK(sim.frame() == f0 + 1);
    }
    {
        auto sim = freshSim();
        sim.setSpeed(4.f);
        CHECK(sim.speed() == 4.f);
        const uint32_t before = sim.frame();
        CHECK(sim.update(1.f / 60.f));
        CHECK(sim.frame() == before + 4);
    }
    {
        auto sim = freshSim();
        sim.setSpeed(0.25f);
        CHECK(!sim.update(1.f / 60.f));
        CHECK(sim.update(3.f / 60.f));
        CHECK(sim.frame() == 1);

        sim.setSpeed(0.5f);
        CHECK(sim.speed() == 0.5f);
        sim.changeSpeed(1);
        CHECK(sim.speed() == 1.f);
        sim.changeSpeed(-1);
        CHECK(sim.speed() == 0.5f);
        sim.setSpeed(100.f);
        CHECK(sim.speed() == 4.f);
        sim.setSpeed(-5.f);
        CHECK(sim.speed() == 0.25f);
    }
    {
        // A huge delta is clamped and cannot run more than the per-frame budget.
        auto sim = freshSim();
        sim.setSpeed(4.f);
        const uint32_t before = sim.frame();
        CHECK(sim.update(10.f));
        CHECK(sim.frame() - before == 8);
        std::string why;
        CHECK(sim.checkInvariants(&why));
    }
}

void testSparkFusesSand() {
    auto sim = freshSim();
    // A stone cup holds the sand in place so the spark always finds it next to itself.
    sim.paint(50, 51, 1, Material::Stone);
    sim.paint(50, 50, 0, Material::Sand);
    sim.paint(49, 50, 0, Material::Spark);
    CHECK(sim.countMaterial(Material::Glass) == 0);
    sim.stepOnce();
    CHECK(sim.materialAt(50, 50) == Material::Glass);
    CHECK(sim.countMaterial(Material::Glass) == 1);
    CHECK(sim.countMaterial(Material::Sand) == 0);
    std::string why;
    CHECK(sim.checkInvariants(&why));
}

void testGlassQuenchInColdWater() {
    auto sim = freshSim();
    buildChamber(sim, 0, 0, 30, 30, 3, Material::Water);
    sim.paint(15, 15, 1, Material::Glass);
    CHECK(sim.countMaterial(Material::Glass) == 5);
    sim.stepOnce();
    CHECK(sim.countMaterial(Material::Glass) == 0);
    CHECK(sim.countMaterial(Material::Sand) >= 5);
    std::string why;
    CHECK(sim.checkInvariants(&why));
}

void testLavaTurnsWaterToSteam() {
    auto sim = freshSim();
    buildChamber(sim, 0, 0, 30, 30, 3, Material::Water);
    sim.paint(15, 15, 0, Material::Lava);
    CHECK(sim.countMaterial(Material::Lava) == 1);
    for (int i = 0; i < 60 && sim.countMaterial(Material::Lava) > 0; ++i) sim.stepOnce();
    CHECK(sim.countMaterial(Material::Lava) == 0);
    CHECK(sim.countMaterial(Material::Steam) > 0);
    std::string why;
    CHECK(sim.checkInvariants(&why));
}

void testSaveLoadRoundTrip() {
    auto sim = freshSim();
    sim.setSpeed(2.f);
    sim.setMaterial(Material::Metal);
    buildChamber(sim, 10, 10, 40, 40, 3, Material::Water);
    sim.paint(20, 20, 1, Material::Metal);
    sim.paint(18, 20, 0, Material::Spark);
    sim.paintShape(0, 0, 80, 6, ShapeForm::Rect, ShapeStyle::Solid, 1, Material::Stone);
    sim.paint(5, 5, 2, Material::Oil);
    sim.paint(7, 5, 1, Material::Fire);
    for (int i = 0; i < 25; ++i) sim.stepOnce();
    sim.setView(12.5f, -7.25f, 4.f);

    CHECK(sim.cellCount() > 0);
    CHECK(sim.chunkCount() > 0);
    const std::vector<uint8_t> blob = sim.saveState();
    CHECK(blob.size() > 400);
    std::string why;
    CHECK(sim.checkInvariants(&why));

    auto loaded = freshSim();
    loaded.setSpeed(0.25f);
    CHECK(loaded.loadState(blob));
    CHECK(loaded.saveState() == blob);
    CHECK(loaded.frame() == sim.frame());
    CHECK(loaded.speed() == 2.f);
    CHECK(loaded.material() == Material::Metal);
    CHECK(loaded.viewX() == sim.viewX());
    CHECK(loaded.viewY() == sim.viewY());
    CHECK(loaded.viewZoom() == sim.viewZoom());
    CHECK(loaded.chunkCount() == sim.chunkCount());
    CHECK(loaded.awakeChunkCount() == sim.awakeChunkCount());
    CHECK(loaded.cellCount() == sim.cellCount());
    CHECK(loaded.checkInvariants(&why));

    // Both copies must evolve identically from the restored state.
    for (int i = 0; i < 90; ++i) {
        sim.stepOnce();
        loaded.stepOnce();
    }
    CHECK(sim.saveState() == loaded.saveState());
    CHECK(loaded.checkInvariants(&why));
}

void testSaveLoadEmptyAndRejectsCorruption() {
    {
        const auto empty = freshSim();
        const std::vector<uint8_t> blob = empty.saveState();
        auto loaded = freshSim();
        loaded.paint(0, 0, 2, Material::Stone);
        CHECK(loaded.loadState(blob));
        CHECK(loaded.saveState() == blob);
        CHECK(loaded.cellCount() == 0);
        CHECK(loaded.chunkCount() == 0);
    }

    auto sim = freshSim();
    sim.paintShape(0, 0, 60, 40, ShapeForm::Rect, ShapeStyle::Stroke, 2, Material::Stone);
    buildChamber(sim, 5, 5, 35, 35, 2, Material::Water);
    sim.paint(20, 20, 1, Material::Metal);
    for (int i = 0; i < 5; ++i) sim.stepOnce();
    const std::vector<uint8_t> good = sim.saveState();
    const std::vector<uint8_t> before = sim.saveState();

    std::vector<uint8_t> bad = good;
    bad[0] ^= 0xFFu;
    CHECK(!sim.loadState(bad));
    CHECK(sim.saveState() == before);

    bad = good;
    bad[4] = 9;
    CHECK(!sim.loadState(bad));
    CHECK(sim.saveState() == before);

    bad = good;
    bad.pop_back();
    CHECK(!sim.loadState(bad));
    CHECK(sim.saveState() == before);

    bad = good;
    bad.push_back(0);
    CHECK(!sim.loadState(bad));
    CHECK(sim.saveState() == before);

    CHECK(!sim.loadState(std::vector<uint8_t>{}));
    CHECK(sim.saveState() == before);

    const char* path = "particlesim_test_save.bin";
    CHECK(sim.saveToFile(path));
    auto loaded = freshSim();
    CHECK(loaded.loadFromFile(path));
    CHECK(loaded.saveState() == before);
    std::remove(path);

    CHECK(!sim.loadFromFile("particlesim_missing_file_zz.bin"));
    CHECK(sim.saveState() == before);
}

void testInvariantsUnderRandomEditing() {
    auto sim = freshSim();
    const Material palette[] = {
        Material::Sand, Material::Water, Material::Salt, Material::Wood, Material::Fire,
        Material::Smoke, Material::Ember, Material::Steam, Material::Gunpowder, Material::Oil,
        Material::Lava, Material::Stone, Material::Acid, Material::Plant, Material::Glass,
        Material::Metal, Material::Spark, Material::Gas,
    };
    uint32_t rng = 0x1234567u;
    const auto next = [&rng]() {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    };
    for (int i = 0; i < 360; ++i) {
        const int op = int(next() % 4u);
        const int x = int(next() % 140u) - 20;
        const int y = int(next() % 120u) - 20;
        const Material material = palette[next() % (sizeof(palette) / sizeof(palette[0]))];
        if (op == 0) {
            sim.paint(x, y, int(next() % 5u), material);
        } else if (op == 1) {
            sim.paintShape(x, y, x + int(next() % 25u) - 12, y + int(next() % 25u) - 12,
                           (next() & 1u) ? ShapeForm::Rect : ShapeForm::Circle,
                           (next() & 1u) ? ShapeStyle::Solid : ShapeStyle::Stroke,
                           1 + int(next() % 3u), material);
        } else {
            sim.stepOnce();
        }
        if (i % 30 == 0) {
            std::string why;
            if (!sim.checkInvariants(&why)) {
                ++g_failures;
                std::printf("  FAIL invariant at iteration %d: %s\n", i, why.c_str());
                return;
            }
        }
    }
    std::string why;
    CHECK(sim.checkInvariants(&why));
    size_t summed = 0;
    for (int i = int(Material::Sand); i < int(Material::Count); ++i) summed += sim.countMaterial(Material(i));
    CHECK(summed == sim.cellCount());
}

void testDeterministicAfterRestore() {
    auto a = freshSim();
    a.paintShape(0, 0, 40, 40, ShapeForm::Rect, ShapeStyle::Stroke, 2, Material::Stone);
    a.paintShape(4, 4, 36, 36, ShapeForm::Rect, ShapeStyle::Solid, 1, Material::Gunpowder);
    a.paint(20, 20, 2, Material::Fire);
    const std::vector<uint8_t> blob = a.saveState();

    auto b = freshSim();
    CHECK(b.loadState(blob));
    for (int i = 0; i < 45; ++i) {
        a.stepOnce();
        b.stepOnce();
        if (a.saveState() != b.saveState()) {
            ++g_failures;
            std::printf("  FAIL deterministic divergence at step %d\n", i);
            return;
        }
    }
    CHECK(a.checkInvariants());
    CHECK(b.checkInvariants());
}

void testMaterialTableConsistency() {
    const std::span<const MaterialInfo> table = materialTable();
    CHECK(table.size() == static_cast<size_t>(Material::Count));
    CHECK(table.size() == 19);

    for (size_t i = 0; i < table.size(); ++i) {
        const Material material = Material(i);
        const MaterialInfo& info = table[i];
        CHECK(&infoOf(material) == &info);
        const char* name = materialName(material);
        CHECK(name != nullptr && name[0] != '\0');
        for (size_t j = 0; j < i; ++j) {
            if (std::strcmp(name, materialName(Material(j))) == 0) {
                ++g_failures;
                std::printf("  FAIL duplicate material name %s\n", name);
            }
        }

        // Only Empty is Empty; every real material is heavier than vacuum.
        CHECK((material == Material::Empty) == (info.phase == Phase::Empty));
        CHECK((info.phase == Phase::Empty) == (info.density == 0));
        if (info.phase != Phase::Empty) CHECK(info.density >= 1 && info.density <= 9);

        // Conductivity: Metal always conducts, Water only once brined.
        if (info.conductivity > 0) CHECK(material == Material::Metal || material == Material::Water);
        if (material == Material::Metal || material == Material::Water) CHECK(info.conductivity > 0);

        // Phase-transition thresholds only on phases they can apply to.
        if (info.boilAt > 0) CHECK(info.phase == Phase::Liquid);
        if (info.meltAt > 0) CHECK(info.phase == Phase::Static || info.phase == Phase::Powder);
        if (info.freezeAt > 0) CHECK(info.phase == Phase::Liquid);
        CHECK(info.specificHeat >= 1);
        if (info.boilAt > 0) CHECK(info.specificHeat > 1);

        // Blast behaviour must match how the material can move.
        if (info.blast == BlastKind::Liquid) CHECK(info.phase == Phase::Liquid);
        if (info.blast == BlastKind::Loose) CHECK(info.phase == Phase::Liquid || info.phase == Phase::Powder);
        if (info.phase == Phase::Gas) CHECK(info.blast == BlastKind::None);

        // Awake policy: Empty never wakes, gases never sleep.
        if (info.phase == Phase::Empty) CHECK(info.awake == AwakeKind::Never);
        if (info.phase == Phase::Gas) CHECK(info.awake != AwakeKind::Never);

        // Lifespan curves belong to gases and to powder embers.
        if (info.life != LifeKind::None) CHECK(info.phase == Phase::Gas || info.phase == Phase::Powder);

        // Dissolved materials turn into a different, real, non-empty material.
        if (info.dissolvesInto != Material::Count) {
            CHECK(info.dissolvesInto != material);
            CHECK(info.dissolvesInto != Material::Empty);
            CHECK(static_cast<size_t>(info.dissolvesInto) < table.size());
        }

        // Ignition energy only on the four fuels that heat sources can fire.
        if (info.ignite > 0) {
            CHECK(material == Material::Oil || material == Material::Wood ||
                  material == Material::Plant || material == Material::Gunpowder);
        }
    }

    // Out-of-range lookups are rejected, not silently mapped.
    bool threw = false;
    try {
        (void)infoOf(Material::Count);
    } catch (const std::logic_error&) {
        threw = true;
    }
    CHECK(threw);
}

void testReactHandlersCoverEveryMaterial() {
    CHECK(!ParticleSimulator::hasReactHandler(Material::Empty));
    for (int i = int(Material::Sand); i < int(Material::Count); ++i) {
        const Material material = Material(i);
        if (!ParticleSimulator::hasReactHandler(material)) {
            ++g_failures;
            std::printf("  FAIL no react handler for %s\n", materialName(material));
        }
    }
    CHECK(!ParticleSimulator::hasReactHandler(Material::Count));
    CHECK(!ParticleSimulator::hasReactHandler(static_cast<Material>(255)));
}

void testInvariantsForEveryMaterial() {
    uint32_t rng = 0x9E3779B9u;
    const auto next = [&rng]() {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    };
    for (int i = int(Material::Sand); i < int(Material::Count); ++i) {
        auto sim = freshSim();
        sim.paintShape(20, 20, 220, 180, ShapeForm::Rect, ShapeStyle::Stroke, 2, Material::Stone);
        const Material material = Material(i);
        for (int blob = 0; blob < 6; ++blob) {
            sim.paint(40 + int(next() % 150u), 40 + int(next() % 110u), 2 + int(next() % 6u), material);
            for (int step = 0; step < 10; ++step) sim.stepOnce();
        }
        std::string why;
        if (!sim.checkInvariants(&why)) {
            ++g_failures;
            std::printf("  FAIL invariant after painting %s: %s\n", materialName(material), why.c_str());
        }
    }
}


// ------------------------------------------------------------------ export encoders

uint32_t testCrc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) crc = (crc & 1u) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

uint32_t testBe32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

uint64_t testFnv1a64(const std::vector<uint8_t>& bytes) {
    uint64_t hash = 14695981039346656037ull;
    for (const uint8_t byte : bytes) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

void testPngExport() {
    const int w = 7;
    const int h = 3;
    std::vector<uint8_t> rgba(size_t(w) * h * 4);
    for (size_t i = 0; i < rgba.size(); i += 4) {
        const int cell = int(i / 4);
        rgba[i + 0] = uint8_t(cell * 9);
        rgba[i + 1] = uint8_t(255 - cell * 7);
        rgba[i + 2] = uint8_t((cell * 37) & 0xFF);
        rgba[i + 3] = uint8_t((cell % 5 == 0) ? 0 : (cell % 5 == 1 ? 255 : 128));
    }
    const std::vector<uint8_t> png = psim::encodePng(rgba, w, h);
    CHECK(png.size() > 40);
    static const uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    CHECK(png.size() >= 8 && std::memcmp(png.data(), kSig, 8) == 0);

    std::vector<uint8_t> idat;
    bool sawIhdr = false;
    bool sawIend = false;
    bool crcOk = true;
    bool structureOk = true;
    size_t pos = 8;
    while (pos + 12 <= png.size()) {
        const uint32_t len = testBe32(png.data() + pos);
        const uint8_t* type = png.data() + pos + 4;
        if (pos + 12 + size_t(len) > png.size()) { structureOk = false; break; }
        const uint32_t stored = testBe32(png.data() + pos + 8 + len);
        if (testCrc32(png.data() + pos + 4, size_t(len) + 4) != stored) crcOk = false;
        if (std::memcmp(type, "IHDR", 4) == 0) {
            const uint8_t* d = png.data() + pos + 8;
            sawIhdr = len == 13 && testBe32(d) == uint32_t(w) && testBe32(d + 4) == uint32_t(h) &&
                d[8] == 8 && d[9] == 6 && d[10] == 0 && d[11] == 0 && d[12] == 0;
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), png.begin() + std::ptrdiff_t(pos + 8), png.begin() + std::ptrdiff_t(pos + 8 + len));
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            sawIend = len == 0;
        }
        pos += 12 + size_t(len);
    }
    CHECK(structureOk && sawIhdr && sawIend && crcOk);
    CHECK(pos == png.size());

    // Inflate the stored-block zlib stream and compare scanlines with the source RGBA.
    std::vector<uint8_t> raw;
    bool zlibOk = idat.size() >= 6 && idat[0] == 0x78 && (((uint32_t(idat[0]) << 8) | idat[1]) % 31) == 0;
    size_t z = 2;
    while (zlibOk) {
        if (z + 5 > idat.size()) { zlibOk = false; break; }
        const uint8_t header = idat[z++];
        if ((header >> 1) != 0) { zlibOk = false; break; }  // encoder emits stored blocks only
        const uint16_t len = uint16_t(idat[z] | (idat[z + 1] << 8));
        const uint16_t nlen = uint16_t(idat[z + 2] | (idat[z + 3] << 8));
        z += 4;
        if (uint16_t(~len) != nlen || z + len > idat.size()) { zlibOk = false; break; }
        raw.insert(raw.end(), idat.begin() + std::ptrdiff_t(z), idat.begin() + std::ptrdiff_t(z + len));
        z += len;
        if ((header & 1u) != 0) break;
    }
    CHECK(zlibOk);
    const size_t stride = size_t(w) * 4 + 1;
    CHECK(raw.size() == stride * size_t(h));
    bool pixelsOk = raw.size() == stride * size_t(h);
    for (int y = 0; y < h && pixelsOk; ++y) {
        if (raw[size_t(y) * stride] != 0) { pixelsOk = false; break; }
        if (std::memcmp(raw.data() + size_t(y) * stride + 1, rgba.data() + size_t(y) * w * 4, size_t(w) * 4) != 0) pixelsOk = false;
    }
    CHECK(pixelsOk);
    uint32_t a = 1;
    uint32_t b = 0;
    for (const uint8_t byte : raw) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    CHECK(z + 4 == idat.size() && testBe32(idat.data() + z) == ((b << 16) | a));

    CHECK(psim::encodePng({}, 0, 4).empty());
    CHECK(psim::encodePng(rgba, w + 1, h).empty());
}

struct DecodedGif {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> palette;  // global colour table (may be empty)
    struct Frame {
        int delay = 0;
        std::vector<uint8_t> indices;
        std::vector<uint8_t> palette;  // local colour table when present, else the global one
    };
    std::vector<Frame> frames;
};

bool testLzwDecode(const std::vector<uint8_t>& data, int minCodeSize, std::vector<uint8_t>& out) {
    const int clear = 1 << minCodeSize;
    const int end = clear + 1;
    std::vector<int> prefix(4096, 0);
    std::vector<uint8_t> suffix(4096, 0);
    int codeSize = minCodeSize + 1;
    int next = clear + 2;
    int prev = -1;
    size_t bitPos = 0;
    const auto readCode = [&](int bits) -> int {
        if (bitPos + size_t(bits) > data.size() * 8) return -1;
        int value = 0;
        for (int i = 0; i < bits; ++i) {
            value |= int((data[bitPos >> 3] >> (bitPos & 7)) & 1u) << i;
            ++bitPos;
        }
        return value;
    };
    std::vector<uint8_t> entry;
    for (;;) {
        const int code = readCode(codeSize);
        if (code < 0) return false;
        if (code == clear) {
            codeSize = minCodeSize + 1;
            next = clear + 2;
            prev = -1;
            continue;
        }
        if (code == end) break;
        entry.clear();
        const auto expand = [&](int codeToExpand) -> bool {
            int guard = 0;
            while (codeToExpand >= clear + 2) {
                entry.push_back(suffix[codeToExpand]);
                codeToExpand = prefix[codeToExpand];
                if (++guard > 4096) return false;
            }
            if (codeToExpand >= clear) return false;
            entry.push_back(uint8_t(codeToExpand));
            return true;
        };
        bool kwkwk = false;
        if (code < clear) {
            entry.push_back(uint8_t(code));
        } else if (code < next) {
            if (!expand(code)) return false;
        } else if (code == next && prev != -1) {
            if (!expand(prev)) return false;
            kwkwk = true;
        } else {
            return false;
        }
        std::reverse(entry.begin(), entry.end());
        if (kwkwk) entry.push_back(entry.front());  // string(prev) + its first character
        out.insert(out.end(), entry.begin(), entry.end());
        if (prev != -1 && next < 4096) {
            prefix[next] = prev;
            suffix[next] = entry[0];
            ++next;
            if (next == (1 << codeSize) && codeSize < 12) ++codeSize;
        }
        prev = code;
    }
    return true;
}

bool testDecodeGif(const std::vector<uint8_t>& bytes, DecodedGif& gif) {
    if (bytes.size() < 13 || std::memcmp(bytes.data(), "GIF89a", 6) != 0) return false;
    gif.width = bytes[6] | (bytes[7] << 8);
    gif.height = bytes[8] | (bytes[9] << 8);
    const uint8_t screenPacked = bytes[10];
    size_t pos = 13;
    gif.palette.clear();
    if ((screenPacked & 0x80u) != 0) {
        const size_t gctBytes = (size_t(1) << ((screenPacked & 7u) + 1)) * 3;
        if (pos + gctBytes > bytes.size()) return false;
        gif.palette.assign(bytes.begin() + std::ptrdiff_t(pos), bytes.begin() + std::ptrdiff_t(pos + gctBytes));
        pos += gctBytes;
    }
    int pendingDelay = 0;
    while (pos < bytes.size()) {
        const uint8_t block = bytes[pos++];
        if (block == 0x3B) return pos == bytes.size() && !gif.frames.empty();
        if (block == 0x21) {
            if (pos >= bytes.size()) return false;
            const uint8_t label = bytes[pos++];
            if (label == 0xF9) {
                if (pos + 6 > bytes.size() || bytes[pos] != 4 || (bytes[pos + 1] & 1u) != 0) return false;
                pendingDelay = bytes[pos + 2] | (bytes[pos + 3] << 8);
                if (bytes[pos + 5] != 0) return false;
                pos += 6;
            } else {
                while (pos < bytes.size()) {
                    const uint8_t len = bytes[pos++];
                    if (len == 0) break;
                    if (pos + len > bytes.size()) return false;
                    pos += len;
                }
            }
            continue;
        }
        if (block == 0x2C) {
            if (pos + 9 > bytes.size()) return false;
            const int w = bytes[pos + 4] | (bytes[pos + 5] << 8);
            const int h = bytes[pos + 6] | (bytes[pos + 7] << 8);
            if (w != gif.width || h != gif.height || (bytes[pos + 8] & 0x40u) != 0) return false;
            const uint8_t desc = bytes[pos + 8];
            pos += 9;
            DecodedGif::Frame frame;
            frame.delay = pendingDelay;
            if ((desc & 0x80u) != 0) {
                const size_t lctBytes = (size_t(1) << ((desc & 7u) + 1)) * 3;
                if (pos + lctBytes > bytes.size()) return false;
                frame.palette.assign(bytes.begin() + std::ptrdiff_t(pos), bytes.begin() + std::ptrdiff_t(pos + lctBytes));
                pos += lctBytes;
            } else {
                frame.palette = gif.palette;
            }
            if (frame.palette.empty()) return false;
            if (pos >= bytes.size()) return false;
            const int minCodeSize = bytes[pos++];
            std::vector<uint8_t> data;
            while (pos < bytes.size()) {
                const uint8_t len = bytes[pos++];
                if (len == 0) break;
                if (pos + len > bytes.size()) return false;
                data.insert(data.end(), bytes.begin() + std::ptrdiff_t(pos), bytes.begin() + std::ptrdiff_t(pos + len));
                pos += len;
            }
            if (!testLzwDecode(data, minCodeSize, frame.indices)) return false;
            if (frame.indices.size() != size_t(w) * size_t(h)) return false;
            gif.frames.push_back(std::move(frame));
            continue;
        }
        return false;
    }
    return false;
}

std::array<uint8_t, 3> testCompositeOverBackground(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    static const uint8_t background[3] = {25, 25, 25};
    const uint32_t alpha = a;
    const uint32_t keep = 255u - alpha;
    return {
        uint8_t((uint32_t(r) * alpha + background[0] * keep + 127u) / 255u),
        uint8_t((uint32_t(g) * alpha + background[1] * keep + 127u) / 255u),
        uint8_t((uint32_t(b) * alpha + background[2] * keep + 127u) / 255u),
    };
}

void testGifExport() {
    struct Swatch { uint8_t r, g, b, a; };
    const int w = 48, h = 16;
    const Swatch swatches0[] = {
        {219, 73, 170, 255}, {255, 255, 255, 255}, {255, 0, 0, 128}, {20, 100, 170, 255},
        {142, 154, 170, 255}, {255, 180, 40, 255}, {46, 150, 42, 255}, {0, 0, 0, 0},
    };
    // Frame 1 uses a completely different hue set: a per-frame palette has to follow it.
    const Swatch swatches1[] = {
        {12, 200, 240, 255}, {240, 30, 60, 255}, {90, 220, 80, 255}, {35, 35, 35, 255},
        {255, 200, 0, 200}, {90, 60, 30, 255}, {180, 180, 200, 128}, {5, 5, 5, 0},
    };
    const auto buildFrame = [&](const Swatch* swatch, std::vector<uint8_t>& rgba,
                                std::vector<std::array<uint8_t, 3>>& expect) {
        rgba.assign(size_t(w) * h * 4, 0);
        expect.resize(size_t(w) * h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const Swatch& s = swatch[x / (w / 8)];
                uint8_t* p = &rgba[(size_t(y) * w + size_t(x)) * 4];
                p[0] = s.r; p[1] = s.g; p[2] = s.b; p[3] = s.a;
                expect[size_t(y) * w + size_t(x)] = testCompositeOverBackground(s.r, s.g, s.b, s.a);
            }
        }
    };
    std::vector<uint8_t> frame0, frame1;
    std::vector<std::array<uint8_t, 3>> expect0, expect1;
    buildFrame(swatches0, frame0, expect0);
    buildFrame(swatches1, frame1, expect1);

    psim::GifEncoder gif(w, h, 3);
    CHECK(gif.valid());
    CHECK(gif.addFrame(frame0, 3));
    CHECK(gif.addFrame(frame1, 4));
    CHECK(gif.addFrame(frame0));  // default delay from the constructor (3 cs)
    CHECK(!gif.addFrame(std::vector<uint8_t>(4, 0)));
    const std::vector<uint8_t> bytes = gif.finish();
    CHECK(gif.finished());
    CHECK(gif.frameCount() == 3);
    CHECK(gif.finish() == bytes);
    CHECK(!gif.addFrame(frame0));
    CHECK(bytes.size() > 800);
    CHECK(bytes.back() == 0x3B);
    static constexpr char kLoop[] = "NETSCAPE2.0";
    CHECK(std::search(bytes.begin(), bytes.end(), kLoop, kLoop + 11) != bytes.end());
    CHECK(bytes.size() > 13 && (bytes[10] & 0x80u) == 0);  // no global table: frames carry local ones

    DecodedGif decoded;
    CHECK(testDecodeGif(bytes, decoded));
    CHECK(decoded.width == w && decoded.height == h);
    CHECK(decoded.frames.size() == 3);
    if (decoded.frames.size() == 3) {
        CHECK(decoded.frames[0].delay == 3);
        CHECK(decoded.frames[1].delay == 4);
        CHECK(decoded.frames[2].delay == 3);
        const auto checkFrame = [&](const DecodedGif::Frame& frame,
                                    const std::vector<std::array<uint8_t, 3>>& expect,
                                    const char* label) {
            CHECK(frame.palette.size() == 768);
            CHECK(frame.indices.size() == expect.size());
            int worst = 0;
            for (size_t i = 0; i < expect.size() && frame.palette.size() == 768; ++i) {
                const uint8_t* c = &frame.palette[size_t(frame.indices[i]) * 3];
                for (int k = 0; k < 3; ++k) worst = std::max(worst, std::abs(int(c[k]) - int(expect[i][k])));
            }
            if (worst > 2) {
                ++g_failures;
                std::printf("  FAIL %s colour error %d\n", label, worst);
            }
            CHECK(worst <= 2);
        };
        checkFrame(decoded.frames[0], expect0, "frame0");
        checkFrame(decoded.frames[1], expect1, "frame1");
        checkFrame(decoded.frames[2], expect0, "frame2");
    }

    // A many-colour gradient frame must stay close to the source (median cut + cached mapping).
    {
        const int gw = 64, gh = 32;
        std::vector<uint8_t> grad(size_t(gw) * gh * 4);
        std::vector<std::array<uint8_t, 3>> expect(size_t(gw) * gh);
        for (int y = 0; y < gh; ++y) {
            for (int x = 0; x < gw; ++x) {
                uint8_t* p = &grad[(size_t(y) * gw + size_t(x)) * 4];
                p[0] = uint8_t(x * 255 / (gw - 1));
                p[1] = uint8_t(y * 255 / (gh - 1));
                p[2] = uint8_t((x + y) * 255 / (gw + gh - 2));
                p[3] = 255;
                expect[size_t(y) * gw + size_t(x)] = {p[0], p[1], p[2]};
            }
        }
        psim::GifEncoder gradient(gw, gh);
        CHECK(gradient.valid());
        CHECK(gradient.addFrame(grad));
        const std::vector<uint8_t> gradBytes = gradient.finish();
        DecodedGif gradDecoded;
        CHECK(testDecodeGif(gradBytes, gradDecoded));
        CHECK(gradDecoded.frames.size() == 1);
        if (gradDecoded.frames.size() == 1) {
            const auto& frame = gradDecoded.frames[0];
            CHECK(frame.delay == 3);
            CHECK(frame.palette.size() == 768);
            CHECK(frame.indices.size() == expect.size());
            int worst = 0;
            for (size_t i = 0; i < expect.size() && frame.palette.size() == 768; ++i) {
                const uint8_t* c = &frame.palette[size_t(frame.indices[i]) * 3];
                for (int k = 0; k < 3; ++k) worst = std::max(worst, std::abs(int(c[k]) - int(expect[i][k])));
            }
            if (worst > 24) std::printf("  note: gradient worst channel error %d\n", worst);
            CHECK(worst <= 24);
        }
    }

    // Argument validation and frame cap.
    psim::GifEncoder bad(0, 4, 10);
    CHECK(!bad.valid());
    CHECK(!bad.addFrame({}));
    psim::GifEncoder tiny(4, 4, 3);
    const std::vector<uint8_t> tinyFrame(size_t(4) * 4 * 4, 0);
    int accepted = 0;
    while (tiny.addFrame(tinyFrame)) ++accepted;
    CHECK(accepted == psim::GifEncoder::kMaxFrames);
    CHECK(!tiny.finish().empty());
}

// ------------------------------------------------------------- save format v2 / v1 compatibility

ParticleSimulator makeSampleSim() {
    ParticleSimulator sim(96, 64);
    sim.cancelIntro();
    sim.clear();
    sim.setBrushRadius(3);
    sim.setMaterial(Material::Water);
    sim.paint(12, 12, 2, Material::Water);
    sim.paint(24, 12, 2, Material::Salt);
    sim.paint(36, 12, 2, Material::Metal);
    sim.paint(48, 12, 2, Material::Lava);
    sim.paint(60, 12, 2, Material::Oil);
    sim.paint(72, 12, 2, Material::Wood);
    sim.paint(84, 12, 2, Material::Sand);
    sim.setSpeed(2.f);
    for (int i = 0; i < 20; ++i) sim.stepOnce();
    sim.setView(0.5f, -0.25f, 1.25f);
    return sim;
}

void testSaveFormatV2Golden() {
    auto sim = makeSampleSim();
    const std::vector<uint8_t> bytes = sim.saveState();
    CHECK(bytes.size() > 16);
    CHECK(std::memcmp(bytes.data(), "PSIM", 4) == 0);
    CHECK(bytes[4] == 2 && bytes[5] == 0);  // version 2, little endian
    CHECK(bytes.size() == 1406);
    CHECK(testFnv1a64(bytes) == 0x8AA94D5BA95DE36Full);  // canonical v2 bytes of the sample world
}

void testLegacyV1FixtureLoads() {
    static const char* kFixture = R"PSIMV1(
5053494d010000006000000040000000
14000000a73c02750000000000000040
000000000000003f000080be0000803f
03000000020000000000000000000000
0b00000044010000bc010000f9010000
a10100004e0000004e0000003b020000
3b020000960000008c0100001e000000
2a000000b60000008c0100001e000000
2a000000d60000008c0100001e000000
2a000000f60000008c0100001e000000
2a000000160100008c0100001e000000
2a000000360100008c0100001e000000
2a000000560100008c0100001e000000
2a000000760100008c0100001e000000
2a000000960100008c0100001e000000
2a000000b60100008c0100001e000000
2a000000d60100008c0100001e000000
2a000000000000000000000000000000
00000000000000000000000000000000
00000000000000000000000000000000
00000000000000000000000000000000
00000000000000000000000000000000
00000000020000000000000000000000
038c0200000000000000000100022d00
00000000000b00000000000000000001
0003570000000000000b000000000000
000000010010ed0000000000000b0000
0000000000000001000b050000000000
000b00000000000000000001000ab100
00000000000e00000000000000000001
00022600000000000001000274000000
000000010002cc000000000000090000
00000000000000010003880000000000
00010003c60000000000000100038700
00000000000900000000000000000001
00106d000000000000010010b9000000
000000010010cf000000000000090000
0000000000000001000bbf0000000000
0001000bd800000000000001000b6c00
00000000000900000000000000000001
000a1600000000000001000af7000000
00000001000a620000000000000c0000
00000000000000010002cf0000000000
00010002b5000000000000010002a500
00000000000100020e00000000000001
0002ab00000000000007000000000000
000000010003aa000000000000010003
7b000000000000010003130000000000
00010003ac000000000000010003d200
00000000000700000000000000000001
00104e0000000000000100105a000000
00000001001057000000000000010010
b8000000000000010010170000000000
000700000000000000000001000b9600
000000000001000ba900000000000001
000b5300000000000001000b74000000
00000001000b42000000000000070000
0000000000000001000aed0000000000
0001000acd00000000000001000aa200
000000000001000a2d00000000000001
000aff0000000000000c000000000000
0000000100022d000000000000010002
e8000000000000010002060000000000
00090000000000000000000100032f00
0000000000010003a100000000000001
00035100000000000009000000000000
00000001001025000000000000010010
5b000000000000010010f80000000000
000900000000000000000001000bdb00
000000000001000bed00000000000001
000bbc00000000000009000000000000
00000001000afe00000000000001000a
e700000000000001000ac40000000000
000e000000000000000000010002b400
00000000000b00000000000000000001
00034e0000000000000b000000000000
000000010010970000000000000b0000
0000000000000001000bc50000000000
000b00000000000000000001000a1d00
0000000000430c000000000000000001
00000000000000038802000000000000
0000010004610000000000000b000000
0000000000000100013b000000000000
32000000000000000000010004ff0000
00000000010004da0000000000000100
04be0000000000000900000000000000
00000100014700000000000001000141
00000000000001000100000000000000
30000000000000000000010004790000
00000000010004160000000000000100
043c000000000000010004f000000000
0000010004c000000000000007000000
00000000000001000137000000000000
01000174000000000000010001ab0000
00000000010001ff0000000000000100
01c00000000000003000000000000000
00000100045d0000000000000100049a
0000000000000100042d000000000000
09000000000000000000010001340000
00000000010001780000000000000100
01f80000000000003200000000000000
0000010004130000000000000b000000
0000000000000100018d000000000000
6b0c0000000000000000
)PSIMV1";
    std::vector<uint8_t> legacy;
    int hi = -1;
    for (const char* p = kFixture; *p != '\0'; ++p) {
        int v = -1;
        if (*p >= '0' && *p <= '9') v = *p - '0';
        else if (*p >= 'a' && *p <= 'f') v = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F') v = *p - 'A' + 10;
        if (v < 0) continue;
        if (hi < 0) hi = v;
        else { legacy.push_back(uint8_t((hi << 4) | v)); hi = -1; }
    }
    CHECK(hi < 0);
    CHECK(legacy.size() == 1658);
    CHECK(legacy[4] == 1 && legacy[5] == 0);  // recorded by the v1 writer

    ParticleSimulator loaded(96, 64);
    loaded.cancelIntro();
    loaded.clear();
    CHECK(loaded.loadState(legacy));
    CHECK(loaded.frame() == 20);
    CHECK(loaded.speed() == 2.f);
    CHECK(loaded.viewX() == 0.5f);
    CHECK(loaded.viewY() == -0.25f);
    CHECK(loaded.countMaterial(Material::Sand) == 13);
    CHECK(loaded.countMaterial(Material::Water) == 13);
    CHECK(loaded.countMaterial(Material::Salt) == 13);
    CHECK(loaded.countMaterial(Material::Wood) == 13);
    CHECK(loaded.countMaterial(Material::Oil) == 13);
    CHECK(loaded.countMaterial(Material::Lava) == 13);
    CHECK(loaded.countMaterial(Material::Metal) == 13);
    std::string why;
    CHECK(loaded.checkInvariants(&why));

    // Loading the legacy bytes then saving must produce the canonical v2 encoding of
    // the same world (byte-identical to saving the original simulation directly).
    const std::vector<uint8_t> upgraded = loaded.saveState();
    CHECK(upgraded.size() > 16 && upgraded[4] == 2);
    const std::vector<uint8_t> direct = makeSampleSim().saveState();
    CHECK(upgraded == direct);

    ParticleSimulator reloaded(96, 64);
    reloaded.cancelIntro();
    reloaded.clear();
    CHECK(reloaded.loadState(upgraded));
    CHECK(reloaded.saveState() == upgraded);
    for (int i = 0; i < 30; ++i) reloaded.stepOnce();  // continues simulating from the upgraded state
    CHECK(reloaded.checkInvariants(&why));

    // v1 corruption is still rejected.
    std::vector<uint8_t> bad = legacy;
    bad[4] = 3;
    CHECK(!loaded.loadState(bad));
    bad = legacy;
    bad.pop_back();
    CHECK(!loaded.loadState(bad));
}

void testSaveV2RejectsMalformedCells() {
    auto sim = makeSampleSim();
    const std::vector<uint8_t> good = sim.saveState();
    const std::vector<uint8_t> before = sim.saveState();
    // Header is 360 bytes; first chunk record starts at 360: x(4) y(4) flags(1) varint run...
    size_t pos = 360;
    CHECK(good.size() > pos + 12);
    if (good.size() > pos + 12) {
        pos += 9;
        const size_t runStart = pos;
        while (pos < good.size() && (good[pos] & 0x80u) != 0) ++pos;
        ++pos;  // end of varint
        CHECK(pos > runStart && pos + 7 <= good.size());
        // Bit 55 of the packed cell (top bit of its 7th byte) is reserved and must be zero.
        std::vector<uint8_t> bad = good;
        bad[pos + 6] |= 0x80u;
        CHECK(!sim.loadState(bad));
        CHECK(sim.saveState() == before);
        // A zero-length run is malformed.
        bad = good;
        bad[runStart] = 0;
        CHECK(!sim.loadState(bad));
        CHECK(sim.saveState() == before);
        // An out-of-range material id in the 5-bit field is rejected.
        bad = good;
        bad[pos] = uint8_t((bad[pos] & 0xE0u) | 31u);
        CHECK(!sim.loadState(bad));
        CHECK(sim.saveState() == before);
    }
}

struct TestCase {
    const char* name;
    void (*fn)();
};

}  // namespace

int main() {
    const TestCase tests[] = {
        {"material metadata", testMaterialMetadata},
        {"png export", testPngExport},
        {"gif export", testGifExport},
        {"save format v2 golden", testSaveFormatV2Golden},
        {"legacy v1 fixture loads", testLegacyV1FixtureLoads},
        {"save v2 rejects malformed cells", testSaveV2RejectsMalformedCells},
        {"material table consistency", testMaterialTableConsistency},
        {"react handlers cover every material", testReactHandlersCoverEveryMaterial},
        {"gravity and pause", testGravityAndPause},
        {"fixed timestep and speed", testFixedTimestepAndSpeed},
        {"spark fuses sand", testSparkFusesSand},
        {"glass quench in cold water", testGlassQuenchInColdWater},
        {"lava turns water to steam", testLavaTurnsWaterToSteam},
        {"save/load round trip", testSaveLoadRoundTrip},
        {"save/load empty and corruption", testSaveLoadEmptyAndRejectsCorruption},
        {"invariants under random editing", testInvariantsUnderRandomEditing},
        {"invariants for every material", testInvariantsForEveryMaterial},
        {"deterministic after restore", testDeterministicAfterRestore},
    };
    for (const TestCase& test : tests) {
        const int before = g_failures;
        std::printf("[test] %s\n", test.name);
        test.fn();
        std::printf("  %s\n", g_failures == before ? "ok" : "FAILED");
    }
    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
