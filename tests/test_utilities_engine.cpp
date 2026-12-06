// ══════════════════════════════════════════════════════════════════════
//  DRAXO — Unit tests for the seed / ore engine (no Minecraft needed)
//
//  Build:
//    g++ -std=c++20 -O2 -I src tests/test_utilities_engine.cpp \
//        src/util/seed_engine.cpp src/features/seed_store.cpp -o test.exe
// ══════════════════════════════════════════════════════════════════════
#include "util/seed_engine.h"
#include "features/seed_store.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using namespace draxo::seed;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond) do { \
    ++g_checks; \
    if (!(cond)) { \
        ++g_failures; \
        std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

#define CHECK_EQ(a, b) do { \
    ++g_checks; \
    const auto _va = (a); const auto _vb = (b); \
    if (!(_va == _vb)) { \
        ++g_failures; \
        std::printf("FAIL %s:%d  %s == %s  (%lld != %lld)\n", \
                    __FILE__, __LINE__, #a, #b, \
                    (long long)_va, (long long)_vb); \
    } \
} while (0)

static void testJavaRandom() {
    std::printf("[test] java.util.Random\n");
    JavaRandom r0(0);
    CHECK_EQ(r0.nextInt(), -1155484576);
    JavaRandom r1(1);
    CHECK_EQ(r1.nextInt(), -1155869325);
    JavaRandom r42(42);
    CHECK_EQ(r42.nextInt(100), 30);
    CHECK_EQ(r42.nextInt(100), 63);
    CHECK_EQ(JavaRandom(42).nextInt(50), 30);

    JavaRandom same(0x1234567890ABCDEFLL);
    JavaRandom copy(0x1234567890ABCDEFLL);
    for (int i = 0; i < 32; ++i) CHECK_EQ(same.nextInt(), copy.nextInt());

    for (int i = 0; i < 200; ++i) {
        JavaRandom r(static_cast<int64_t>(i) * 7919);
        for (int j = 0; j < 32; ++j) {
            const int v = r.nextInt(23);
            CHECK(v >= 0 && v < 23);
            const float f = r.nextFloat();
            CHECK(f >= 0.0f && f < 1.0f);
        }
    }
    JavaRandom d(99);
    for (int i = 0; i < 100; ++i) {
        const double v = d.nextDouble();
        CHECK(v >= 0.0 && v < 1.0);
    }
}

static void testSlime() {
    std::printf("[test] slime chunks\n");
    const std::vector<std::pair<int, int>> expected0 = {{2,2},{2,4},{4,2},{7,1}};
    for (const auto& [x, z] : expected0) CHECK(isSlimeChunk(0, x, z));
    CHECK(!isSlimeChunk(0, 0, 0));
    CHECK(!isSlimeChunk(0, 1, 0));

    const std::vector<std::pair<int, int>> expected12345 = {{0,7},{3,0},{3,5},{4,1},{6,7}};
    for (const auto& [x, z] : expected12345) CHECK(isSlimeChunk(12345, x, z));

    // Deterministic and symmetric around the origin (the formula is not
    // symmetric, so just ensure repeated calls agree).
    for (int i = 0; i < 50; ++i) {
        const int64_t seed = static_cast<int64_t>(i) * 8191;
        CHECK(isSlimeChunk(seed, 12, -7) == isSlimeChunk(seed, 12, -7));
    }
    // Negative chunk coordinates must not crash or alias.
    (void)isSlimeChunk(-5, -1234567, 987654);
}

static void testStructures() {
    std::printf("[test] structure placement\n");
    const StructureType* village = structureByKey("village");
    CHECK(village != nullptr);
    const StructureType* fortress = structureByKey("nether_complex");
    CHECK(fortress != nullptr);
    const StructureType* monument = structureByKey("ocean_monument");
    CHECK(monument != nullptr);

    int32_t x = 0, z = 0;
    CHECK(potentialStructureChunk(*village, 12345, 0, 0, x, z));
    CHECK_EQ(x, 21);
    CHECK_EQ(z, 5);
    CHECK(potentialStructureChunk(*fortress, 12345, 0, 0, x, z));
    CHECK_EQ(x, 12);
    CHECK_EQ(z, 20);
    CHECK(potentialStructureChunk(*monument, 12345, 0, 0, x, z));
    CHECK_EQ(x, 3);
    CHECK_EQ(z, 19);
    CHECK_EQ(netherComplexKind(12345, 0, 0), 0);
    CHECK_EQ(netherComplexKind(12345, 5, 3), 1);

    // Boundary/negative regions must stay inside their grid cell.
    for (const auto& type : structureTypes()) {
        if (type.spacing <= 1 || type.frequency > 0.0f) continue;
        for (int rx = -4; rx <= 4; rx += 2) {
            for (int rz = -4; rz <= 4; rz += 2) {
                int32_t cx, cz;
                CHECK(potentialStructureChunk(type, 999, rx, rz, cx, cz));
                CHECK(cx >= rx * type.spacing);
                CHECK(cx < (rx + 1) * type.spacing);
                CHECK(cz >= rz * type.spacing);
                CHECK(cz < (rz + 1) * type.spacing);
            }
        }
    }

    int32_t nx = 0, nz = 0, nrx = 0, nrz = 0;
    CHECK(nearestStructureOrigin(*village, 12345, 21, 5, 1, nx, nz, nrx, nrz));
    CHECK_EQ(nx, 21);
    CHECK_EQ(nz, 5);
    CHECK_EQ(nrx, 0);
    CHECK_EQ(nrz, 0);

    auto preds = predictStructures(12345, 0, 0, 64, Dimension::Overworld);
    CHECK(!preds.empty());
    bool sawVillage = false;
    for (const auto& p : preds)
        if (p.id == StructureId::Village && p.chunkX == 21 && p.chunkZ == 5) sawVillage = true;
    CHECK(sawVillage);
}

static void testParseSeed() {
    std::printf("[test] seed parsing\n");
    int64_t s = 0;
    CHECK(parseSeed("12345", s));            CHECK_EQ(s, 12345);
    CHECK(parseSeed("  -987654321 ", s));    CHECK_EQ(s, -987654321);
    CHECK(parseSeed("0x1F", s));             CHECK_EQ(s, 31);
    CHECK(parseSeed("seed: 77", s));         CHECK_EQ(s, 77);
    CHECK(parseSeed("level-seed=-42", s));   CHECK_EQ(s, -42);
    CHECK(parseSeed("1_000_000", s));        CHECK_EQ(s, 1000000);
    CHECK(parseSeed("-9223372036854775808", s));
    CHECK_EQ(s, INT64_MIN);
    CHECK(parseSeed("9223372036854775807", s));
    CHECK_EQ(s, INT64_MAX);
    CHECK(!parseSeed("", s));
    CHECK(!parseSeed("abc", s));
    CHECK(!parseSeed("0x", s));
    CHECK(!parseSeed("12x", s));

    int64_t round = 0;
    CHECK(parseSeed(formatSeed(-1234567890123LL), round));
    CHECK_EQ(round, -1234567890123LL);
    CHECK(parseSeed(formatSeedHex(0x1234ABCDLL), round));
    CHECK_EQ(round, 0x1234ABCDLL);

    const auto neg = formatSeedHex(-1);
    CHECK(neg == "0xFFFFFFFFFFFFFFFF");
}

static void nbtU16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(static_cast<uint8_t>(x >> 8));
    v.push_back(static_cast<uint8_t>(x));
}
static void nbtStr(std::vector<uint8_t>& v, const char* s) {
    const size_t n = std::strlen(s);
    nbtU16(v, static_cast<uint16_t>(n));
    v.insert(v.end(), s, s + n);
}
static void nbtLong(std::vector<uint8_t>& v, int64_t x) {
    for (int i = 7; i >= 0; --i)
        v.push_back(static_cast<uint8_t>(static_cast<uint64_t>(x) >> (i * 8)));
}

static void testLevelDatNbt() {
    std::printf("[test] level.dat NBT\n");
    std::vector<uint8_t> nbt;
    nbt.push_back(10); nbtStr(nbt, "");          // root compound
    nbt.push_back(10); nbtStr(nbt, "Data");
    nbt.push_back(3);  nbtStr(nbt, "version");   // int payload
    nbt.push_back(0); nbt.push_back(0); nbt.push_back(0x4B); nbt.push_back(0x6D);
    nbt.push_back(4);  nbtStr(nbt, "Seed");
    nbtLong(nbt, -1099484415247045104LL);
    nbt.push_back(10); nbtStr(nbt, "WorldGenSettings");
    nbt.push_back(4);  nbtStr(nbt, "seed");
    nbtLong(nbt, -1099484415247045104LL);
    nbt.push_back(0);                            // end WorldGenSettings
    nbt.push_back(0);                            // end Data
    nbt.push_back(0);                            // end root

    int64_t seed = 0;
    CHECK(extractSeedFromNbt(nbt, seed));
    CHECK_EQ(seed, -1099484415247045104LL);

    // Nested seed without a top-level Data.Seed must still be found.
    std::vector<uint8_t> nested;
    nested.push_back(10); nbtStr(nested, "");
    nested.push_back(10); nbtStr(nested, "Data");
    nested.push_back(10); nbtStr(nested, "WorldGenSettings");
    nested.push_back(4);  nbtStr(nested, "seed");
    nbtLong(nested, 42);
    nested.push_back(0); nested.push_back(0); nested.push_back(0);
    seed = 0;
    CHECK(extractSeedFromNbt(nested, seed));
    CHECK_EQ(seed, 42);

    // Strings and lists are skipped correctly.
    std::vector<uint8_t> withList;
    withList.push_back(10); nbtStr(withList, "");
    withList.push_back(8);  nbtStr(withList, "LevelName"); nbtStr(withList, "Meine Welt");
    withList.push_back(9);  nbtStr(withList, "Bonus");
    withList.push_back(8);                       // element type: string
    withList.push_back(0); withList.push_back(0); withList.push_back(0); withList.push_back(2);
    nbtStr(withList, "a"); nbtStr(withList, "bb");
    withList.push_back(4);  nbtStr(withList, "Seed"); nbtLong(withList, 7);
    withList.push_back(0);
    seed = 0;
    CHECK(extractSeedFromNbt(withList, seed));
    CHECK_EQ(seed, 7);

    // Truncated, non-NBT and seed-less buffers must be rejected safely.
    std::vector<uint8_t> cut = nbt;
    cut.pop_back(); cut.pop_back(); cut.pop_back(); cut.pop_back();
    CHECK(!extractSeedFromNbt(cut, seed));
    CHECK(!extractSeedFromNbt({1, 2, 3}, seed));
    std::vector<uint8_t> noSeed;
    noSeed.push_back(10); nbtStr(noSeed, ""); noSeed.push_back(0);
    CHECK(!extractSeedFromNbt(noSeed, seed));
}

static void testVerificationAndCracking() {
    std::printf("[test] seed verification + cracker\n");
    std::vector<Observation> obs;
    for (const auto& [x, z] : std::vector<std::pair<int,int>>{{2,2},{2,4},{4,2}})
        obs.push_back({ObservationKind::SlimeChunk, x, z, StructureId::NetherComplex, -1,
                       Dimension::Overworld, "test"});
    auto ok = verifySeed(0, obs, 2);
    CHECK(ok.accepted);
    CHECK_EQ(ok.matched, 3);

    // Server scoping keeps other servers' observations out of a view, while
    // observations without a server stay global.
    auto scoped = obs;
    scoped[0].server = "alpha";
    scoped[1].server = "beta";
    scoped[2].server.clear();
    CHECK_EQ((int)observationsForServer(scoped, "alpha").size(), 2);
    CHECK_EQ((int)observationsForServer(scoped, "beta").size(), 2);
    CHECK_EQ((int)observationsForServer(scoped, "gamma").size(), 1);
    const auto alphaIdx = observationIndicesForServer(scoped, "alpha");
    CHECK_EQ((int)alphaIdx.size(), 2);
    CHECK_EQ((int)alphaIdx[0], 0);
    CHECK_EQ((int)alphaIdx[1], 2);

    // Seed 12345 has a nether complex at chunk (12, 20) whose carver roll
    // makes it a bastion (kind 1). The kind-aware check must accept that and
    // reject a fortress claim at the same spot.
    std::vector<Observation> netherObs;
    netherObs.push_back({ObservationKind::Structure, 12, 20, StructureId::NetherComplex, 1,
                         Dimension::Nether, "test"});
    CHECK(verifySeed(12345, netherObs, 2).accepted);
    netherObs[0].expectedKind = 0;
    CHECK(!verifySeed(12345, netherObs, 2).accepted);

    std::vector<Observation> wrong = obs;
    // (2,2) *is* a slime chunk for seed 0, so claiming it is not must fail.
    wrong.push_back({ObservationKind::NotSlimeChunk, 2, 2, StructureId::NetherComplex, -1,
                     Dimension::Overworld, "test"});
    CHECK(!verifySeed(0, wrong, 2).accepted);
    CHECK(verifySeed(0, wrong, 2, 3).accepted);

    // Structure observation of the village at (21,5) for seed 12345.
    Observation vobs{ObservationKind::Structure, 21, 5, StructureId::Village, -1,
                     Dimension::Overworld, "test"};
    std::vector<Observation> so{vobs};
    CHECK(verifySeed(12345, so, 2).accepted);
    CHECK(!verifySeed(54321, so, 0).accepted);

    const int64_t target = 424242;
    std::vector<Observation> crackObs;
    for (int cx = -8; cx <= 8 && crackObs.size() < 5; ++cx) {
        for (int cz = -8; cz <= 8 && crackObs.size() < 5; ++cz) {
            if (isSlimeChunk(target, cx, cz)) {
                crackObs.push_back({ObservationKind::SlimeChunk, cx, cz,
                                    StructureId::NetherComplex, -1,
                                    Dimension::Overworld, "test"});
            }
        }
    }
    CHECK(crackObs.size() >= 3);
    SeedCracker cracker;
    CrackConfig cfg;
    cfg.startSeed = 0;
    cfg.seedCount = 3000000;
    cfg.threads = 8;
    cfg.maxResults = 16;
    CHECK(cracker.start(cfg, crackObs));
    for (int i = 0; i < 400 && cracker.isRunning(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    CHECK(!cracker.isRunning());
    const auto results = cracker.results();
    bool found = false;
    for (int64_t r : results) if (r == target) found = true;
    CHECK(found);
    const auto prog = cracker.progress();
    CHECK_EQ(prog.scanned, cfg.seedCount);
    CHECK(prog.results >= 1);

    // Starting/stopping a long run must be safe.
    SeedCracker stopper;
    CrackConfig big;
    big.seedCount = UINT64_C(1) << 40;
    big.threads = 2;
    CHECK(stopper.start(big, crackObs));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    stopper.stop();
    CHECK(!stopper.isRunning());
}

static void testOreModel() {
    std::printf("[test] ore model\n");
    const auto& profile = *oreProfileByKey("1.21");
    CHECK(oreProfileByKey("does-not-exist") == nullptr);

    auto a = predictChunkOres(profile, 12345, 0, 0, Dimension::Overworld);
    auto b = predictChunkOres(profile, 12345, 0, 0, Dimension::Overworld);
    CHECK(!a.empty());
    CHECK_EQ(a.size(), b.size());
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        CHECK_EQ(a[i].x, b[i].x);
        CHECK_EQ(a[i].y, b[i].y);
        CHECK_EQ(a[i].z, b[i].z);
        CHECK(a[i].x >= 0 && a[i].x < 16);
        CHECK(a[i].z >= 0 && a[i].z < 16);
        CHECK(a[i].y >= -64 && a[i].y <= 319);
        CHECK(a[i].ore != OreId::Quartz);
        CHECK(a[i].ore != OreId::NetherGold);
        CHECK(a[i].ore != OreId::AncientDebris);
    }

    auto nether = predictChunkOres(profile, 12345, 0, 0, Dimension::Nether);
    CHECK(!nether.empty());
    for (const auto& p : nether) {
        CHECK(p.ore == OreId::Quartz || p.ore == OreId::NetherGold ||
              p.ore == OreId::AncientDebris);
        CHECK(p.y >= 8 && p.y <= 119);
    }
    CHECK(predictChunkOres(profile, 12345, 0, 0, Dimension::End).empty());

    const uint32_t diamondsOnly = 1u << static_cast<int>(OreId::Diamond);
    auto diamonds = predictChunkOres(profile, 12345, 4, -7, Dimension::Overworld, diamondsOnly);
    for (const auto& p : diamonds) CHECK(p.ore == OreId::Diamond);

    auto summary = summarizeChunkOres(profile, 12345, 0, 0, Dimension::Overworld);
    CHECK(summary.counts[static_cast<int>(OreId::Coal)] > 0);
    CHECK(summary.counts[static_cast<int>(OreId::Diamond)] > 0);
    CHECK(summary.counts[static_cast<int>(OreId::Quartz)] == 0);

    CHECK(isOrePlausibleAt(OreId::Diamond, -59, Dimension::Overworld));
    CHECK(!isOrePlausibleAt(OreId::Diamond, 40, Dimension::Overworld));
    CHECK(!isOrePlausibleAt(OreId::Diamond, -59, Dimension::Nether));
    CHECK(isOrePlausibleAt(OreId::Quartz, 50, Dimension::Nether));
    CHECK(!isOrePlausibleAt(OreId::Quartz, 50, Dimension::Overworld));
    CHECK(isOrePlausibleAt(OreId::AncientDebris, 15, Dimension::Nether));

    // All profiles must be internally sane.
    for (const auto& p : oreProfiles()) {
        CHECK(p.key != nullptr && p.key[0] != '\0');
        CHECK(!p.veins.empty());
        for (const auto& v : p.veins) {
            CHECK(v.minY <= v.maxY);
            CHECK(v.count >= 0);
            CHECK(v.size > 0);
            CHECK(v.rarity >= 1);
        }
    }
}

static void testSeedStore() {
    std::printf("[test] seed store\n");
    const auto path = (std::filesystem::temp_directory_path() / "draxo_seed_store_test.txt").string();
    std::filesystem::remove(path);

    SeedStore store(path);
    store.load();
    CHECK(store.profiles().empty());

    SeedProfile p;
    p.name = "SMP | Main";
    p.server = "MC.Example.NET";
    p.seed = -123456789;
    p.hasSeed = true;
    p.worldgen = "1.21";
    p.antiXray = "paper2";
    p.notes = "line1\nline2 \\ backslash";
    const int idx = store.add(p);
    CHECK_EQ(idx, 0);
    CHECK(store.save());

    SeedStore loaded(path);
    loaded.load();
    CHECK_EQ(loaded.profiles().size(), 1u);
    CHECK(loaded.profiles()[0].name == p.name);
    CHECK(loaded.profiles()[0].server == p.server);
    CHECK_EQ(loaded.profiles()[0].seed, p.seed);
    CHECK(loaded.profiles()[0].hasSeed);
    CHECK(loaded.profiles()[0].notes == p.notes);
    CHECK_EQ(loaded.findByServer("example.net"), 0);
    CHECK_EQ(loaded.findByServer("mc.example.net"), 0);
    CHECK_EQ(loaded.findByServer("other.net"), -1);
    CHECK_EQ(loaded.findByName("smp | main"), 0);

    const std::string exported = loaded.exportText();
    SeedStore imported((std::filesystem::temp_directory_path() / "draxo_seed_store_test2.txt").string());
    const int count = imported.importText(exported, true);
    CHECK_EQ(count, 1);
    CHECK_EQ(imported.profiles().size(), 1u);
    CHECK(imported.profiles()[0].notes == p.notes);

    imported.profiles()[0].notes = "changed";
    SeedProfile p2 = imported.profiles()[0];
    p2.name = "Second";
    p2.seed = 0;
    p2.hasSeed = false;
    imported.add(p2);
    CHECK_EQ(imported.profiles().size(), 2u);
    CHECK_EQ(imported.findByServer("example.net"), 0); // first match
    CHECK(imported.remove(1));
    CHECK_EQ(imported.profiles().size(), 1u);
    CHECK(imported.save());

    // Invalid import must not wipe the list.
    const int bad = imported.importText("not a profile", true);
    CHECK_EQ(bad, -1);
    CHECK_EQ(imported.profiles().size(), 1u);

    std::filesystem::remove(path);
    std::filesystem::remove(imported.path());
}

int main() {
    std::printf("=== DRAXO utilities engine tests ===\n");
    testJavaRandom();
    testSlime();
    testStructures();
    testParseSeed();
    testLevelDatNbt();
    testVerificationAndCracking();
    testOreModel();
    testSeedStore();
    std::printf("=== %d checks, %d failures ===\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
