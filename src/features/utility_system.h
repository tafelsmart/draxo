#pragma once
// ══════════════════════════════════════════════════════════════════════
//  DRAXO — Utility-System für den Tab „Nützliches“
//
//  Verbindet Seed-Verwaltung, Seedcracking, Erz-Prognose, X-Ray-Statistik
//  und die Auto-Erkennung von Slime-Chunks mit dem laufenden Spiel.
//  Die eigentliche Mathematik liegt in util/seed_engine.* und ist ohne
//  Minecraft testbar (tests/test_utilities_engine.cpp).
// ══════════════════════════════════════════════════════════════════════

#include "pch.h"
#include "features/seed_store.h"
#include "util/seed_engine.h"

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace draxo {

struct ActualOrePoint {
    int32_t x = 0, y = 0, z = 0;
    int ore = 0; // draxo::seed::OreId
};

class UtilitySystem {
public:
    static UtilitySystem& instance();

    void init();
    void shutdown();
    bool initialized() const { return m_initialized; }

    // ── Seed-Verwaltung ────────────────────────────────────────────
    seed::SeedStore& store() { return m_store; }
    int activeIndex() const;
    seed::SeedProfile* activeProfile();
    void setActiveIndex(int index);
    void bindActiveToServer();
    std::string activeProfileName() const;

    bool hasSeed() const;
    int64_t activeSeed() const;
    void setSeed(int64_t seed, bool persist);
    void setActiveWorldgen(const std::string& key);
    std::string activeWorldgen() const;

    // ── Welt / Server ──────────────────────────────────────────────
    struct WorldSnapshot {
        std::string server;
        std::string dimension;
        double x = 0, y = 0, z = 0;
        bool inWorld = false;
    };
    WorldSnapshot world() const;
    // Aktiviert automatisch das zum aktuellen Server passende Profil.
    // Wird von der Nützliches-Seite aufgerufen (Render-Thread).
    void syncWithServer();
    std::string currentServer();
    seed::Dimension currentDimension() const;
    int playerChunkX() const;
    int playerChunkZ() const;

    // ── Beobachtungen (Seedcracking) ───────────────────────────────
    std::vector<seed::Observation> observations() const;
    void addObservation(const seed::Observation& obs);
    void removeObservation(size_t index);
    void clearObservations();
    void markCurrentChunk(bool slime);
    void setAutoSlimeObserve(bool on);
    bool autoSlimeObserve() const;

    // ── Cracker ────────────────────────────────────────────────────
    seed::SeedCracker& cracker() { return m_cracker; }
    bool startCrack(const seed::CrackConfig& config);
    void stopCrack();
    void adoptResult(int64_t seed);

    // ── Import ─────────────────────────────────────────────────────
    bool importServerProperties(const std::string& path, std::string& message);
    bool importLevelDat(const std::string& path, std::string& message);
    std::string pickServerPropertiesFile();
    std::string pickLevelDatFile();

    // ── X-Ray-Statistik / Anti-Xray-Heuristik ──────────────────────
    struct ScanStats {
        bool valid = false;
        int blocks = 0;
        std::array<int, seed::kOreCount> perOre{};
        int implausible = 0;
        int scannedChunks = 0;
        int affectedChunks = 0;
        int64_t lastScanMs = 0;
        double suspicion = 0.0;
        std::string verdict;
    };
    void reportScanStats(const ScanStats& stats);
    ScanStats scanStats() const;

    struct ActualChunkCounts {
        std::array<int, seed::kOreCount> counts{};
        int total = 0;
    };
    void reportActualOres(const std::vector<ActualOrePoint>& points);
    int actualOreCount(int chunkX, int chunkZ, seed::OreId ore) const;
    int actualChunkTotal(int chunkX, int chunkZ) const;

    // ── Overlay / Prognose ─────────────────────────────────────────
    bool overlayEnabled() const { return m_overlayEnabled.load(); }
    void setOverlayEnabled(bool on);
    bool structuresOverlayEnabled() const { return m_structuresOverlay.load(); }
    void setStructuresOverlayEnabled(bool on);
    int overlayRadius() const { return m_overlayRadius.load(); }
    void setOverlayRadius(int radius);

    void setOreMask(uint32_t mask);
    uint32_t oreMask() const { return m_oreMask.load(); }

    // shared_ptr keeps a cached chunk alive even if the cache is cleared from
    // another thread while the overlay is iterating it.
    std::shared_ptr<const std::vector<seed::PredictedOre>> predictedChunk(int chunkX, int chunkZ);
    void invalidatePredictionCache();
    bool observationsSaveFailed() const { return m_obsSaveFailed.load(); }

    // Wird von XRay::onRender aufgerufen, nachdem Kamera/Matrizen gesetzt
    // wurden. Zeichnet prognostizierte Erze und Strukturen.
    void renderWorldOverlay(double camX, double camY, double camZ);

    static ImU32 oreColor(seed::OreId ore);
    static ImU32 structureColor(seed::StructureId id);

private:
    UtilitySystem() = default;
    ~UtilitySystem() = default;
    UtilitySystem(const UtilitySystem&) = delete;
    UtilitySystem& operator=(const UtilitySystem&) = delete;

    void observerLoop();
    void refreshWorld(JNIEnv* env);
    void autoObserveSlimes(JNIEnv* env);
    void loadSettings();
    void saveSettings();
    void loadObservations();
    void saveObservations();
    seed::Dimension resolveDimensionLocked() const;
    uint64_t packChunk(int x, int z) const;

    mutable std::mutex m_mutex;          // seed, profile, observations, world
    mutable std::mutex m_statsMutex;     // scan stats / actual ores
    mutable std::mutex m_obsFileMutex;   // serializes observation file writes
    std::thread m_observer;
    std::atomic<bool> m_running{false};
    bool m_initialized = false;

    seed::SeedStore m_store{"draxo_seeds.txt"};
    int m_activeIndex = -1;
    int64_t m_seed = 0;
    bool m_hasSeed = false;
    std::string m_worldgen = "1.21";
    std::vector<seed::Observation> m_observations;
    std::atomic<bool> m_obsSaveFailed{false};

    WorldSnapshot m_world;
    std::string m_lastAutoBoundServer;
    // Observer-Thread-only: chunkKey -> Slime-Sichtungen (2 nötig)
    std::unordered_map<uint64_t, int> m_slimeSightingsScratch;

    seed::SeedCracker m_cracker;

    std::atomic<bool> m_autoSlime{true};
    std::atomic<bool> m_overlayEnabled{false};
    std::atomic<bool> m_structuresOverlay{false};
    std::atomic<int> m_overlayRadius{2};
    std::atomic<uint32_t> m_oreMask{0xFFFFFFFFu};

    ScanStats m_stats;
    std::unordered_map<int64_t, ActualChunkCounts> m_actualChunks;

    // Render-Thread-only cache
    uint64_t m_cacheSeed = 0;
    std::string m_cacheProfile;
    seed::Dimension m_cacheDim = seed::Dimension::Overworld;
    std::unordered_map<int64_t, std::shared_ptr<const std::vector<seed::PredictedOre>>> m_predictionCache;
};

} // namespace draxo
