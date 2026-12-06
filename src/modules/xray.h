#pragma once
#include "modules/module.h"
#include "util/seed_engine.h"
#include <vector>
#include <mutex>
#include <thread>
#include <string>
#include <atomic>
#include <array>

class XRay : public Module {
public:
    XRay();
    ~XRay() override;
    void onEnable() override;
    void onDisable() override;
    void onRender() override;

    struct BlockData {
        int x = 0, y = 0, z = 0;
        int ore = -1;   // draxo::seed::OreId, -1 = spawner/other
    };

    // Thread-safe snapshot for the Nützliches map / diagnostics.
    std::vector<BlockData> snapshot() const;
    // Copies the UI-owned setting maps into atomics read by the scan and
    // render threads. Call on the render thread (onRender does it) or when
    // enabling the module.
    void publishSettings();
    int64_t lastScanMs() const { return m_lastScanMs; }
    int lastScanBlocks() const { return m_lastScanBlocks; }
    bool hasScanned() const { return m_scannedOnce; }

private:
    void searchLoop();
    void reportToUtility(const std::vector<BlockData>& blocks, int radius,
                         int centerX, int centerZ);

    std::vector<BlockData> m_blocks;
    mutable std::mutex m_mutex;
    std::thread m_searchThread;
    std::atomic<bool> m_running{false};
    std::array<std::atomic<bool>, draxo::seed::kOreCount> m_oreOn{};
    std::atomic<bool> m_spawnerOn{true};
    std::atomic<bool> m_tracersOn{false};
    std::atomic<bool> m_labelsOn{false};
    std::atomic<bool> m_fadeOn{true};
    std::atomic<bool> m_filterFake{true};
    std::atomic<bool> m_axStatsOn{true};
    std::atomic<float> m_thickness{1.0f};
    std::atomic<float> m_opacity{0.95f};
    std::atomic<float> m_radius{24.0f};
    std::atomic<int> m_maxBlocks{8000};
    std::atomic<int> m_scanMs{1500};
    std::atomic<bool> m_scannedOnce{false};
    std::atomic<int64_t> m_lastScanMs{0};
    std::atomic<int> m_lastScanBlocks{0};
};
