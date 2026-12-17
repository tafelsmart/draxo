#pragma once
#include "modules/module.h"
#include <vector>
#include <mutex>
#include <thread>
#include <string>

class XRay : public Module {
public:
    XRay();
    void onEnable() override;
    void onDisable() override;
    void onUpdate(JNIEnv* env) override;
    void onRender() override;

private:
    void searchLoop();
    void snapshotSettings();

    struct BlockData {
        int x, y, z;
        std::string name;
    };

    struct SettingsSnapshot {
        int   radius = 30;
        float thickness = 1.0f;
        bool  diamond = true;
        bool  iron = true;
        bool  gold = true;
        bool  coal = false;
        bool  emerald = true;
        bool  lapis = false;
        bool  redstone = false;
        bool  netherite = true;
        bool  spawner = true;
    };

    std::vector<BlockData> m_blocks;
    SettingsSnapshot m_cfg;
    std::mutex m_mutex;
    std::thread m_searchThread;
    std::atomic<bool> m_running{false};
};
