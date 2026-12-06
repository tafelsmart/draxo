#include "pch.h"
#include "core/strcrypt.h"
#include "modules/xray.h"
#include "sdk/minecraft.h"
#include "core/jvm_wrapper.h"
#include "render/esp_renderer.h"
#include "render/notifications.h"
#include "features/utility_system.h"
#include "config/mappings.h"

#include <algorithm>
#include <chrono>
#include <cstring>

using draxo::seed::OreId;
using draxo::seed::kOreCount;
using draxo::UtilitySystem;

namespace {

int classifyOre(const std::string& raw) {
    std::string n = raw;
    const size_t dot = n.find_last_of('.');
    if (dot != std::string::npos) n = n.substr(dot + 1);
    // Only actual ore blocks. "raw_iron_block", "coal_block" etc. are
    // storage blocks and must never light up as ores.
    if (n.find("raw_") != std::string::npos) return -1;
    if (n.find("_block") != std::string::npos) return -1;
    if (n.find("ore") == std::string::npos && n.find("debris") == std::string::npos)
        return -1;
    if (n.find("diamond") != std::string::npos) return (int)OreId::Diamond;
    if (n.find("emerald") != std::string::npos) return (int)OreId::Emerald;
    if (n.find("redstone") != std::string::npos) return (int)OreId::Redstone;
    if (n.find("lapis") != std::string::npos) return (int)OreId::Lapis;
    if (n.find("copper") != std::string::npos) return (int)OreId::Copper;
    if (n.find("quartz") != std::string::npos) return (int)OreId::Quartz;
    if (n.find("nether_gold") != std::string::npos) return (int)OreId::NetherGold;
    if (n.find("debris") != std::string::npos) return (int)OreId::AncientDebris;
    if (n.find("iron") != std::string::npos) return (int)OreId::Iron;
    if (n.find("gold") != std::string::npos) return (int)OreId::Gold;
    if (n.find("coal") != std::string::npos) return (int)OreId::Coal;
    return -1;
}

bool isSpawnerName(const std::string& n) {
    return n.find("spawner") != std::string::npos;
}

// Rare/valuable ores survive the block cap first when many ores are enabled.
int orePriority(int ore) {
    switch ((OreId)ore) {
        case OreId::Diamond:       return 100;
        case OreId::AncientDebris: return 95;
        case OreId::Emerald:       return 90;
        case OreId::Gold:          return 80;
        case OreId::Iron:          return 70;
        case OreId::Redstone:      return 60;
        case OreId::Lapis:         return 55;
        case OreId::Copper:        return 50;
        case OreId::Quartz:        return 40;
        case OreId::NetherGold:    return 35;
        case OreId::Coal:          return 20;
        default:                   return 10; // spawner
    }
}

} // namespace

XRay::XRay() : Module("X-Ray", ModuleCategory::RENDER, 0,
    "Xray-System: Erzfilter, Erz-ESP, Anti-Xray-Erkennung und Seed-Prognose") {
    defineGroup("Erz-Filter");
    defineBool("diamond",  "Diamond",   true);
    defineBool("iron",     "Iron",      true);
    defineBool("gold",     "Gold",      true);
    defineBool("coal",     "Coal",      false);
    defineBool("emerald",  "Emerald",   true);
    defineBool("lapis",    "Lapis",     false);
    defineBool("redstone", "Redstone",  false);
    defineBool("copper",   "Copper",    false);
    defineBool("netherite","Ancient Debris", true);
    defineBool("quartz",   "Nether Quartz",   false);
    defineBool("nethergold","Nether Gold",    false);
    defineBool("spawner",  "Spawner",   true);
    defineGroupEnd();

    defineGroup("Darstellung");
    defineFloat("radius",    "Scan Radius",   24.0f, 8.0f, 60.0f, "%.0f");
    defineFloat("thickness", "Thickness",      1.0f, 0.5f, 5.0f, "%.1f");
    defineFloat("opacity",   "Opacity",        0.95f, 0.15f, 1.0f, "%.2f");
    defineBool("tracers",    "Tracer Lines",   false);
    defineBool("labels",     "Ore Labels",     false);
    defineBool("fade",       "Distance Fade",  true);
    defineInt("max_blocks",  "Max Ore Blocks", 8000, 500, 20000);
    defineInt("scan_ms",     "Scan Interval (ms)", 1500, 400, 6000);
    defineGroupEnd();

    defineGroup("Anti-Xray");
    defineMode("ax_mode", "Server Protection", 0,
               {"Auto", "Keine", "Paper Engine 1", "Paper Engine 2",
                "Paper Engine 3", "Orebfuscator"});
    defineBool("ax_filter", "Fake-Erz-Filter (unplausible Y-Werte)", true);
    defineBool("ax_stats",  "Statistik an Nützliches melden", true);
    defineGroupEnd();

    addSearchTag("wallhack");
    addSearchTag("ores");
    addSearchTag("seed");
    addSearchTag("anti-xray");
    addSearchTag("paper");
}

XRay::~XRay() {
    m_running = false;
    if (m_searchThread.joinable()) m_searchThread.join();
}

void XRay::publishSettings() {
    std::lock_guard<std::mutex> lk(m_mutex);
    auto b = [&](const char* key) {
        auto it = m_boolSettings.find(key);
        return it != m_boolSettings.end() && it->second;
    };
    m_oreOn[(int)OreId::Diamond]       = b("diamond");
    m_oreOn[(int)OreId::Iron]          = b("iron");
    m_oreOn[(int)OreId::Gold]          = b("gold");
    m_oreOn[(int)OreId::Coal]          = b("coal");
    m_oreOn[(int)OreId::Emerald]       = b("emerald");
    m_oreOn[(int)OreId::Lapis]         = b("lapis");
    m_oreOn[(int)OreId::Redstone]      = b("redstone");
    m_oreOn[(int)OreId::Copper]        = b("copper");
    m_oreOn[(int)OreId::Quartz]        = b("quartz");
    m_oreOn[(int)OreId::NetherGold]    = b("nethergold");
    m_oreOn[(int)OreId::AncientDebris] = b("netherite");
    m_spawnerOn = b("spawner");
    m_tracersOn = b("tracers");
    m_labelsOn = b("labels");
    m_fadeOn = b("fade");
    m_filterFake = b("ax_filter");
    m_axStatsOn = b("ax_stats");
    m_thickness.store(m_floatSettings["thickness"]);
    m_opacity.store(m_floatSettings["opacity"]);
    m_radius.store(m_floatSettings["radius"]);
    m_maxBlocks.store(m_intSettings["max_blocks"]);
    m_scanMs.store(m_intSettings["scan_ms"]);
}

void XRay::onEnable() {
    if (m_searchThread.joinable()) return;
    publishSettings();
    m_running = true;
    m_blocks.clear();
    m_scannedOnce.store(false);
    m_searchThread = std::thread(&XRay::searchLoop, this);
    Notifications::push("X-Ray", "Scanner gestartet");
}

void XRay::onDisable() {
    m_running = false;
    if (m_searchThread.joinable()) m_searchThread.join();
    std::lock_guard<std::mutex> lk(m_mutex);
    m_blocks.clear();
}

std::vector<XRay::BlockData> XRay::snapshot() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_blocks;
}

// ══════════════════════════════════════════════════════════════════════
//  Render
// ══════════════════════════════════════════════════════════════════════
void XRay::onRender() {
    if (!m_enabled) return;
    publishSettings();
    auto cam = CMinecraft::getCameraData();
    if (!cam.valid) return;

    EspRenderer::setFOV(cam.fov);
    EspRenderer::setMatrices(cam.hasMatrices, cam.viewMatrix, cam.projMatrix);
    EspRenderer::updateCamera(cam.x, cam.y, cam.z, cam.yaw, cam.pitch,
                              EspRenderer::getScreenW(), EspRenderer::getScreenH());

    // Read the atomics published by publishSettings(). The scan thread never
    // touches the unordered setting maps, so the UI can keep its references.
    bool on[kOreCount] = {};
    for (int i = 0; i < kOreCount; ++i) on[i] = m_oreOn[(size_t)i].load();
    const bool spawner = m_spawnerOn.load();
    const float thick = m_thickness.load();
    const float opacity = m_opacity.load();
    const bool tracers = m_tracersOn.load();
    const bool labels = m_labelsOn.load();
    const bool fade = m_fadeOn.load();
    const bool plausibility = m_filterFake.load();
    const int maxDraw = m_maxBlocks.load();
    const float scanRadius = m_radius.load();

    std::vector<BlockData> blocks;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        blocks = m_blocks;
    }

    const draxo::seed::Dimension dim = UtilitySystem::instance().currentDimension();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 screenCenter(ImGui::GetIO().DisplaySize.x * 0.5f,
                              ImGui::GetIO().DisplaySize.y * 0.5f);
    int labelBudget = 200;
    int drawn = 0;

    for (const auto& b : blocks) {
        if (drawn >= maxDraw) break;
        const bool isSpawner = (b.ore < 0);
        if (isSpawner) {
            if (!spawner) continue;
        } else {
            if (b.ore >= kOreCount || !on[b.ore]) continue;
            if (plausibility && !draxo::seed::isOrePlausibleAt((OreId)b.ore, b.y, dim))
                continue;
        }

        const double dx = (b.x + 0.5) - cam.x;
        const double dy = (b.y + 0.5) - cam.y;
        const double dz = (b.z + 0.5) - cam.z;
        const float dist = (float)std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > scanRadius + 8.0f) continue;

        float alpha = opacity;
        if (fade) alpha *= std::clamp(1.15f - dist / (scanRadius * 1.8f), 0.18f, 1.0f);
        ImU32 base = isSpawner ? IM_COL32(255, 110, 110, 220)
                               : UtilitySystem::oreColor((OreId)b.ore);
        const int a = (int)(((base >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
        const ImU32 col = (base & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT);

        EspRenderer::draw3DBox(b.x, b.y, b.z, b.x + 1.0, b.y + 1.0, b.z + 1.0, col, thick);
        ++drawn;

        if (tracers) {
            ImVec2 sp;
            if (EspRenderer::tracerToScreen(b.x + 0.5, b.y + 0.5, b.z + 0.5, sp))
                dl->AddLine(screenCenter, sp, col, 1.2f);
        }
        if (labels && labelBudget-- > 0) {
            ImVec2 sp;
            if (EspRenderer::worldToScreen(b.x + 0.5, b.y + 1.0, b.z + 0.5, sp)) {
                const char* name = isSpawner ? "Spawner"
                                             : draxo::seed::oreLabel((OreId)b.ore);
                char buf[96];
                std::snprintf(buf, sizeof(buf), "%s  %.0fm", name, dist);
                dl->AddText(ImVec2(sp.x + 2, sp.y), col, buf);
            }
        }
    }

    // Seed-Prognose / Strukturen werden vom Nützliches-System gezeichnet.
    UtilitySystem::instance().renderWorldOverlay(cam.x, cam.y, cam.z);
}

// ══════════════════════════════════════════════════════════════════════
//  Scan-Thread
// ══════════════════════════════════════════════════════════════════════
void XRay::reportToUtility(const std::vector<BlockData>& blocks, int radius,
                           int centerX, int centerZ) {
    UtilitySystem& util = UtilitySystem::instance();

    UtilitySystem::ScanStats stats;
    stats.valid = true;
    stats.lastScanMs = m_lastScanMs.load();
    // Number of 16x16 chunks the scanned cube actually intersects, with
    // floor division so negative coordinates are counted correctly.
    auto floorDiv16 = [](int v) { return v >= 0 ? v / 16 : -((-v + 15) / 16); };
    const int chunksX = floorDiv16(centerX + radius) - floorDiv16(centerX - radius) + 1;
    const int chunksZ = floorDiv16(centerZ + radius) - floorDiv16(centerZ - radius) + 1;
    stats.scannedChunks = std::max(1, chunksX * chunksZ);
    const draxo::seed::Dimension dim = util.currentDimension();
    const bool filterFake = m_filterFake.load();
    std::vector<draxo::ActualOrePoint> points;
    points.reserve(blocks.size());
    for (const auto& b : blocks) {
        if (b.ore < 0 || b.ore >= kOreCount) continue;
        const bool plausible = draxo::seed::isOrePlausibleAt((OreId)b.ore, b.y, dim);
        stats.perOre[(size_t)b.ore]++;
        if (!plausible) stats.implausible++;
        if (filterFake && !plausible) continue;
        draxo::ActualOrePoint p;
        p.x = b.x; p.y = b.y; p.z = b.z; p.ore = b.ore;
        points.push_back(p);
    }
    stats.blocks = (int)blocks.size();
    stats.affectedChunks = stats.scannedChunks;
    util.reportScanStats(stats);
    util.reportActualOres(points);
}

void XRay::searchLoop() {
    JNIEnv* env = JvmWrapper::getEnv();
    if (!env) return;

    jclass mPosCls = JvmWrapper::findClass(Mappings::MutableBlockPos_Class);
    jmethodID initP = JvmWrapper::getMethodID(mPosCls, Mappings::MutableBlockPos_Init, Mappings::MutableBlockPos_Init_Sig);
    jmethodID setP  = JvmWrapper::getMethodID(mPosCls, Mappings::MutableBlockPos_set, Mappings::MutableBlockPos_set_Sig);
    jclass lvlCls   = JvmWrapper::findClass(Mappings::ClientLevel_Class);
    jmethodID getState = JvmWrapper::getMethodID(lvlCls, Mappings::Level_getBlockState, Mappings::Level_getBlockState_Sig);
    jclass stCls    = JvmWrapper::findClass(Mappings::BlockState_Class);
    jmethodID getBlock = JvmWrapper::getMethodID(stCls, Mappings::BlockState_getBlock, Mappings::BlockState_getBlock_Sig);
    jclass blkCls   = JvmWrapper::findClass(Mappings::Block_Class);
    jmethodID getName = JvmWrapper::getMethodID(blkCls, Mappings::Block_getName, Mappings::Block_getName_Sig);
    jclass compCls  = JvmWrapper::findClass(Mappings::Component_Class);
    jmethodID compStr = compCls ? JvmWrapper::getMethodID(compCls, Mappings::Component_getString, Mappings::Component_getString_Sig) : nullptr;

    if (!initP || !setP || !getState || !getBlock || !getName || !compStr) return;

    jobject pos = env->NewObject(mPosCls, initP, 0, 0, 0);
    jobject gRef = env->NewGlobalRef(pos);
    env->DeleteLocalRef(pos);

    while (m_running) {
        env->PushLocalFrame(256);
        auto cam = CMinecraft::getCameraData();
        int r = (int)m_radius.load();
        int interval = m_scanMs.load();
        int maxBlocks = m_maxBlocks.load();
        const bool axStats = m_axStatsOn.load();
        r = std::clamp(r, 8, 60);
        interval = std::clamp(interval, 400, 6000);
        maxBlocks = std::clamp(maxBlocks, 500, 20000);

        if (!cam.valid) {
            env->PopLocalFrame(nullptr);
            for (int i = 0; i < 10 && m_running; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        const auto scanStart = std::chrono::steady_clock::now();
        std::vector<BlockData> newBlocks;
        newBlocks.reserve(512);
        jobject world = CMinecraft::getWorld();
        if (!world) {
            env->PopLocalFrame(nullptr);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            continue;
        }
        const int cx = (int)cam.x, cy = (int)cam.y, cz = (int)cam.z;

        for (int x = cx - r; x <= cx + r && m_running; ++x) {
            for (int z = cz - r; z <= cz + r && m_running; ++z) {
                for (int y = cy - r; y <= cy + r && m_running; ++y) {
                    if (y < -64 || y > 320) continue;
                    env->PushLocalFrame(16);
                    // A pending Java exception makes every further JNI call
                    // undefined. Clear it after each step instead of letting
                    // it poison the rest of the scan.
                    auto failed = [&]() {
                        if (env->ExceptionCheck()) { env->ExceptionClear(); return true; }
                        return false;
                    };
                    env->CallObjectMethod(gRef, setP, x, y, z);
                    if (failed()) { env->PopLocalFrame(nullptr); continue; }
                    jobject st = env->CallObjectMethod(world, getState, gRef);
                    if (failed()) { env->PopLocalFrame(nullptr); continue; }
                    if (st) {
                        jobject blk = env->CallObjectMethod(st, getBlock);
                        if (failed()) { env->PopLocalFrame(nullptr); continue; }
                        if (blk) {
                            jobject comp = env->CallObjectMethod(blk, getName);
                            if (failed()) { env->PopLocalFrame(nullptr); continue; }
                            if (comp) {
                                jstring js = (jstring)env->CallObjectMethod(comp, compStr);
                                if (failed()) { env->PopLocalFrame(nullptr); continue; }
                                if (js) {
                                    std::string n = JvmWrapper::jstringToString(js);
                                    const int ore = classifyOre(n);
                                    if (ore >= 0 || isSpawnerName(n)) {
                                        if ((int)newBlocks.size() < 40000) {
                                            newBlocks.push_back({x, y, z, ore});
                                        }
                                    }
                                }
                            }
                        }
                    }
                    env->PopLocalFrame(nullptr);
                }
            }
        }
        if (world) env->DeleteLocalRef(world);

        if (m_running) {
            const auto scanEnd = std::chrono::steady_clock::now();
            const int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                scanEnd - scanStart).count();
            if ((int)newBlocks.size() > maxBlocks) {
                std::stable_sort(newBlocks.begin(), newBlocks.end(),
                                 [](const BlockData& a, const BlockData& b) {
                                     return orePriority(a.ore) > orePriority(b.ore);
                                 });
                newBlocks.resize(static_cast<size_t>(maxBlocks));
            }
            const int blockCount = (int)newBlocks.size();
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                m_blocks.swap(newBlocks);
            }
            m_lastScanMs.store(ms);
            m_lastScanBlocks.store(blockCount);
            m_scannedOnce.store(true);
            if (axStats) reportToUtility(snapshot(), r, cx, cz);
        }
        env->PopLocalFrame(nullptr);
        // Interruptible sleep: disabling X-Ray must not freeze the menu for
        // up to the full scan interval (old code slept in one big chunk).
        for (int slept = 0; slept < interval && m_running; slept += 50)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    env->DeleteGlobalRef(gRef);

    if (JavaVM* vm = JvmWrapper::getVM()) vm->DetachCurrentThread();
}
