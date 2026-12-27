// Headless regression tests for the ParticleSim simulation core.
// Build: cmake --build <build-dir> --target particlesim_tests
// Run:   ctest --test-dir <build-dir> --output-on-failure
//        or run particlesim_tests directly.

#include "ParticleSim.h"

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

struct TestCase {
    const char* name;
    void (*fn)();
};

}  // namespace

int main() {
    const TestCase tests[] = {
        {"material metadata", testMaterialMetadata},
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
