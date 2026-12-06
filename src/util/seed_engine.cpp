#include "util/seed_engine.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <thread>

namespace draxo::seed {

// ══════════════════════════════════════════════════════════════════════
//  Slime chunks
// ══════════════════════════════════════════════════════════════════════
bool isSlimeChunk(int64_t worldSeed, int32_t chunkX, int32_t chunkZ) {
    const int64_t x = chunkX;
    const int64_t z = chunkZ;
    const uint64_t v = static_cast<uint64_t>(worldSeed)
        + static_cast<uint64_t>(x * x * 4987142LL)
        + static_cast<uint64_t>(x * 5947611LL)
        + static_cast<uint64_t>(z * z * 4392871LL)
        + static_cast<uint64_t>(z * 389711LL)
        ^ 987234911ULL;
    JavaRandom rng(static_cast<int64_t>(v));
    return rng.nextInt(10) == 0;
}

// ══════════════════════════════════════════════════════════════════════
//  Structure table (vanilla structure_set parameters, 1.21.x data pack)
// ══════════════════════════════════════════════════════════════════════
static std::vector<StructureType> buildStructureTable() {
    using D = Dimension;
    using S = SpreadType;
    std::vector<StructureType> v;
    auto add = [&](StructureId id, const char* key, const char* label,
                   int spacing, int separation, int64_t salt,
                   S spread, D dim, float freq = 0.0f, bool crackable = true,
                   bool complex = false) {
        StructureType t;
        t.id = id; t.key = key; t.label = label;
        t.spacing = spacing; t.separation = separation; t.salt = salt;
        t.spread = spread; t.dimension = dim;
        t.frequency = freq; t.crackable = crackable; t.netherComplex = complex;
        v.push_back(t);
    };
    // Overworld
    add(StructureId::Village,          "village",          "Village",          34, 8, 10387312LL,  S::Linear,     D::Overworld);
    add(StructureId::DesertPyramid,    "desert_pyramid",   "Desert Pyramid",   32, 8, 14357617LL,  S::Linear,     D::Overworld);
    add(StructureId::JungleTemple,     "jungle_temple",    "Jungle Temple",    32, 8, 14357619LL,  S::Linear,     D::Overworld);
    add(StructureId::SwampHut,         "swamp_hut",        "Swamp Hut",        32, 8, 14357620LL,  S::Linear,     D::Overworld);
    add(StructureId::Igloo,            "igloo",            "Igloo",            32, 8, 14357618LL,  S::Linear,     D::Overworld);
    add(StructureId::PillagerOutpost,  "pillager_outpost", "Pillager Outpost", 32, 8, 165745296LL, S::Linear,     D::Overworld);
    add(StructureId::AncientCity,      "ancient_city",     "Ancient City",     24, 8, 20083232LL,  S::Linear,     D::Overworld);
    add(StructureId::TrailRuins,       "trail_ruins",      "Trail Ruins",      34, 8, 83469867LL,  S::Linear,     D::Overworld);
    add(StructureId::TrialChambers,    "trial_chambers",   "Trial Chambers",   34, 12, 94251327LL, S::Linear,     D::Overworld);
    add(StructureId::OceanRuin,        "ocean_ruin",       "Ocean Ruin",       20, 8, 14357621LL,  S::Linear,     D::Overworld);
    add(StructureId::Shipwreck,        "shipwreck",        "Shipwreck",        24, 4, 165745295LL, S::Linear,     D::Overworld);
    add(StructureId::RuinedPortal,     "ruined_portal",    "Ruined Portal",    40, 15, 34222645LL, S::Linear,     D::Overworld);
    add(StructureId::OceanMonument,    "ocean_monument",   "Ocean Monument",   32, 5, 10387313LL, S::Triangular, D::Overworld);
    add(StructureId::WoodlandMansion,  "woodland_mansion", "Woodland Mansion", 80, 20, 10387319LL,S::Triangular, D::Overworld);
    add(StructureId::BuriedTreasure,   "buried_treasure",  "Buried Treasure",  1, 0, 0LL,         S::Linear,     D::Overworld, 0.01f, false);
    add(StructureId::Mineshaft,        "mineshaft",        "Mineshaft",        1, 0, 0LL,         S::Linear,     D::Overworld, 0.004f, false);
    // Nether
    add(StructureId::NetherComplex,    "nether_complex",   "Fortress / Bastion", 27, 4, 30084232LL, S::Linear,    D::Nether, 0.0f, true, true);
    add(StructureId::NetherFossil,     "nether_fossil",    "Nether Fossil",    2, 1, 14357921LL,  S::Linear,     D::Nether, 0.0f, false);
    // End
    add(StructureId::EndCity,          "end_city",         "End City",         20, 11, 10387313LL, S::Triangular, D::End);
    return v;
}

const std::vector<StructureType>& structureTypes() {
    static const std::vector<StructureType> table = buildStructureTable();
    return table;
}

const StructureType* structureById(StructureId id) {
    for (const auto& t : structureTypes())
        if (t.id == id) return &t;
    return nullptr;
}

const StructureType* structureByKey(const std::string& key) {
    for (const auto& t : structureTypes())
        if (key == t.key) return &t;
    return nullptr;
}

static int floorDiv(int a, int b) {
    int q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
    return q;
}

bool potentialStructureChunk(const StructureType& type, int64_t worldSeed,
                             int32_t regionX, int32_t regionZ,
                             int32_t& outChunkX, int32_t& outChunkZ) {
    if (type.spacing <= 0) return false;
    if (type.frequency > 0.0f) return false; // mineshaft/treasure: not modelled
    const int range = std::max(1, type.spacing - type.separation);
    JavaRandom rng;
    rng.setRegionSeed(worldSeed, regionX, regionZ, type.salt);

    int32_t ox, oz;
    if (type.spread == SpreadType::Triangular) {
        ox = (rng.nextInt(range) + rng.nextInt(range)) / 2;
        oz = (rng.nextInt(range) + rng.nextInt(range)) / 2;
    } else {
        ox = rng.nextInt(range);
        oz = rng.nextInt(range);
    }
    outChunkX = regionX * type.spacing + ox;
    outChunkZ = regionZ * type.spacing + oz;
    return true;
}

int netherComplexKind(int64_t worldSeed, int32_t chunkX, int32_t chunkZ) {
    // 1.18+: ChunkRandom.setCarverSeed(seed, chunkX, chunkZ), nextInt(5).
    // roll < 2 -> fortress (40 %), else bastion (60 %).
    JavaRandom rng;
    rng.setCarverSeed(worldSeed, chunkX, chunkZ);
    const int roll = rng.nextInt(5);
    return roll < 2 ? 0 : 1;
}

bool nearestStructureOrigin(const StructureType& type, int64_t worldSeed,
                            int32_t chunkX, int32_t chunkZ, int regionRadius,
                            int32_t& outChunkX, int32_t& outChunkZ,
                            int32_t& outRegionX, int32_t& outRegionZ) {
    if (type.spacing <= 0 || type.frequency > 0.0f) return false;
    const int rx = floorDiv(chunkX, type.spacing);
    const int rz = floorDiv(chunkZ, type.spacing);
    int best = std::numeric_limits<int>::max();
    bool found = false;
    for (int ax = rx - regionRadius; ax <= rx + regionRadius; ++ax) {
        for (int az = rz - regionRadius; az <= rz + regionRadius; ++az) {
            int32_t cx, cz;
            if (!potentialStructureChunk(type, worldSeed, ax, az, cx, cz)) continue;
            const int d = std::max(std::abs(cx - chunkX), std::abs(cz - chunkZ));
            if (d < best) {
                best = d; found = true;
                outChunkX = cx; outChunkZ = cz;
                outRegionX = ax; outRegionZ = az;
            }
        }
    }
    return found;
}

std::vector<StructurePrediction> predictStructures(int64_t worldSeed,
                                                   int32_t centerChunkX, int32_t centerChunkZ,
                                                   int32_t radiusChunks, Dimension dimension) {
    std::vector<StructurePrediction> out;
    for (const auto& type : structureTypes()) {
        if (type.dimension != dimension) continue;
        if (type.frequency > 0.0f) continue;
        const int minRegX = floorDiv(centerChunkX - radiusChunks, type.spacing);
        const int maxRegX = floorDiv(centerChunkX + radiusChunks, type.spacing);
        const int minRegZ = floorDiv(centerChunkZ - radiusChunks, type.spacing);
        const int maxRegZ = floorDiv(centerChunkZ + radiusChunks, type.spacing);
        for (int rx = minRegX; rx <= maxRegX; ++rx) {
            for (int rz = minRegZ; rz <= maxRegZ; ++rz) {
                int32_t cx, cz;
                if (!potentialStructureChunk(type, worldSeed, rx, rz, cx, cz)) continue;
                const int d = std::max(std::abs(cx - centerChunkX), std::abs(cz - centerChunkZ));
                if (d > radiusChunks) continue;
                StructurePrediction p;
                p.id = type.id; p.chunkX = cx; p.chunkZ = cz; p.distance = d;
                if (type.netherComplex) p.kind = netherComplexKind(worldSeed, cx, cz);
                out.push_back(p);
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const StructurePrediction& a, const StructurePrediction& b) {
        if (a.distance != b.distance) return a.distance < b.distance;
        return static_cast<int>(a.id) < static_cast<int>(b.id);
    });
    return out;
}

// ══════════════════════════════════════════════════════════════════════
//  Seed text
// ══════════════════════════════════════════════════════════════════════
static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

bool parseSeed(const std::string& text, int64_t& out) {
    std::string s = trim(text);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') ||
                          (s.front() == '\'' && s.back() == '\''))) {
        s = trim(s.substr(1, s.size() - 2));
    }
    // Accept "Seed: 123" / "seed=123" pasted from chat or server.properties.
    auto colon = s.find_first_of(":=");
    if (colon != std::string::npos) s = trim(s.substr(colon + 1));
    if (s.empty()) return false;
    if (s.rfind("seed:", 0) == 0 || s.rfind("Seed:", 0) == 0) s = trim(s.substr(5));
    if (s.empty()) return false;

    bool neg = false;
    size_t pos = 0;
    if (s[0] == '+' || s[0] == '-') { neg = (s[0] == '-'); pos = 1; }
    int base = 10;
    if (s.size() >= pos + 2 && s[pos] == '0' && (s[pos + 1] == 'x' || s[pos + 1] == 'X')) {
        base = 16; pos += 2;
    }
    if (pos >= s.size()) return false;

    uint64_t value = 0;
    bool any = false;
    for (; pos < s.size(); ++pos) {
        const char c = s[pos];
        int digit;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (base == 16 && c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (base == 16 && c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        else if (c == '_' || c == '\'') continue;
        else if ((unsigned char)c <= ' ') break;
        else return false;
        // 64-bit wrap is intentional: Java seeds are raw 64-bit longs.
        value = value * static_cast<uint64_t>(base) + static_cast<uint64_t>(digit);
        any = true;
    }
    if (!any) return false;
    if (neg) value = static_cast<uint64_t>(0) - value;
    out = static_cast<int64_t>(value);
    return true;
}

std::string formatSeed(int64_t seed) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(seed));
    return buf;
}

std::string formatSeedHex(int64_t seed) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%016llX", static_cast<unsigned long long>(seed));
    return buf;
}

// ══════════════════════════════════════════════════════════════════════
//  Observations / verification
// ══════════════════════════════════════════════════════════════════════
static bool observationMatches(int64_t seed, const Observation& obs, int tolerance) {
    switch (obs.kind) {
        case ObservationKind::SlimeChunk:
            return isSlimeChunk(seed, obs.chunkX, obs.chunkZ);
        case ObservationKind::NotSlimeChunk:
            return !isSlimeChunk(seed, obs.chunkX, obs.chunkZ);
        case ObservationKind::Structure: {
            const StructureType* type = structureById(obs.structure);
            if (!type || !type->crackable) return true;
            if (type->dimension != obs.dimension) return true;
            if (type->netherComplex && obs.expectedKind >= 0) {
                // Fortresses and bastions share one placement grid. The
                // nearest origin may be the other kind, so walk every
                // candidate region and accept any matching one in range.
                const int rx0 = floorDiv(obs.chunkX, type->spacing);
                const int rz0 = floorDiv(obs.chunkZ, type->spacing);
                for (int ax = rx0 - 2; ax <= rx0 + 2; ++ax) {
                    for (int az = rz0 - 2; az <= rz0 + 2; ++az) {
                        int32_t px = 0, pz = 0;
                        if (!potentialStructureChunk(*type, seed, ax, az, px, pz)) continue;
                        if (std::max(std::abs(px - obs.chunkX), std::abs(pz - obs.chunkZ)) > tolerance)
                            continue;
                        if (netherComplexKind(seed, px, pz) == obs.expectedKind) return true;
                    }
                }
                return false;
            }
            int32_t px = 0, pz = 0, rx = 0, rz = 0;
            if (!nearestStructureOrigin(*type, seed, obs.chunkX, obs.chunkZ, 2, px, pz, rx, rz))
                return false;
            return std::max(std::abs(px - obs.chunkX), std::abs(pz - obs.chunkZ)) <= tolerance;
        }
    }
    return true;
}

std::vector<Observation> observationsForServer(const std::vector<Observation>& all,
                                               const std::string& server) {
    if (server.empty()) return all;
    std::vector<Observation> out;
    out.reserve(all.size());
    for (const auto& o : all)
        if (o.server.empty() || o.server == server) out.push_back(o);
    return out;
}

std::vector<size_t> observationIndicesForServer(const std::vector<Observation>& all,
                                                const std::string& server) {
    std::vector<size_t> out;
    for (size_t i = 0; i < all.size(); ++i)
        if (server.empty() || all[i].server.empty() || all[i].server == server)
            out.push_back(i);
    return out;
}

VerificationResult verifySeed(int64_t worldSeed,
                              const std::vector<Observation>& observations,
                              int tolerance, int minMatch) {
    VerificationResult r;
    r.total = static_cast<int>(observations.size());
    for (const auto& obs : observations)
        if (observationMatches(worldSeed, obs, tolerance)) ++r.matched;
    const int required = (minMatch < 0) ? r.total : std::min(minMatch, r.total);
    r.accepted = (r.matched >= required);
    return r;
}

// ══════════════════════════════════════════════════════════════════════
//  Seed cracker (bounded, multithreaded brute force)
// ══════════════════════════════════════════════════════════════════════
struct SeedCracker::Impl {
    CrackConfig cfg;
    std::vector<Observation> observations;
    std::vector<std::thread> workers;
    mutable std::mutex resultMutex;
    std::vector<int64_t> results;
    std::atomic<bool> running{false};
    std::atomic<bool> cancel{false};
    std::atomic<uint64_t> scanned{0};
    std::atomic<int> finishedThreads{0};
    std::chrono::steady_clock::time_point startedAt;
    int threadCount = 1;

    bool matches(int64_t seed) const {
        int matched = 0;
        const int totalObs = static_cast<int>(observations.size());
        const int required = (cfg.minMatch < 0)
            ? totalObs
            : std::min(cfg.minMatch, totalObs);
        if (required <= 0) return true;
        for (int i = 0; i < totalObs; ++i) {
            if (observationMatches(seed, observations[static_cast<size_t>(i)], cfg.tolerance)) {
                if (++matched >= required) return true;
            } else if (matched + (totalObs - i - 1) < required) {
                return false; // not enough observations left
            }
        }
        return matched >= required;
    }

    bool addResult(int64_t seed) {
        std::lock_guard<std::mutex> lk(resultMutex);
        if (static_cast<int>(results.size()) >= cfg.maxResults) return false;
        results.push_back(seed);
        return true;
    }

    void runSegment(int tid, uint64_t begin, uint64_t end) {
        uint64_t local = 0;
        for (uint64_t i = begin; i < end; ++i) {
            if ((i & 0x3FFFu) == 0) {
                if (cancel.load(std::memory_order_relaxed)) break;
                scanned.fetch_add(local, std::memory_order_relaxed);
                local = 0;
            }
            const uint64_t seedBits = static_cast<uint64_t>(cfg.startSeed) + i;
            const int64_t candidate = static_cast<int64_t>(seedBits);
            if (matches(candidate)) {
                // addResult is the only reader of results here; checking the
                // vector directly would race with the other workers.
                if (!addResult(candidate)) cancel.store(true, std::memory_order_relaxed);
            }
            ++local;
        }
        scanned.fetch_add(local, std::memory_order_relaxed);
        if (finishedThreads.fetch_add(1) + 1 >= threadCount)
            running.store(false, std::memory_order_release);
        (void)tid;
    }
};

SeedCracker::~SeedCracker() {
    stop();
    delete m_impl;
    m_impl = nullptr;
}

bool SeedCracker::start(const CrackConfig& config, const std::vector<Observation>& observations) {
    if (m_impl && m_impl->running.load()) return false;
    // Join stale workers from a finished run.
    if (m_impl) {
        for (auto& t : m_impl->workers) if (t.joinable()) t.join();
        delete m_impl;
        m_impl = nullptr;
    }
    m_impl = new Impl();
    m_impl->cfg = config;
    m_impl->observations = observations;
    m_impl->cfg.seedCount = std::max<uint64_t>(1, config.seedCount);
    m_impl->cfg.maxResults = std::max(1, config.maxResults);
    m_impl->cfg.tolerance = std::max(0, config.tolerance);
    int threads = config.threads > 0 ? config.threads
                                    : static_cast<int>(std::thread::hardware_concurrency());
    threads = std::clamp(threads, 1, 64);
    m_impl->cfg.threads = threads;
    m_impl->results.clear();
    m_impl->scanned.store(0);
    m_impl->finishedThreads.store(0);
    m_impl->cancel.store(false);
    m_impl->running.store(true);
    m_impl->threadCount = threads;
    m_impl->startedAt = std::chrono::steady_clock::now();

    const uint64_t total = m_impl->cfg.seedCount;
    const uint64_t per = total / static_cast<uint64_t>(threads);
    m_impl->workers.reserve(threads);
    for (int t = 0; t < threads; ++t) {
        const uint64_t begin = per * static_cast<uint64_t>(t);
        const uint64_t end = (t + 1 == threads) ? total : per * static_cast<uint64_t>(t + 1);
        m_impl->workers.emplace_back([this, t, begin, end]() {
            m_impl->runSegment(t, begin, end);
        });
    }
    return true;
}

void SeedCracker::stop() {
    if (!m_impl) return;
    m_impl->cancel.store(true);
    for (auto& t : m_impl->workers) if (t.joinable()) t.join();
    m_impl->workers.clear();
    m_impl->running.store(false);
}

bool SeedCracker::isRunning() const {
    return m_impl && m_impl->running.load();
}

CrackProgress SeedCracker::progress() const {
    CrackProgress p;
    if (!m_impl) return p;
    p.running = m_impl->running.load();
    p.scanned = m_impl->scanned.load();
    p.total = m_impl->cfg.seedCount;
    p.threads = m_impl->cfg.threads;
    if (p.total > 0) p.scanned = std::min(p.scanned, p.total);
    const double elapsed = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - m_impl->startedAt).count();
    if (elapsed > 0.001) {
        p.ratePerSecond = static_cast<double>(p.scanned) / elapsed;
        if (p.ratePerSecond > 1.0 && p.scanned < p.total)
            p.etaSeconds = static_cast<double>(p.total - p.scanned) / p.ratePerSecond;
    }
    {
        std::lock_guard<std::mutex> lk(m_impl->resultMutex);
        p.results = static_cast<int>(m_impl->results.size());
    }
    return p;
}

std::vector<int64_t> SeedCracker::results() const {
    if (!m_impl) return {};
    std::lock_guard<std::mutex> lk(m_impl->resultMutex);
    return m_impl->results;
}

void SeedCracker::clearResults() {
    if (!m_impl) return;
    std::lock_guard<std::mutex> lk(m_impl->resultMutex);
    m_impl->results.clear();
}

// ══════════════════════════════════════════════════════════════════════
//  Ore prediction
// ══════════════════════════════════════════════════════════════════════
const char* oreKey(OreId id) {
    switch (id) {
        case OreId::Coal: return "coal";
        case OreId::Iron: return "iron";
        case OreId::Copper: return "copper";
        case OreId::Gold: return "gold";
        case OreId::Redstone: return "redstone";
        case OreId::Diamond: return "diamond";
        case OreId::Emerald: return "emerald";
        case OreId::Lapis: return "lapis";
        case OreId::Quartz: return "quartz";
        case OreId::NetherGold: return "nether_gold";
        case OreId::AncientDebris: return "ancient_debris";
        default: return "?";
    }
}

const char* oreLabel(OreId id) {
    switch (id) {
        case OreId::Coal: return "Coal";
        case OreId::Iron: return "Iron";
        case OreId::Copper: return "Copper";
        case OreId::Gold: return "Gold";
        case OreId::Redstone: return "Redstone";
        case OreId::Diamond: return "Diamond";
        case OreId::Emerald: return "Emerald";
        case OreId::Lapis: return "Lapis";
        case OreId::Quartz: return "Nether Quartz";
        case OreId::NetherGold: return "Nether Gold";
        case OreId::AncientDebris: return "Ancient Debris";
        default: return "?";
    }
}

static std::vector<OreProfile> buildOreProfiles() {
    using O = OreId;
    auto vein = [](O ore, int minY, int maxY, int count, int size,
                   bool tri, int rarity = 1, bool nether = false) {
        OreVeinSpec s;
        s.ore = ore; s.minY = static_cast<int16_t>(minY); s.maxY = static_cast<int16_t>(maxY);
        s.count = static_cast<int16_t>(count); s.size = static_cast<int16_t>(size);
        s.triangular = tri; s.rarity = rarity; s.nether = nether;
        return s;
    };
    std::vector<OreProfile> profiles;

    // ── 1.12 / legacy ──────────────────────────────────────────────
    OreProfile legacy;
    legacy.key = "1.12"; legacy.label = "1.7 - 1.12 (Classic)"; legacy.minVersion = 0;
    legacy.veins = {
        vein(O::Coal, 0, 127, 20, 17, false),
        vein(O::Iron, 0, 63, 20, 9, false),
        vein(O::Gold, 0, 31, 2, 9, false),
        vein(O::Redstone, 0, 15, 8, 8, false),
        vein(O::Diamond, 0, 15, 1, 8, false),
        vein(O::Lapis, 0, 31, 1, 7, false),
        vein(O::Emerald, 4, 31, 3, 1, false),
        vein(O::Quartz, 10, 117, 16, 14, false, 1, true),
        vein(O::NetherGold, 10, 117, 10, 10, false, 1, true),
        vein(O::AncientDebris, 8, 24, 1, 3, true, 1, true),
    };
    profiles.push_back(legacy);

    // ── 1.18+ ──────────────────────────────────────────────────────
    OreProfile modern;
    modern.key = "1.18"; modern.label = "1.18 - 1.20 (Caves & Cliffs)"; modern.minVersion = 18;
    modern.veins = {
        vein(O::Coal, 0, 192, 20, 17, true),
        vein(O::Coal, 136, 320, 30, 17, false),
        vein(O::Iron, -24, 56, 10, 9, true),
        vein(O::Iron, -64, 72, 10, 4, false),
        vein(O::Iron, 80, 320, 90, 9, true),
        vein(O::Copper, -16, 112, 16, 10, true),
        vein(O::Gold, -64, 32, 4, 9, true),
        vein(O::Gold, -64, -48, 1, 9, false),
        vein(O::Redstone, -64, 15, 4, 8, false),
        vein(O::Redstone, -64, -32, 8, 8, true),
        vein(O::Lapis, -32, 32, 2, 7, true),
        vein(O::Lapis, -64, 64, 4, 4, false),
        vein(O::Diamond, -64, 16, 7, 4, true),
        vein(O::Diamond, -64, 16, 4, 8, true),
        vein(O::Diamond, -64, 16, 1, 12, true, 9),
        vein(O::Diamond, -64, -4, 2, 8, false),
        vein(O::Emerald, -16, 320, 12, 3, true),
        vein(O::Quartz, 10, 117, 16, 14, false, 1, true),
        vein(O::NetherGold, 10, 117, 10, 10, false, 1, true),
        vein(O::AncientDebris, 8, 24, 1, 3, true, 1, true),
        vein(O::AncientDebris, 8, 119, 1, 2, false, 1, true),
    };
    profiles.push_back(modern);

    // ── 1.21+ ──────────────────────────────────────────────────────
    OreProfile latest = modern;
    latest.key = "1.21"; latest.label = "1.20.2+ (aktuell)"; latest.minVersion = 21;
    profiles.push_back(latest);
    return profiles;
}

const std::vector<OreProfile>& oreProfiles() {
    static const std::vector<OreProfile> p = buildOreProfiles();
    return p;
}

const OreProfile* oreProfileByKey(const std::string& key) {
    for (const auto& p : oreProfiles())
        if (key == p.key) return &p;
    return nullptr;
}

const OreProfile& defaultOreProfile() {
    const auto& p = oreProfiles();
    return p.back();
}

bool isOrePlausibleAt(OreId ore, int y, Dimension dimension) {
    switch (ore) {
        case OreId::Quartz:
            return dimension == Dimension::Nether && y >= 10 && y <= 117;
        case OreId::NetherGold:
            return dimension == Dimension::Nether && y >= 10 && y <= 117;
        case OreId::AncientDebris:
            return dimension == Dimension::Nether && y >= 8 && y <= 119;
        case OreId::Coal:      return dimension == Dimension::Overworld && y >= 0 && y <= 320;
        case OreId::Iron:      return dimension == Dimension::Overworld && y >= -64 && y <= 320;
        case OreId::Copper:    return dimension == Dimension::Overworld && y >= -16 && y <= 112;
        case OreId::Gold:      return dimension == Dimension::Overworld && y >= -64 && y <= 256;
        case OreId::Redstone:  return dimension == Dimension::Overworld && y >= -64 && y <= 15;
        case OreId::Diamond:   return dimension == Dimension::Overworld && y >= -64 && y <= 16;
        case OreId::Emerald:   return dimension == Dimension::Overworld && y >= -16 && y <= 320;
        case OreId::Lapis:     return dimension == Dimension::Overworld && y >= -64 && y <= 64;
        default: return false;
    }
}

static inline double clampY(double y) {
    if (y < -64.0) return -64.0;
    if (y > 319.0) return 319.0;
    return y;
}

static inline int pickY(JavaRandom& rng, const OreVeinSpec& spec) {
    const int lo = spec.minY;
    const int hi = spec.maxY;
    if (hi <= lo) return lo;
    const int span = hi - lo + 1;
    if (spec.triangular) {
        // Triangle distribution, centred in the ore band (vanilla TriangleHeight).
        return lo + (rng.nextInt(span) + rng.nextInt(span)) / 2;
    }
    return lo + rng.nextInt(span);
}

std::vector<PredictedOre> predictChunkOres(const OreProfile& profile,
                                           int64_t worldSeed,
                                           int32_t chunkX, int32_t chunkZ,
                                           Dimension dimension,
                                           uint32_t oreMask,
                                           int maxBlocks) {
    std::vector<PredictedOre> out;
    if (dimension == Dimension::End) return out;
    out.reserve(128);

    const bool nether = (dimension == Dimension::Nether);
    const int baseX = chunkX * 16;
    const int baseZ = chunkZ * 16;

    for (size_t si = 0; si < profile.veins.size(); ++si) {
        const OreVeinSpec& spec = profile.veins[si];
        if (spec.nether != nether) continue;
        if ((oreMask & (1u << static_cast<int>(spec.ore))) == 0) continue;

        JavaRandom rng;
        const int64_t deco = rng.setDecorationSeed(worldSeed, chunkX, chunkZ);

        for (int attempt = 0; attempt < spec.count; ++attempt) {
            const int featureIndex = 1 + static_cast<int>(si) * 40 + attempt;
            rng.setFeatureSeed(deco, featureIndex, 6);   // GenerationStep.UNDERGROUND_ORES
            if (spec.rarity > 1 && rng.nextInt(spec.rarity) != 0) continue;

            const int ox = baseX + rng.nextInt(16);
            const int oz = baseZ + rng.nextInt(16);
            int oy = pickY(rng, spec);
            oy = static_cast<int>(clampY(static_cast<double>(oy)));
            if (oy < -64 || oy > 319) continue;

            const float angle = rng.nextFloat() * 3.14159265358979323846f;
            const double elong = std::max(0.75, spec.size / 8.0);
            const double cx0 = static_cast<double>(ox) + 0.5 + std::sin(angle) * elong;
            const double cz0 = static_cast<double>(oz) + 0.5 + std::cos(angle) * elong;
            const double cy0 = static_cast<double>(oy) + 0.5;
            const int radius = std::max(1, static_cast<int>(std::ceil(elong + 0.75)));
            const double rxz = elong + 0.75;
            const double ry = std::max(0.9, spec.size / 10.0 + 0.6);
            const double ca = std::cos(angle), sa = std::sin(angle);

            int placed = 0;
            for (int dx = -radius; dx <= radius; ++dx) {
                for (int dy = -radius; dy <= radius; ++dy) {
                    for (int dz = -radius; dz <= radius; ++dz) {
                        const double wx = static_cast<double>(ox + dx) + 0.5 - cx0;
                        const double wz = static_cast<double>(oz + dz) + 0.5 - cz0;
                        const double wy = static_cast<double>(oy + dy) + 0.5 - cy0;
                        const double rx = wx * ca + wz * sa;
                        const double rz = -wx * sa + wz * ca;
                        const double n = (rx * rx) / (rxz * rxz)
                                       + (wy * wy) / (ry * ry)
                                       + (rz * rz) / (rxz * rxz);
                        if (n > 1.0) continue;
                        const int by = oy + dy;
                        if (by < -64 || by > 319) continue;
                        // Keep every predicted block in exactly one chunk so
                        // per-chunk caches and the 2D map never double count.
                        const int bx = ox + dx;
                        const int bz = oz + dz;
                        if (bx < baseX || bx >= baseX + 16) continue;
                        if (bz < baseZ || bz >= baseZ + 16) continue;
                        PredictedOre p;
                        p.x = bx; p.y = by; p.z = bz;
                        p.ore = spec.ore;
                        p.vein = static_cast<uint8_t>(std::min(255, attempt));
                        out.push_back(p);
                        if (++placed >= spec.size) break;
                    }
                    if (placed >= spec.size) break;
                }
                if (placed >= spec.size) break;
            }
            if (static_cast<int>(out.size()) >= maxBlocks) return out;
        }
    }
    return out;
}

OreChunkSummary summarizeChunkOres(const OreProfile& profile, int64_t worldSeed,
                                   int32_t chunkX, int32_t chunkZ, Dimension dimension) {
    OreChunkSummary s;
    s.chunkX = chunkX; s.chunkZ = chunkZ;
    if (dimension == Dimension::End) return s;
    const bool nether = (dimension == Dimension::Nether);
    for (size_t si = 0; si < profile.veins.size(); ++si) {
        const OreVeinSpec& spec = profile.veins[si];
        if (spec.nether != nether) continue;
        JavaRandom rng;
        const int64_t deco = rng.setDecorationSeed(worldSeed, chunkX, chunkZ);
        for (int attempt = 0; attempt < spec.count; ++attempt) {
            rng.setFeatureSeed(deco, 1 + static_cast<int>(si) * 40 + attempt, 6);
            if (spec.rarity > 1 && rng.nextInt(spec.rarity) != 0) continue;
            s.counts[static_cast<int>(spec.ore)] += spec.size;
        }
    }
    return s;
}

// ══════════════════════════════════════════════════════════════════════
//  level.dat / NBT seed extraction
// ══════════════════════════════════════════════════════════════════════
struct NbtCursor {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
    bool ok = true;

    bool need(size_t n) {
        if (!ok || pos > size || n > size - pos) { ok = false; return false; }
        return true;
    }
    uint8_t u8() { if (!need(1)) return 0; return data[pos++]; }
    uint16_t u16() {
        if (!need(2)) return 0;
        const uint16_t v = static_cast<uint16_t>((data[pos] << 8) | data[pos + 1]);
        pos += 2; return v;
    }
    uint32_t u32() {
        if (!need(4)) return 0;
        const uint32_t v = (static_cast<uint32_t>(data[pos]) << 24) |
                           (static_cast<uint32_t>(data[pos + 1]) << 16) |
                           (static_cast<uint32_t>(data[pos + 2]) << 8) | data[pos + 3];
        pos += 4; return v;
    }
    int64_t i64() {
        if (!need(8)) return 0;
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v = (v << 8) | data[pos + static_cast<size_t>(i)];
        pos += 8; return static_cast<int64_t>(v);
    }
    bool skipString() {
        const uint16_t len = u16();
        if (!ok || !need(len)) return false;
        pos += len;
        return true;
    }
};

static bool nbtScanCompound(NbtCursor& c, int depth, bool& found, int64_t& seed);

static bool nbtSkipPayload(NbtCursor& c, uint8_t type, int depth) {
    if (depth > 24) return false;
    switch (type) {
        case 0: return true;
        case 1: c.u8(); return c.ok;
        case 2: c.u16(); return c.ok;
        case 3: c.u32(); return c.ok;
        case 4: c.i64(); return c.ok;
        case 5: c.u32(); return c.ok;   // float: 4 raw bytes
        case 6: c.i64(); return c.ok;   // double: 8 raw bytes
        case 7: {
            const uint32_t n = c.u32();
            if (!c.ok || n > 64u * 1024u * 1024u || !c.need(n)) return false;
            c.pos += n;
            return true;
        }
        case 8: return c.skipString();
        case 9: {
            const uint8_t elem = c.u8();
            const uint32_t n = c.u32();
            if (!c.ok || n > 100000u) return false;
            for (uint32_t i = 0; i < n; ++i)
                if (!nbtSkipPayload(c, elem, depth + 1)) return false;
            return true;
        }
        case 10: {
            bool dummyFound = false;
            int64_t dummySeed = 0;
            return nbtScanCompound(c, depth + 1, dummyFound, dummySeed);
        }
        case 11: {
            const uint32_t n = c.u32();
            return c.ok && n <= 10000000u && c.need(static_cast<size_t>(n) * 4) &&
                   ((c.pos += static_cast<size_t>(n) * 4), true);
        }
        case 12: {
            const uint32_t n = c.u32();
            return c.ok && n <= 10000000u && c.need(static_cast<size_t>(n) * 8) &&
                   ((c.pos += static_cast<size_t>(n) * 8), true);
        }
        default: return false;
    }
}

static bool nbtScanCompound(NbtCursor& c, int depth, bool& found, int64_t& seed) {
    if (depth > 24) return false;
    while (c.ok) {
        const uint8_t type = c.u8();
        if (!c.ok) return false;
        if (type == 0) return true;
        const uint16_t nameLen = c.u16();
        if (!c.ok || !c.need(nameLen)) return false;
        const std::string name(reinterpret_cast<const char*>(c.data + c.pos), nameLen);
        c.pos += nameLen;
        if (type == 4) {
            const int64_t v = c.i64();
            if (!c.ok) return false;
            if (!found && (name == "Seed" || name == "seed")) {
                seed = v;
                found = true;
            }
        } else if (type == 10) {
            if (!nbtScanCompound(c, depth + 1, found, seed)) return false;
        } else if (!nbtSkipPayload(c, type, depth + 1)) {
            return false;
        }
    }
    return false;
}

bool extractSeedFromNbt(const std::vector<uint8_t>& bytes, int64_t& seed) {
    if (bytes.size() < 3 || bytes[0] != 10) return false;
    NbtCursor c{bytes.data(), bytes.size(), 0, true};
    c.u8();                      // root TAG_Compound
    if (!c.skipString()) return false;
    bool found = false;
    if (!nbtScanCompound(c, 0, found, seed)) return false;
    return found;
}

const char* dimensionKey(Dimension d) {
    switch (d) {
        case Dimension::Nether: return "the_nether";
        case Dimension::End: return "the_end";
        default: return "overworld";
    }
}

} // namespace draxo::seed
