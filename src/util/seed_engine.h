#pragma once
// ══════════════════════════════════════════════════════════════════════
//  DRAXO — Seed Engine (pure C++ / no Windows / no ImGui / no JNI)
//
//  Deterministic re-implementation of the parts of Minecraft's world
//  generation that are needed for seed verification, seed cracking and
//  ore prediction:
//
//    * java.util.Random (48-bit LCG) incl. nextInt(bound)
//    * ChunkRandom.setRegionSeed / setCarverSeed / setDecorationSeed
//    * slime chunk predicate (all Java versions since 1.0)
//    * structure placement (RandomSpreadStructurePlacement)
//    * nether fortress / bastion weight roll
//    * deterministic per-chunk ore vein model per worldgen profile
//
//  The engine is deliberately self-contained so it can be unit tested
//  (tests/test_utilities_engine.cpp) without a running game.
// ══════════════════════════════════════════════════════════════════════

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace draxo::seed {

// ──────────────────────────────────────────────────────────────────────
//  java.util.Random
// ──────────────────────────────────────────────────────────────────────
class JavaRandom {
public:
    JavaRandom() { setSeed(0); }
    explicit JavaRandom(int64_t seed) { setSeed(seed); }

    void setSeed(int64_t seed) {
        m_state = (static_cast<uint64_t>(seed) ^ 0x5DEECE66DULL) & kMask;
    }

    // Java: protected int next(int bits)
    int32_t next(int bits) {
        m_state = (m_state * 0x5DEECE66DULL + 0xBULL) & kMask;
        return static_cast<int32_t>(m_state >> (48 - bits));
    }

    int32_t nextInt() { return next(32); }

    // Java: public int nextInt(int bound) — exact contract incl. rejection.
    int32_t nextInt(int32_t bound) {
        if (bound <= 0) return 0;
        if ((bound & -bound) == bound)               // power of two
            return static_cast<int32_t>(
                (static_cast<int64_t>(bound) * static_cast<int64_t>(next(31))) >> 31);
        int32_t bits = 0, val = 0;
        do {
            bits = next(31);
            val  = bits % bound;
            // Java overflows int here; a wrapped negative condition retries.
        } while (static_cast<int64_t>(bits) - val + (bound - 1) > 2147483647LL);
        return val;
    }

    int64_t nextLong() {
        const uint64_t hi = static_cast<uint32_t>(next(32));
        const uint64_t lo = static_cast<uint32_t>(next(32));
        return static_cast<int64_t>((hi << 32) + lo);
    }

    float nextFloat() {
        return static_cast<float>(next(24)) / static_cast<float>(1 << 24);
    }

    double nextDouble() {
        const uint64_t hi = static_cast<uint32_t>(next(26));
        const uint64_t lo = static_cast<uint32_t>(next(27));
        return static_cast<double>((hi << 27) + lo) * (1.0 / 9007199254740992.0);
    }

    bool nextBoolean() { return next(1) != 0; }

    // ChunkRandom.setRegionSeed(seed, regionX, regionZ, salt)
    void setRegionSeed(int64_t worldSeed, int32_t regionX, int32_t regionZ, int64_t salt) {
        const uint64_t v = static_cast<uint64_t>(static_cast<int64_t>(regionX) * 341873128712LL)
                         + static_cast<uint64_t>(static_cast<int64_t>(regionZ) * 132897987541LL)
                         + static_cast<uint64_t>(worldSeed)
                         + static_cast<uint64_t>(salt);
        setSeed(static_cast<int64_t>(v));
    }

    // ChunkRandom.setCarverSeed(seed, chunkX, chunkZ)
    void setCarverSeed(int64_t worldSeed, int32_t chunkX, int32_t chunkZ) {
        setSeed(worldSeed);
        const int64_t a = nextLong();
        const int64_t b = nextLong();
        const uint64_t v = (static_cast<uint64_t>(a) * static_cast<uint64_t>(static_cast<int64_t>(chunkX)))
                         ^ (static_cast<uint64_t>(b) * static_cast<uint64_t>(static_cast<int64_t>(chunkZ)))
                         ^ static_cast<uint64_t>(worldSeed);
        setSeed(static_cast<int64_t>(v));
    }

    // WorldgenRandom.setDecorationSeed(seed, chunkX, chunkZ) — returns the
    // population seed that vanilla uses to seed each placed feature.
    int64_t setDecorationSeed(int64_t worldSeed, int32_t chunkX, int32_t chunkZ) {
        setSeed(worldSeed);
        const uint64_t a = static_cast<uint64_t>(nextLong()) | 1ULL;
        const uint64_t b = static_cast<uint64_t>(nextLong()) | 1ULL;
        const uint64_t v = (static_cast<uint64_t>(static_cast<int64_t>(chunkX)) * a
                          + static_cast<uint64_t>(static_cast<int64_t>(chunkZ)) * b)
                          ^ static_cast<uint64_t>(worldSeed);
        setSeed(static_cast<int64_t>(v));
        return static_cast<int64_t>(v);
    }

    // WorldgenRandom.setFeatureSeed(decorationSeed, featureIndex, step)
    void setFeatureSeed(int64_t decorationSeed, int32_t featureIndex, int32_t step) {
        const uint64_t v = static_cast<uint64_t>(decorationSeed)
                         + static_cast<uint64_t>(featureIndex)
                         + static_cast<uint64_t>(10000LL * step);
        setSeed(static_cast<int64_t>(v));
    }

    uint64_t state() const { return m_state; }

private:
    static constexpr uint64_t kMask = (1ULL << 48) - 1;
    uint64_t m_state = 0;
};

// ──────────────────────────────────────────────────────────────────────
//  Slime chunks
// ──────────────────────────────────────────────────────────────────────
// Vanilla predicate (Overworld, every Java version):
//   new Random(seed + x*x*4987142 + x*5947611 + z*z*4392871 + z*389711
//              ^ 987234911L).nextInt(10) == 0
bool isSlimeChunk(int64_t worldSeed, int32_t chunkX, int32_t chunkZ);

// ──────────────────────────────────────────────────────────────────────
//  Structure placement
// ──────────────────────────────────────────────────────────────────────
enum class SpreadType : uint8_t { Linear = 0, Triangular = 1 };
enum class Dimension : int8_t { Overworld = 0, Nether = -1, End = 1 };

enum class StructureId : int32_t {
    Village = 0,
    DesertPyramid,
    JungleTemple,
    SwampHut,
    Igloo,
    PillagerOutpost,
    AncientCity,
    TrailRuins,
    TrialChambers,
    OceanRuin,
    Shipwreck,
    RuinedPortal,
    OceanMonument,
    WoodlandMansion,
    NetherComplex,
    NetherFossil,
    EndCity,
    BuriedTreasure,
    Mineshaft,
    Count
};

struct StructureType {
    StructureId id          = StructureId::Village;
    const char* key         = "";
    const char* label       = "";
    int32_t spacing         = 1;
    int32_t separation      = 0;
    int64_t salt            = 0;
    SpreadType spread       = SpreadType::Linear;
    Dimension dimension     = Dimension::Overworld;
    // Some structure sets reject most grid cells (buried treasure,
    // mineshaft). Those are not usable as cracking constraints.
    float frequency         = 0.0f;
    bool crackable          = true;
    bool netherComplex      = false;   // fortress + bastion share a grid
};

const std::vector<StructureType>& structureTypes();
const StructureType* structureById(StructureId id);
const StructureType* structureByKey(const std::string& key);

// Candidate chunk for one placement region. Returns false when a
// frequency roll rejects the region (never for crackable structures).
bool potentialStructureChunk(const StructureType& type, int64_t worldSeed,
                             int32_t regionX, int32_t regionZ,
                             int32_t& outChunkX, int32_t& outChunkZ);

// Nether complexes: 0 = fortress, 1 = bastion (vanilla 1.18+ weight roll).
// Returns -1 for non-nether-complex types.
int netherComplexKind(int64_t worldSeed, int32_t chunkX, int32_t chunkZ);

// Closest predicted structure origin within `regionRadius` regions of the
// observation chunk. Used to verify a structure observation.
bool nearestStructureOrigin(const StructureType& type, int64_t worldSeed,
                            int32_t chunkX, int32_t chunkZ, int regionRadius,
                            int32_t& outChunkX, int32_t& outChunkZ,
                            int32_t& outRegionX, int32_t& outRegionZ);

struct StructurePrediction {
    StructureId id = StructureId::Village;
    int32_t chunkX = 0;
    int32_t chunkZ = 0;
    int kind = -1;    // nether complexes only
    int distance = 0; // Chebyshev chunk distance to the query
};

// All predicted structure origins around a chunk (for the map/overlay).
std::vector<StructurePrediction> predictStructures(int64_t worldSeed,
                                                   int32_t centerChunkX, int32_t centerChunkZ,
                                                   int32_t radiusChunks, Dimension dimension);

// ──────────────────────────────────────────────────────────────────────
//  Seed handling
// ──────────────────────────────────────────────────────────────────────
bool parseSeed(const std::string& text, int64_t& out);
std::string formatSeed(int64_t seed);       // decimal
std::string formatSeedHex(int64_t seed);    // 0x…

// Reads Data.Seed (or a nested "seed" TAG_Long) from uncompressed level.dat
// NBT bytes. Returns false if the buffer is not valid NBT or has no seed.
bool extractSeedFromNbt(const std::vector<uint8_t>& nbt, int64_t& seed);

// ──────────────────────────────────────────────────────────────────────
//  Observations + seed verification / cracking
// ──────────────────────────────────────────────────────────────────────
enum class ObservationKind : uint8_t { SlimeChunk = 0, NotSlimeChunk = 1, Structure = 2 };

struct Observation {
    ObservationKind kind = ObservationKind::SlimeChunk;
    int32_t chunkX = 0;
    int32_t chunkZ = 0;
    StructureId structure = StructureId::NetherComplex;
    int expectedKind = -1;      // nether complex: 0 fortress, 1 bastion
    Dimension dimension = Dimension::Overworld;
    std::string source;         // "manual", "slime-entity", ...
    std::string server;         // empty = global, otherwise bound to one server
};

struct VerificationResult {
    int matched = 0;
    int total = 0;
    bool accepted = false;
};

// Verifies a seed against every observation. Structure observations match
// when a predicted origin lies within `tolerance` chunks (Chebyshev).
VerificationResult verifySeed(int64_t worldSeed,
                              const std::vector<Observation>& observations,
                              int tolerance = 2,
                              int minMatch = -1);

// Server-scoped views. An observation with an empty server is global.
std::vector<Observation> observationsForServer(const std::vector<Observation>& all,
                                               const std::string& server);
std::vector<size_t> observationIndicesForServer(const std::vector<Observation>& all,
                                                const std::string& server);

struct CrackConfig {
    int64_t startSeed = 0;
    uint64_t seedCount = (1ULL << 32);
    int threads = 0;                 // 0 = hardware_concurrency
    int maxResults = 32;
    int tolerance = 2;
    int minMatch = -1;               // -1 = every observation must match
};

struct CrackProgress {
    bool running = false;
    uint64_t scanned = 0;
    uint64_t total = 0;
    double ratePerSecond = 0.0;
    double etaSeconds = 0.0;
    int results = 0;
    int threads = 0;
};

class SeedCracker {
public:
    SeedCracker() = default;
    ~SeedCracker();
    SeedCracker(const SeedCracker&) = delete;
    SeedCracker& operator=(const SeedCracker&) = delete;

    bool start(const CrackConfig& config, const std::vector<Observation>& observations);
    void stop();
    bool isRunning() const;
    CrackProgress progress() const;
    std::vector<int64_t> results() const;
    void clearResults();

private:
    struct Impl;
    Impl* m_impl = nullptr;
};

// ──────────────────────────────────────────────────────────────────────
//  Ore prediction model
// ──────────────────────────────────────────────────────────────────────
enum class OreId : uint8_t {
    Coal = 0, Iron, Copper, Gold, Redstone, Diamond, Emerald, Lapis,
    Quartz, NetherGold, AncientDebris, Count
};
constexpr int kOreCount = static_cast<int>(OreId::Count);

const char* oreKey(OreId id);
const char* oreLabel(OreId id);

struct OreVeinSpec {
    OreId ore = OreId::Coal;
    int16_t minY = 0;
    int16_t maxY = 64;
    int16_t count = 1;       // placement attempts per chunk
    int16_t size = 8;        // vein size
    bool triangular = false; // triangular Y distribution
    bool deepslate = false;  // deepslate variant below y=0
    int rarity = 1;          // 1 = every chunk, 9 = one in nine chunks
    bool nether = false;
};

struct OreProfile {
    const char* key = "";
    const char* label = "";
    int minVersion = 0;
    std::vector<OreVeinSpec> veins;
};

const std::vector<OreProfile>& oreProfiles();
const OreProfile* oreProfileByKey(const std::string& key);
const OreProfile& defaultOreProfile();

struct PredictedOre {
    int32_t x = 0, y = 0, z = 0;
    OreId ore = OreId::Coal;
    uint8_t vein = 0;
};

// Deterministic vein model. `oreMask` bit i enables OreId i. Predicted
// positions are the model's best reconstruction of vanilla vein placement;
// they are meant for unexplored chunks and anti-Xray servers.
std::vector<PredictedOre> predictChunkOres(const OreProfile& profile,
                                           int64_t worldSeed,
                                           int32_t chunkX, int32_t chunkZ,
                                           Dimension dimension,
                                           uint32_t oreMask = 0xFFFFFFFFu,
                                           int maxBlocks = 2048);

// Expected number of attempts/blocks per chunk for a heat map.
struct OreChunkSummary {
    int32_t chunkX = 0, chunkZ = 0;
    int counts[kOreCount] = {};
};

OreChunkSummary summarizeChunkOres(const OreProfile& profile, int64_t worldSeed,
                                   int32_t chunkX, int32_t chunkZ,
                                   Dimension dimension);

// Checks that a scanned ore block is plausible for the dimension/height.
bool isOrePlausibleAt(OreId ore, int y, Dimension dimension);

// Human readable helpers used by the UI.
const char* dimensionKey(Dimension d);

} // namespace draxo::seed
