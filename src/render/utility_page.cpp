#include "pch.h"
#include "render/utility_page.h"
#include "render/notifications.h"
#include "modules/module_manager.h"
#include "modules/xray.h"
#include "features/utility_system.h"
#include "sdk/minecraft.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

// ══════════════════════════════════════════════════════════════════════
//  Nützliches — X-Ray, Seedcracker, Erz-Prognose, Seed-Verwaltung
// ══════════════════════════════════════════════════════════════════════
using draxo::UtilitySystem;
namespace seed = draxo::seed;

#define U_ACCENT ImVec4(0.68f, 0.48f, 1.00f, 1.00f)
#define U_GREEN  ImVec4(0.38f, 0.90f, 0.48f, 1.00f)
#define U_RED    ImVec4(1.00f, 0.38f, 0.38f, 1.00f)
#define U_ORANGE ImVec4(1.00f, 0.62f, 0.18f, 1.00f)
#define U_DIM    ImVec4(0.66f, 0.64f, 0.76f, 1.00f)

namespace {

struct OreToggle {
    const char* key;
    const char* label;
    seed::OreId ore;
};

const OreToggle kOreToggles[] = {
    {"diamond",   "Diamond",        seed::OreId::Diamond},
    {"emerald",   "Emerald",        seed::OreId::Emerald},
    {"gold",      "Gold",           seed::OreId::Gold},
    {"iron",      "Iron",           seed::OreId::Iron},
    {"netherite", "Ancient Debris", seed::OreId::AncientDebris},
    {"redstone",  "Redstone",       seed::OreId::Redstone},
    {"lapis",     "Lapis",          seed::OreId::Lapis},
    {"copper",    "Copper",         seed::OreId::Copper},
    {"coal",      "Coal",           seed::OreId::Coal},
    {"quartz",    "Nether Quartz",  seed::OreId::Quartz},
    {"nethergold","Nether Gold",    seed::OreId::NetherGold},
};

struct UiState {
    int subtab = 0;
    char manualSeed[64] = {};
    char crackStart[32] = "0";
    int crackBits = 30;
    int crackThreads = 8;
    int crackTolerance = 2;
    bool requireAll = true;
    int minMatch = 1;
    int structureSel = 0;
    int netherKind = -1;
    int deleteIndex = -1;
    bool formOpen = false;
    int editIndex = -1;
    char formName[64] = {};
    char formServer[96] = {};
    char formSeed[48] = {};
    char formNotes[256] = {};
    int formWorldgen = 2;
    int formAnti = 0;
    int formDim = 0;
    char ioBuf[16384] = {};
    bool ioInit = false;
    std::string ioMessage;
    bool verified = false;
    seed::VerificationResult verify;
    int mapOre = 0;         // 0 = alle, sonst OreId+1
    int mapRadius = 8;
    bool calibrated = false;
    int calMatch = 0, calPred = 0, calActual = 0;
};

UiState g_ui;

ImVec2 scaled(float x, float y, float sf) { return ImVec2(x * sf, y * sf); }

bool accentButton(const char* label, const ImVec2& size) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.52f, 0.36f, 0.84f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.62f, 0.46f, 0.94f, 0.95f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.72f, 0.56f, 1.00f, 1.00f));
    const bool r = ImGui::Button(label, size);
    ImGui::PopStyleColor(3);
    return r;
}

void section(const char* title) {
    ImGui::Spacing();
    ImGui::TextColored(U_ACCENT, "%s", title);
    ImGui::Separator();
}

void hint(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, U_DIM);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextWrapped("%s", text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

const char* kindLabel(seed::ObservationKind k) {
    switch (k) {
        case seed::ObservationKind::SlimeChunk: return "Slime-Chunk";
        case seed::ObservationKind::NotSlimeChunk: return "Kein Slime";
        default: return "Struktur";
    }
}

const char* structureName(seed::StructureId id) {
    const seed::StructureType* t = seed::structureById(id);
    return t ? t->label : "Struktur";
}

std::string etaText(double seconds) {
    if (seconds <= 0.0 || seconds > 1e12) return "?";
    char buf[64];
    if (seconds < 60) std::snprintf(buf, sizeof(buf), "%.0fs", seconds);
    else if (seconds < 3600) std::snprintf(buf, sizeof(buf), "%.0fm %.0fs", seconds / 60, std::fmod(seconds, 60));
    else std::snprintf(buf, sizeof(buf), "%.1fh", seconds / 3600);
    return buf;
}

int antiXrayIndex(const std::string& v) {
    if (v == "none") return 1;
    if (v == "paper1") return 2;
    if (v == "paper2") return 3;
    if (v == "paper3") return 4;
    if (v == "orebfuscator") return 5;
    return 0;
}
const char* kAntiKeys[] = {"auto", "none", "paper1", "paper2", "paper3", "orebfuscator"};
const char* kAntiLabels[] = {"Auto", "Keine", "Paper Engine 1", "Paper Engine 2",
                             "Paper Engine 3", "Orebfuscator"};

int worldgenIndex(const std::string& key) {
    const auto& profiles = seed::oreProfiles();
    for (size_t i = 0; i < profiles.size(); ++i)
        if (key == profiles[i].key) return (int)i;
    return (int)profiles.size() - 1;
}
int dimIndex(const std::string& d) {
    if (d == "the_nether") return 1;
    if (d == "the_end") return 2;
    return 0;
}

void copyToBuf(char* buf, size_t size, const std::string& s) {
    std::snprintf(buf, size, "%s", s.c_str());
}

void seedHeader(UtilitySystem& util, float sf) {
    const auto w = util.world();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.06f, 0.18f, 0.45f));
    ImGui::BeginChild("##util_header", ImVec2(0, 52 * sf), true);
    ImGui::TextColored(U_ACCENT, "DRAXO  //  NÜTZLICHES");
    ImGui::SameLine();
    ImGui::TextColored(w.inWorld ? U_GREEN : U_DIM, w.inWorld ? "  * Welt verbunden" : "  * Keine Welt");
    ImGui::SameLine();
    ImGui::TextColored(U_DIM, "Server: %s", w.server.empty() ? "-" : w.server.c_str());
    ImGui::SameLine();
    ImGui::TextColored(U_DIM, "Dim: %s", w.dimension.empty() ? "-" : w.dimension.c_str());

    const bool hasSeed = util.hasSeed();
    ImGui::TextColored(hasSeed ? U_GREEN : U_ORANGE, "Seed: %s",
                       hasSeed ? seed::formatSeed(util.activeSeed()).c_str() : "nicht gesetzt");
    if (hasSeed) {
        ImGui::SameLine();
        ImGui::TextColored(U_DIM, "%s", seed::formatSeedHex(util.activeSeed()).c_str());
    }
    ImGui::SameLine();
    const std::string profile = util.activeProfileName();
    ImGui::TextColored(U_DIM, "Profil: %s", profile.empty() ? "-" : profile.c_str());
    ImGui::SameLine();
    ImGui::TextColored(U_DIM, "Gen: %s", util.activeWorldgen().c_str());
    ImGui::SameLine();
    ImGui::TextColored(U_DIM, "Beobachtungen: %d", (int)util.observations().size());
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// ══════════════════════════════════════════════════════════════════════
//  X-RAY
// ══════════════════════════════════════════════════════════════════════
Module* xrayModule() { return ModuleManager::getModule("X-Ray"); }

void renderXrayTab(float sf) {
    Module* xray = xrayModule();
    if (!xray) {
        ImGui::TextColored(U_RED, "X-Ray-Modul nicht geladen.");
        return;
    }
    UtilitySystem& util = UtilitySystem::instance();

    const bool enabled = xray->isEnabled();
    if (accentButton(enabled ? "X-RAY: AN" : "X-RAY: AUS", scaled(150, 26, sf))) {
        xray->setEnabled(!enabled);
        Notifications::push("X-Ray", !enabled ? "ON" : "OFF");
    }
    ImGui::SameLine();
    ImGui::TextColored(enabled ? U_GREEN : U_DIM,
                       enabled ? "Scanner läuft im Hintergrund" : "Scanner ist aus");

    section("Erz-Filter");
    const float bw = 118 * sf;
    int perRow = std::max(2, (int)(ImGui::GetContentRegionAvail().x / (bw + 8 * sf)));
    int col = 0;
    for (const auto& t : kOreToggles) {
        ImGui::PushID(t.key);
        bool& v = xray->getBoolSetting(t.key);
        if (ImGui::Checkbox(t.label, &v)) {
            ImGui::PopID();
            if (++col >= perRow) { col = 0; } else { ImGui::SameLine(); }
            continue;
        }
        ImGui::PopID();
        if (++col >= perRow) col = 0; else ImGui::SameLine();
    }
    ImGui::NewLine();
    {
        bool& spawner = xray->getBoolSetting("spawner");
        ImGui::Checkbox("Spawner", &spawner);
    }
    ImGui::SameLine();
    if (ImGui::Button("Alle", scaled(58, 20, sf))) {
        for (const auto& t : kOreToggles) xray->getBoolSetting(t.key) = true;
        xray->getBoolSetting("spawner") = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Wertvoll", scaled(72, 20, sf))) {
        for (const auto& t : kOreToggles) xray->getBoolSetting(t.key) = false;
        xray->getBoolSetting("diamond") = true;
        xray->getBoolSetting("emerald") = true;
        xray->getBoolSetting("gold") = true;
        xray->getBoolSetting("netherite") = true;
        xray->getBoolSetting("iron") = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Keine", scaled(62, 20, sf))) {
        for (const auto& t : kOreToggles) xray->getBoolSetting(t.key) = false;
        xray->getBoolSetting("spawner") = false;
    }

    section("Darstellung");
    float& radius = xray->floatSetting("radius");
    ImGui::SetNextItemWidth(230 * sf);
    ImGui::SliderFloat("##radius", &radius, 8.0f, 60.0f, "Scan-Radius: %.0f");
    ImGui::SameLine();
    float& thick = xray->floatSetting("thickness");
    ImGui::SetNextItemWidth(180 * sf);
    ImGui::SliderFloat("##thick", &thick, 0.5f, 5.0f, "Linien: %.1f");
    ImGui::SameLine();
    float& opacity = xray->floatSetting("opacity");
    ImGui::SetNextItemWidth(190 * sf);
    ImGui::SliderFloat("##opacity", &opacity, 0.15f, 1.0f, "Deckkraft: %.2f");

    bool& tracers = xray->getBoolSetting("tracers");
    bool& labels = xray->getBoolSetting("labels");
    bool& fade = xray->getBoolSetting("fade");
    bool& filter = xray->getBoolSetting("ax_filter");
    bool& axStats = xray->getBoolSetting("ax_stats");
    ImGui::Checkbox("Tracer", &tracers);
    ImGui::SameLine();
    ImGui::Checkbox("Labels", &labels);
    ImGui::SameLine();
    ImGui::Checkbox("Distanz-Fade", &fade);
    ImGui::SameLine();
    ImGui::Checkbox("Fake-Erz-Filter", &filter);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Blendet Erze aus, die an dieser Hoehe/in dieser Dimension nicht vorkommen koennen.");
    ImGui::SameLine();
    ImGui::Checkbox("Statistik melden", &axStats);

    ImGui::SetNextItemWidth(220 * sf);
    ImGui::SliderInt("##maxb", &xray->intSetting("max_blocks"), 500, 20000, "Max. Bloecke: %d");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(230 * sf);
    ImGui::SliderInt("##scanms", &xray->intSetting("scan_ms"), 400, 6000, "Scan-Intervall: %d ms");

    section("Anti-Xray / Server-Schutz");
    ImGui::SetNextItemWidth(250 * sf);
    {
        int& mode = xray->intSetting("ax_mode");
        const auto& info = xray->infoMap().at("ax_mode");
        const char* cur = (mode >= 0 && (size_t)mode < info.modeLabels.size())
            ? info.modeLabels[(size_t)mode] : "Auto";
        if (ImGui::BeginCombo("##axmode", cur)) {
            for (size_t i = 0; i < info.modeLabels.size(); ++i) {
                if (ImGui::Selectable(info.modeLabels[i], (int)i == mode)) {
                    mode = (int)i;
                    // Engine 2/3 generate fake ores, so the plausibility
                    // filter is useful there. Auto follows the profile.
                    if (mode == 3 || mode == 4) xray->getBoolSetting("ax_filter") = true;
                    if (mode == 0) {
                        const seed::SeedProfile* p = util.activeProfile();
                        xray->getBoolSetting("ax_filter") =
                            p && (p->antiXray == "paper2" || p->antiXray == "paper3" ||
                                  p->antiXray == "orebfuscator");
                    }
                }
            }
            ImGui::EndCombo();
        }
    }
    hint("Paper Anti-Xray verdeckt Erze serverseitig. DRAXO erkennt Fake-Erze und nutzt fuer ungeladene Chunks die Seed-Prognose.");

    const auto stats = util.scanStats();
    section("Scan-Status");
    if (!stats.valid) {
        ImGui::TextColored(U_DIM, "Noch kein Scan abgeschlossen.");
    } else {
        ImGui::Text("Erze: %d   Chunks: %d   Scan: %lld ms",
                    stats.blocks, stats.scannedChunks, (long long)stats.lastScanMs);
        ImVec4 col = stats.suspicion >= 0.6f ? U_RED : (stats.suspicion >= 0.25f ? U_ORANGE : U_GREEN);
        ImGui::TextColored(col, "%s", stats.verdict.c_str());
        ImGui::SetNextItemWidth(300 * sf);
        ImGui::ProgressBar((float)stats.suspicion, ImVec2(300 * sf, 18 * sf),
                           "Anti-Xray-Verdacht");
    }

    section("Seed-Overlay (Prognose)");
    bool overlay = util.overlayEnabled();
    if (ImGui::Checkbox("Prognostizierte Erze in der Welt", &overlay)) {
        util.setOverlayEnabled(overlay);
        if (overlay) xray->setEnabled(true);
    }
    ImGui::SameLine();
    bool structs = util.structuresOverlayEnabled();
    if (ImGui::Checkbox("Strukturen in der Welt", &structs)) {
        util.setStructuresOverlayEnabled(structs);
        if (structs) xray->setEnabled(true);
    }
    ImGui::SetNextItemWidth(230 * sf);
    int rad = util.overlayRadius();
    if (ImGui::SliderInt("##ovrad", &rad, 1, 5, "Overlay-Radius: %d Chunks"))
        util.setOverlayRadius(rad);
    if (!util.hasSeed())
        ImGui::TextColored(U_ORANGE, "Kein Seed aktiv - Overlay bleibt leer (Seedcracker-Tab).");
}

// ══════════════════════════════════════════════════════════════════════
//  SEEDCRACKER
// ══════════════════════════════════════════════════════════════════════
void renderSeedcrackerTab(float sf) {
    UtilitySystem& util = UtilitySystem::instance();
    const auto w = util.world();
    const bool hasSeed = util.hasSeed();

    section("Seed-Quelle");
    if (ImGui::Button("Seed aus Client lesen", scaled(170, 24, sf))) {
        const long long s = CMinecraft::getWorldSeed();
        if (s != 0) {
            util.setSeed((int64_t)s, true);
            Notifications::push("Seeds", "Seed aus Client: " + seed::formatSeed((int64_t)s));
        } else {
            Notifications::push("Seeds", "Client liefert keinen Seed (Server verdeckt ihn)");
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("server.properties importieren", scaled(190, 24, sf))) {
        const std::string path = util.pickServerPropertiesFile();
        if (!path.empty()) {
            std::string msg;
            if (!util.importServerProperties(path, msg))
                Notifications::push("Seeds", msg);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("level.dat importieren", scaled(160, 24, sf))) {
        const std::string path = util.pickLevelDatFile();
        if (!path.empty()) {
            std::string msg;
            if (!util.importLevelDat(path, msg)) Notifications::push("Seeds", msg);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Aus Zwischenablage", scaled(160, 24, sf))) {
        const char* clip = ImGui::GetClipboardText();
        int64_t s = 0;
        if (clip && seed::parseSeed(clip, s)) {
            util.setSeed(s, true);
            Notifications::push("Seeds", "Seed eingefuegt: " + seed::formatSeed(s));
        } else {
            Notifications::push("Seeds", "Zwischenablage enthaelt keinen Seed");
        }
    }
    ImGui::SetNextItemWidth(300 * sf);
    ImGui::InputTextWithHint("##manualseed", "Seed (dezimal oder 0x...)",
                             g_ui.manualSeed, sizeof(g_ui.manualSeed));
    ImGui::SameLine();
    if (accentButton("Setzen", scaled(80, 22, sf))) {
        int64_t s = 0;
        if (seed::parseSeed(g_ui.manualSeed, s)) {
            util.setSeed(s, true);
            Notifications::push("Seeds", "Seed gesetzt: " + seed::formatSeed(s));
        } else {
            Notifications::push("Seeds", "Ungueltiger Seed");
        }
    }
    if (hasSeed) {
        ImGui::TextColored(U_GREEN, "Aktiv: %s  (%s)",
                           seed::formatSeed(util.activeSeed()).c_str(),
                           seed::formatSeedHex(util.activeSeed()).c_str());
    } else {
        ImGui::TextColored(U_ORANGE, "Kein Seed aktiv.");
    }
    hint("Auf fremden Servern liefert der Client den Seed nicht. Nutze dann server.properties "
         "deines eigenen Servers, einen bekannten Seed oder die Beobachtungs-Suche unten.");

    section("Beobachtungen sammeln");
    if (ImGui::Button("Slime-Chunk hier", scaled(140, 22, sf)))
        util.markCurrentChunk(true);
    ImGui::SameLine();
    if (ImGui::Button("Kein Slime hier", scaled(130, 22, sf)))
        util.markCurrentChunk(false);
    ImGui::SameLine();
    bool autoSlime = util.autoSlimeObserve();
    if (ImGui::Checkbox("Auto (Slime-Sichtung)", &autoSlime))
        util.setAutoSlimeObserve(autoSlime);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Erkennt Slimes in der Naehe und traegt ihren Chunk nach 2 Sichtungen ein.");

    // Strukturen
    static std::vector<const seed::StructureType*> crackable;
    if (crackable.empty()) {
        for (const auto& t : seed::structureTypes())
            if (t.crackable) crackable.push_back(&t);
    }
    if (g_ui.structureSel >= (int)crackable.size()) g_ui.structureSel = 0;
    ImGui::SetNextItemWidth(220 * sf);
    if (ImGui::BeginCombo("##struct", crackable.empty() ? "-" : crackable[g_ui.structureSel]->label)) {
        for (size_t i = 0; i < crackable.size(); ++i)
            if (ImGui::Selectable(crackable[i]->label, (int)i == g_ui.structureSel))
                g_ui.structureSel = (int)i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (!crackable.empty() && crackable[g_ui.structureSel]->netherComplex) {
        ImGui::SetNextItemWidth(140 * sf);
        const char* kinds[] = {"Egal", "Fortress", "Bastion"};
        int kindSel = g_ui.netherKind < 0 ? 0 : g_ui.netherKind + 1;
        if (ImGui::Combo("##kind", &kindSel, kinds, 3)) g_ui.netherKind = kindSel - 1;
        ImGui::SameLine();
    }
    if (accentButton("Struktur-Chunk markieren", scaled(210, 22, sf)) && !crackable.empty()) {
        const auto& st = *crackable[g_ui.structureSel];
        seed::Dimension dim = seed::Dimension::Overworld;
        if (w.dimension == "the_nether") dim = seed::Dimension::Nether;
        if (w.dimension == "the_end") dim = seed::Dimension::End;
        if (!w.inWorld) {
            Notifications::push("Seeds", "Keine Welt geladen");
        } else if (st.dimension != dim) {
            Notifications::push("Seeds", "Diese Struktur gibt es in dieser Dimension nicht");
        } else {
        seed::Observation o;
        o.kind = seed::ObservationKind::Structure;
        o.chunkX = (int)std::floor(w.x / 16.0);
        o.chunkZ = (int)std::floor(w.z / 16.0);
        o.structure = crackable[g_ui.structureSel]->id;
        o.expectedKind = st.netherComplex ? g_ui.netherKind : -1;
        o.dimension = dim;
        o.source = "manual";
        util.addObservation(o);
        Notifications::push("Seeds", "Struktur-Beobachtung hinzugefuegt");
        }
    }

    hint("Struktur-Beobachtungen werden mit der 1.18+ Platzierung geprueft. "
         "Auf 1.12/1.16-Servern nur Slime-Chunks als Beobachtung nutzen.");
    if (util.observationsSaveFailed())
        ImGui::TextColored(U_RED, "Beobachtungen konnten nicht gespeichert werden.");

    auto obs = util.observations();
    ImGui::Spacing();
    if (obs.empty()) {
        ImGui::TextColored(U_DIM, "Noch keine Beobachtungen. Slime-Chunks oder Strukturen markieren.");
    } else {
        ImGui::BeginChild("##obslist", ImVec2(0, 132 * sf), true);
        if (ImGui::BeginTable("##obstable", 5,
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                              ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Typ");
            ImGui::TableSetupColumn("Chunk");
            ImGui::TableSetupColumn("Dimension");
            ImGui::TableSetupColumn("Quelle");
            ImGui::TableSetupColumn("");
            ImGui::TableHeadersRow();
            for (int i = 0; i < (int)obs.size(); ++i) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(obs[i].kind == seed::ObservationKind::Structure
                                           ? structureName(obs[i].structure)
                                           : kindLabel(obs[i].kind));
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("[%d, %d]", obs[i].chunkX, obs[i].chunkZ);
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(seed::dimensionKey(obs[i].dimension));
                ImGui::TableSetColumnIndex(3);
                ImGui::TextUnformatted(obs[i].source.c_str());
                ImGui::TableSetColumnIndex(4);
                ImGui::PushID(i);
                if (ImGui::SmallButton("X")) util.removeObservation((size_t)i);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
        if (ImGui::Button("Alle loeschen", scaled(110, 22, sf))) util.clearObservations();
    }

    section("Suchlauf");
    ImGui::SetNextItemWidth(220 * sf);
    ImGui::InputTextWithHint("##startseed", "Start-Seed (0)", g_ui.crackStart,
                             sizeof(g_ui.crackStart));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(250 * sf);
    ImGui::SliderInt("##bits", &g_ui.crackBits, 20, 48, "Suchraum: 2^%d Seeds");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160 * sf);
    int hw = (int)std::thread::hardware_concurrency();
    if (hw <= 0) hw = 8;
    if (g_ui.crackThreads > hw) g_ui.crackThreads = hw;
    ImGui::SliderInt("##threads", &g_ui.crackThreads, 1, std::max(1, hw), "Threads: %d");
    ImGui::SetNextItemWidth(230 * sf);
    ImGui::SliderInt("##tol", &g_ui.crackTolerance, 0, 6, "Struktur-Toleranz: %d Chunks");
    ImGui::SameLine();
    ImGui::Checkbox("Alle muessen passen", &g_ui.requireAll);
    if (!g_ui.requireAll) {
        ImGui::SetNextItemWidth(220 * sf);
        ImGui::SliderInt("##minmatch", &g_ui.minMatch, 1,
                         std::max(1, (int)obs.size()), "Mindestens %d Treffer");
    }

    const auto prog = util.cracker().progress();
    if (prog.running) {
        if (ImGui::Button("Suche stoppen", scaled(130, 24, sf))) util.stopCrack();
    } else {
        if (accentButton("Suche starten", scaled(130, 24, sf))) {
            if (obs.empty()) {
                Notifications::push("Seeds", "Erst Beobachtungen sammeln");
            } else {
                seed::CrackConfig cfg;
                int64_t start = 0;
                if (!seed::parseSeed(g_ui.crackStart, start)) start = 0;
                cfg.startSeed = start;
                cfg.seedCount = (1ULL << g_ui.crackBits);
                cfg.threads = g_ui.crackThreads;
                cfg.maxResults = 64;
                cfg.tolerance = g_ui.crackTolerance;
                cfg.minMatch = g_ui.requireAll ? -1 : std::max(1, g_ui.minMatch);
                if (util.startCrack(cfg)) Notifications::push("Seeds", "Suche gestartet");
            }
        }
    }
    if (g_ui.crackBits >= 34) {
        ImGui::TextColored(U_ORANGE, "Achtung: 2^%d Seeds dauern selbst mit vielen Threads Stunden.",
                           g_ui.crackBits);
    }
    hint("Die Suche prueft jeden Seed des Bereichs gegen alle Beobachtungen. "
         "Mit 3-5 Slime-Chunks und 1-2 Strukturen bleiben fast nur echte Kandidaten uebrig. "
         "Ein vollstaendiger 48-Bit-Scan ist nicht praktikabel - nutze ein bekanntes Startintervall "
         "oder importiere den Seed deines eigenen Servers.");

    if (prog.running || prog.scanned > 0) {
        ImGui::Spacing();
        const float frac = prog.total > 0
            ? (float)((double)prog.scanned / (double)prog.total) : 0.0f;
        char overlay[96];
        std::snprintf(overlay, sizeof(overlay), "%.2f%%   %llu / %llu",
                      frac * 100.0f,
                      (unsigned long long)prog.scanned,
                      (unsigned long long)prog.total);
        ImGui::ProgressBar(frac, ImVec2(-1, 12 * sf), overlay);
        ImGui::TextColored(U_DIM, "%.0f Seeds/s   ETA: %s   Kandidaten: %d   Threads: %d",
                           prog.ratePerSecond, etaText(prog.etaSeconds).c_str(),
                           prog.results, prog.threads);
    }

    const auto results = util.cracker().results();
    if (!results.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(U_GREEN, "Kandidaten");
        if (ImGui::BeginTable("##results", 3,
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                              ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Seed");
            ImGui::TableSetupColumn("Hex");
            ImGui::TableSetupColumn("");
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < results.size(); ++i) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Text("%lld", (long long)results[i]);
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(seed::formatSeedHex(results[i]).c_str());
                ImGui::TableSetColumnIndex(2);
                ImGui::PushID((int)i);
                if (ImGui::SmallButton("Uebernehmen")) util.adoptResult(results[i]);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }

}

// ══════════════════════════════════════════════════════════════════════
//  ERZ-PROGNOSE + KARTE
// ══════════════════════════════════════════════════════════════════════
void renderOreTab(float sf) {
    UtilitySystem& util = UtilitySystem::instance();
    const auto w = util.world();
    const bool hasSeed = util.hasSeed();

    section("Worldgen-Profil");
    const auto& profiles = seed::oreProfiles();
    int pidx = worldgenIndex(util.activeWorldgen());
    ImGui::SetNextItemWidth(330 * sf);
    if (ImGui::BeginCombo("##gen", profiles[pidx].label)) {
        for (size_t i = 0; i < profiles.size(); ++i)
            if (ImGui::Selectable(profiles[i].label, (int)i == pidx))
                util.setActiveWorldgen(profiles[i].key);
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextColored(U_DIM, "Dimension: %s", w.dimension.c_str());
    if (!hasSeed) {
        ImGui::TextColored(U_ORANGE, "Kein Seed aktiv - Prognose benoetigt einen Seed (Seedcracker-Tab).");
    }

    section("Erz-Auswahl & Overlay");
    uint32_t mask = util.oreMask();
    int col = 0;
    for (int i = 0; i < seed::kOreCount; ++i) {
        const bool bit = (mask & (1u << i)) != 0;
        bool v = bit;
        ImGui::PushID(i);
        if (ImGui::Checkbox(seed::oreLabel((seed::OreId)i), &v)) {
            if (v) mask |= (1u << i); else mask &= ~(1u << i);
            util.setOreMask(mask);
        }
        ImGui::PopID();
        if (++col >= 6) { col = 0; } else ImGui::SameLine();
    }
    ImGui::NewLine();
    bool overlay = util.overlayEnabled();
    if (ImGui::Checkbox("Erze in der Welt", &overlay)) {
        util.setOverlayEnabled(overlay);
        if (overlay) if (Module* x = xrayModule()) x->setEnabled(true);
    }
    ImGui::SameLine();
    bool structs = util.structuresOverlayEnabled();
    if (ImGui::Checkbox("Strukturen in der Welt", &structs)) {
        util.setStructuresOverlayEnabled(structs);
        if (structs) if (Module* x = xrayModule()) x->setEnabled(true);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220 * sf);
    int orad = util.overlayRadius();
    if (ImGui::SliderInt("##orad", &orad, 1, 5, "Radius: %d Chunks")) util.setOverlayRadius(orad);

    const int pcx = util.playerChunkX();
    const int pcz = util.playerChunkZ();
    const int mapOre = g_ui.mapOre;

    section("Aktueller Chunk");
    ImGui::Text("Chunk [%d, %d]   Block (%d, %d, %d)", pcx, pcz,
                (int)w.x, (int)w.y, (int)w.z);
    const auto pred = hasSeed ? util.predictedChunk(pcx, pcz) : nullptr;
    int predCount[seed::kOreCount] = {};
    if (pred) for (const auto& p : *pred) predCount[(int)p.ore]++;
    if (ImGui::BeginTable("##chunkores", 4,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                          ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Erz");
        ImGui::TableSetupColumn("Prognose");
        ImGui::TableSetupColumn("X-Ray");
        ImGui::TableSetupColumn("Differenz");
        ImGui::TableHeadersRow();
        for (int i = 0; i < seed::kOreCount; ++i) {
            const int actual = util.actualOreCount(pcx, pcz, (seed::OreId)i);
            if (predCount[i] == 0 && actual == 0) continue;
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(seed::oreLabel((seed::OreId)i));
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("%d", predCount[i]);
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%d", actual);
            ImGui::TableSetColumnIndex(3);
            const int diff = predCount[i] - actual;
            ImGui::TextColored(diff == 0 ? U_GREEN : U_DIM, "%+d", diff);
        }
        ImGui::EndTable();
    }

    if (pred && ImGui::Button("Modell kalibrieren (aktueller Chunk)", scaled(250, 22, sf))) {
        Module* x = xrayModule();
        std::unordered_set<uint64_t> actual;
        if (x) {
            XRay* xr = static_cast<XRay*>(x);
            for (const auto& b : xr->snapshot()) {
                if (b.x >> 4 == pcx && b.z >> 4 == pcz) {
                    uint64_t k = ((uint64_t)(uint32_t)b.x << 40) ^
                                 ((uint64_t)(uint32_t)b.z << 20) ^
                                 (uint32_t)(b.y + 128);
                    actual.insert(k);
                }
            }
        }
        int match = 0;
        for (const auto& p : *pred) {
            uint64_t k = ((uint64_t)(uint32_t)p.x << 40) ^
                         ((uint64_t)(uint32_t)p.z << 20) ^
                         (uint32_t)(p.y + 128);
            if (actual.count(k)) ++match;
        }
        g_ui.calibrated = true;
        g_ui.calMatch = match;
        g_ui.calPred = (int)pred->size();
        g_ui.calActual = (int)actual.size();
    }
    if (g_ui.calibrated) {
        ImGui::SameLine();
        ImGui::TextColored(U_DIM, "Treffer: %d / %d Prognose-Bloecke (%d echte im Chunk)",
                           g_ui.calMatch, g_ui.calPred, g_ui.calActual);
    }
    hint("Die Prognose ist ein deterministisches Weltgen-Modell pro Chunk. Sie ist besonders "
         "nuetzlich fuer ungeladene Chunks und fuer Server mit Paper Anti-Xray, die echte Erze "
         "verbergen. Die Trefferquote haengt vom Worldgen-Profil ab.");

    section("Erz-Karte");
    if (ImGui::BeginCombo("##mapore", mapOre == 0 ? "Alle Erze" : seed::oreLabel((seed::OreId)(mapOre - 1)))) {
        if (ImGui::Selectable("Alle Erze", mapOre == 0)) g_ui.mapOre = 0;
        for (int i = 0; i < seed::kOreCount; ++i)
            if (ImGui::Selectable(seed::oreLabel((seed::OreId)i), mapOre == i + 1))
                g_ui.mapOre = i + 1;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(200 * sf);
    ImGui::SliderInt("##maprad", &g_ui.mapRadius, 4, 14, "Karte: +/- %d Chunks");
    ImGui::NewLine();
    ImGui::TextColored(U_DIM, "Violett = Prognose, Gruen = echte Erze (X-Ray)");

    const float mapSize = std::min(ImGui::GetContentRegionAvail().x, 430 * sf);
    const int cells = g_ui.mapRadius * 2 + 1;
    const float cell = mapSize / (float)cells;
    const ImVec2 mapPos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##oremap", ImVec2(mapSize, mapSize));
    const bool mapHovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(mapPos, ImVec2(mapPos.x + mapSize, mapPos.y + mapSize),
                      IM_COL32(8, 5, 18, 230), 6.0f);
    dl->PushClipRect(mapPos, ImVec2(mapPos.x + mapSize, mapPos.y + mapSize), true);

    int maxVal = 1;
    std::vector<int> values((size_t)(cells * cells), 0);
    std::vector<int> actuals((size_t)(cells * cells), 0);
    for (int dz = -g_ui.mapRadius; dz <= g_ui.mapRadius; ++dz) {
        for (int dx = -g_ui.mapRadius; dx <= g_ui.mapRadius; ++dx) {
            const int cx = pcx + dx, cz = pcz + dz;
            int v = 0;
            if (hasSeed) {
                // Same clipped block list as the overlay, so map, table and
                // world boxes always report the same prediction.
                const auto blocks = util.predictedChunk(cx, cz);
                if (blocks) {
                    for (const auto& b : *blocks) {
                        if (mapOre == 0) {
                            if (mask & (1u << (int)b.ore)) ++v;
                        } else if ((int)b.ore == mapOre - 1 && (mask & (1u << (mapOre - 1)))) {
                            ++v;
                        }
                    }
                }
            }
            const int a = util.actualChunkTotal(cx, cz);
            const size_t idx = (size_t)((dz + g_ui.mapRadius) * cells + (dx + g_ui.mapRadius));
            values[idx] = v;
            actuals[idx] = a;
            maxVal = std::max(maxVal, v);
        }
    }

    for (int dz = -g_ui.mapRadius; dz <= g_ui.mapRadius; ++dz) {
        for (int dx = -g_ui.mapRadius; dx <= g_ui.mapRadius; ++dx) {
            const size_t idx = (size_t)((dz + g_ui.mapRadius) * cells + (dx + g_ui.mapRadius));
            const float v = (float)values[idx] / (float)maxVal;
            const ImVec2 p0(mapPos.x + (dx + g_ui.mapRadius) * cell,
                            mapPos.y + (dz + g_ui.mapRadius) * cell);
            const ImVec2 p1(p0.x + cell - 1, p0.y + cell - 1);
            const int r = (int)(32 + v * 120);
            const int g = (int)(18 + v * 60);
            const int b = (int)(60 + v * 175);
            dl->AddRectFilled(p0, p1, IM_COL32(r, g, b, 210), 2.0f);
            if (actuals[idx] > 0) {
                dl->AddRect(p0, p1, IM_COL32(80, 240, 130, 220), 2.0f, 0, 1.2f);
                dl->AddCircleFilled(ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f),
                                    std::max(1.2f, cell * 0.09f),
                                    IM_COL32(90, 255, 140, 230));
            }
            if (dx == 0 && dz == 0)
                dl->AddRect(p0, p1, IM_COL32(255, 230, 120, 255), 2.0f, 0, 2.0f);
        }
    }
    dl->AddCircleFilled(ImVec2(mapPos.x + (g_ui.mapRadius + 0.5f) * cell,
                               mapPos.y + (g_ui.mapRadius + 0.5f) * cell),
                        std::max(2.0f, cell * 0.14f), IM_COL32(255, 255, 255, 255));
    dl->PopClipRect();

    if (mapHovered) {
        const ImVec2 mp = ImGui::GetMousePos();
        const int hx = (int)((mp.x - mapPos.x) / cell) - g_ui.mapRadius;
        const int hz = (int)((mp.y - mapPos.y) / cell) - g_ui.mapRadius;
        if (hx >= -g_ui.mapRadius && hx <= g_ui.mapRadius &&
            hz >= -g_ui.mapRadius && hz <= g_ui.mapRadius) {
            const int cx = pcx + hx, cz = pcz + hz;
            const size_t idx = (size_t)((hz + g_ui.mapRadius) * cells + (hx + g_ui.mapRadius));
            ImGui::BeginTooltip();
            ImGui::TextColored(U_ACCENT, "Chunk [%d, %d]", cx, cz);
            ImGui::Text("Prognose: %d Bloecke", values[idx]);
            ImGui::Text("X-Ray: %d Bloecke", actuals[idx]);
            if (hasSeed) {
                const auto blocks = util.predictedChunk(cx, cz);
                int best = -1, bestV = 0;
                if (blocks) {
                    int counts[seed::kOreCount] = {};
                    for (const auto& b : *blocks) counts[(int)b.ore]++;
                    for (int i = 0; i < seed::kOreCount; ++i) {
                        if (counts[i] > bestV) { bestV = counts[i]; best = i; }
                    }
                }
                if (best >= 0)
                    ImGui::TextColored(U_DIM, "Haeufigstes Erz: %s (%d)",
                                       seed::oreLabel((seed::OreId)best), bestV);
            }
            ImGui::EndTooltip();
        }
    }

    section("Strukturen in der Naehe");
    if (!hasSeed) {
        ImGui::TextColored(U_DIM, "Kein Seed aktiv.");
    } else if (ImGui::BeginTable("##structs", 4,
                                 ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                                 ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Struktur");
        ImGui::TableSetupColumn("Chunk");
        ImGui::TableSetupColumn("Distanz");
        ImGui::TableSetupColumn("Typ");
        ImGui::TableHeadersRow();
        auto preds = seed::predictStructures(util.activeSeed(), pcx, pcz, 8,
                                             util.currentDimension());
        int shown = 0;
        for (const auto& p : preds) {
            if (shown++ >= 14) break;
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(structureName(p.id));
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("[%d, %d]", p.chunkX, p.chunkZ);
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%d Chunks", p.distance);
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(p.kind == 0 ? "Fortress" : (p.kind == 1 ? "Bastion" : "-"));
        }
        ImGui::EndTable();
    }
}

// ══════════════════════════════════════════════════════════════════════
//  SEED-VERWALTUNG
// ══════════════════════════════════════════════════════════════════════
void openForm(UtilitySystem& util, int index) {
    g_ui.formOpen = true;
    g_ui.editIndex = index;
    if (index >= 0 && (size_t)index < util.store().profiles().size()) {
        const auto& p = util.store().profiles()[(size_t)index];
        copyToBuf(g_ui.formName, sizeof(g_ui.formName), p.name);
        copyToBuf(g_ui.formServer, sizeof(g_ui.formServer), p.server);
        copyToBuf(g_ui.formSeed, sizeof(g_ui.formSeed), p.hasSeed ? seed::formatSeed(p.seed) : "");
        copyToBuf(g_ui.formNotes, sizeof(g_ui.formNotes), p.notes);
        g_ui.formWorldgen = worldgenIndex(p.worldgen);
        g_ui.formAnti = antiXrayIndex(p.antiXray);
        g_ui.formDim = dimIndex(p.dimension);
    } else {
        g_ui.formName[0] = 0;
        copyToBuf(g_ui.formServer, sizeof(g_ui.formServer), util.currentServer());
        g_ui.formSeed[0] = 0;
        g_ui.formNotes[0] = 0;
        g_ui.formWorldgen = worldgenIndex(util.activeWorldgen());
        g_ui.formAnti = 0;
        g_ui.formDim = 0;
    }
}

void renderSeedsTab(float sf) {
    UtilitySystem& util = UtilitySystem::instance();
    auto& profiles = util.store().profiles();
    const auto w = util.world();

    if (accentButton("Neues Profil", scaled(120, 24, sf))) openForm(util, -1);
    ImGui::SameLine();
    if (ImGui::Button("An Server binden", scaled(150, 24, sf))) util.bindActiveToServer();
    ImGui::SameLine();
    if (ImGui::Button("server.properties", scaled(140, 24, sf))) {
        const std::string path = util.pickServerPropertiesFile();
        if (!path.empty()) {
            std::string msg;
            if (!util.importServerProperties(path, msg)) Notifications::push("Seeds", msg);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("level.dat", scaled(100, 24, sf))) {
        const std::string path = util.pickLevelDatFile();
        if (!path.empty()) {
            std::string msg;
            if (!util.importLevelDat(path, msg)) Notifications::push("Seeds", msg);
        }
    }
    ImGui::SameLine();
    ImGui::TextColored(U_DIM, "%d Profile   Server: %s", (int)profiles.size(),
                       w.server.empty() ? "-" : w.server.c_str());

    if (ImGui::BeginTable("##seedtable", 6,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                          ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Server");
        ImGui::TableSetupColumn("Seed");
        ImGui::TableSetupColumn("Worldgen");
        ImGui::TableSetupColumn("Schutz");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (int i = 0; i < (int)profiles.size(); ++i) {
            auto& p = profiles[(size_t)i];
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (i == util.activeIndex())
                ImGui::TextColored(U_GREEN, "%s", p.name.c_str());
            else
                ImGui::TextUnformatted(p.name.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(p.server.empty() ? "-" : p.server.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(p.hasSeed ? seed::formatSeed(p.seed).c_str() : "?");
            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(p.worldgen.c_str());
            ImGui::TableSetColumnIndex(4);
            ImGui::TextUnformatted(p.antiXray.c_str());
            ImGui::TableSetColumnIndex(5);
            ImGui::PushID(i);
            if (ImGui::SmallButton("Aktiv")) {
                util.setActiveIndex(i);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Edit")) openForm(util, i);
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) g_ui.deleteIndex = i;
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (g_ui.deleteIndex >= 0 && (size_t)g_ui.deleteIndex < profiles.size()) {
        ImGui::TextColored(U_RED, "Profil \"%s\" loeschen?",
                           profiles[(size_t)g_ui.deleteIndex].name.c_str());
        ImGui::SameLine();
        if (accentButton("Ja", scaled(50, 20, sf))) {
            const int removed = g_ui.deleteIndex;
            const int activeBefore = util.activeIndex();
            util.store().remove((size_t)removed);
            util.store().save();
            if (activeBefore == removed)
                util.setActiveIndex(std::min(removed, (int)profiles.size() - 1));
            else if (activeBefore > removed)
                util.setActiveIndex(activeBefore - 1);
            g_ui.deleteIndex = -1;
        }
        ImGui::SameLine();
        if (ImGui::Button("Abbrechen", scaled(90, 20, sf))) g_ui.deleteIndex = -1;
    }

    if (g_ui.formOpen) {
        section(g_ui.editIndex >= 0 ? "Profil bearbeiten" : "Neues Profil");
        ImGui::SetNextItemWidth(250 * sf);
        ImGui::InputTextWithHint("##name", "Name", g_ui.formName, sizeof(g_ui.formName));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(280 * sf);
        ImGui::InputTextWithHint("##server", "Server (IP/Host)", g_ui.formServer,
                                 sizeof(g_ui.formServer));
        ImGui::SetNextItemWidth(250 * sf);
        ImGui::InputTextWithHint("##seed", "Seed", g_ui.formSeed, sizeof(g_ui.formSeed));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(300 * sf);
        if (ImGui::BeginCombo("##formgen", seed::oreProfiles()[(size_t)g_ui.formWorldgen].label)) {
            for (size_t i = 0; i < seed::oreProfiles().size(); ++i)
                if (ImGui::Selectable(seed::oreProfiles()[i].label, (int)i == g_ui.formWorldgen))
                    g_ui.formWorldgen = (int)i;
            ImGui::EndCombo();
        }
        ImGui::SetNextItemWidth(230 * sf);
        if (ImGui::BeginCombo("##formanti", kAntiLabels[g_ui.formAnti])) {
            for (int i = 0; i < 6; ++i)
                if (ImGui::Selectable(kAntiLabels[i], i == g_ui.formAnti)) g_ui.formAnti = i;
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(200 * sf);
        const char* dims[] = {"Overworld", "Nether", "End"};
        ImGui::Combo("##formdim", &g_ui.formDim, dims, 3);
        ImGui::InputTextMultiline("##notes", g_ui.formNotes, sizeof(g_ui.formNotes),
                                  ImVec2(-1, 54 * sf));
        if (accentButton("Speichern", scaled(110, 24, sf))) {
            seed::SeedProfile p;
            p.name = g_ui.formName[0] ? g_ui.formName : g_ui.formServer;
            p.server = g_ui.formServer;
            p.hasSeed = seed::parseSeed(g_ui.formSeed, p.seed);
            p.worldgen = seed::oreProfiles()[(size_t)g_ui.formWorldgen].key;
            p.antiXray = kAntiKeys[g_ui.formAnti];
            p.dimension = g_ui.formDim == 1 ? "the_nether" : (g_ui.formDim == 2 ? "the_end" : "overworld");
            p.notes = g_ui.formNotes;
            if (p.name.empty()) p.name = "Profil";
            int idx = g_ui.editIndex;
            if (idx >= 0) util.store().update((size_t)idx, p);
            else idx = util.store().add(p);
            const bool saved = util.store().save();
            util.setActiveIndex(idx);
            g_ui.formOpen = false;
            Notifications::push("Seeds", saved ? "Profil gespeichert"
                                               : "Profil gespeichert, Datei konnte nicht geschrieben werden");
        }
        ImGui::SameLine();
        if (ImGui::Button("Abbrechen", scaled(100, 24, sf))) g_ui.formOpen = false;
    }

    section("Import / Export");
    if (!g_ui.ioInit) {
        copyToBuf(g_ui.ioBuf, sizeof(g_ui.ioBuf), util.store().exportText());
        g_ui.ioInit = true;
    }
    ImGui::InputTextMultiline("##io", g_ui.ioBuf, sizeof(g_ui.ioBuf), ImVec2(-1, 110 * sf));
    if (ImGui::Button("Export anzeigen", scaled(130, 22, sf))) {
        copyToBuf(g_ui.ioBuf, sizeof(g_ui.ioBuf), util.store().exportText());
    }
    ImGui::SameLine();
    if (ImGui::Button("In Zwischenablage", scaled(150, 22, sf))) {
        ImGui::SetClipboardText(g_ui.ioBuf);
        Notifications::push("Seeds", "Export kopiert");
    }
    ImGui::SameLine();
    if (accentButton("Importieren", scaled(110, 22, sf))) {
        const int n = util.store().importText(g_ui.ioBuf, true);
        if (n > 0) {
            util.store().save();
            util.setActiveIndex(0);
            g_ui.ioMessage = std::to_string(n) + " Profile importiert.";
        } else {
            g_ui.ioMessage = "Kein gueltiges Profil gefunden.";
        }
    }
    if (!g_ui.ioMessage.empty())
        ImGui::TextColored(U_DIM, "%s", g_ui.ioMessage.c_str());
}

// ══════════════════════════════════════════════════════════════════════
//  ANALYSE
// ══════════════════════════════════════════════════════════════════════
void renderAnalysisTab(float sf) {
    UtilitySystem& util = UtilitySystem::instance();
    const auto w = util.world();
    const auto stats = util.scanStats();

    section("Anti-Xray-Analyse");
    if (!stats.valid) {
        ImGui::TextColored(U_DIM, "Noch keine Scan-Daten. X-Ray aktivieren und kurz warten.");
    } else {
        ImVec4 col = stats.suspicion >= 0.6f ? U_RED : (stats.suspicion >= 0.25f ? U_ORANGE : U_GREEN);
        ImGui::TextColored(col, "%s", stats.verdict.c_str());
        ImGui::SetNextItemWidth(360 * sf);
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Verdacht: %.0f%%", stats.suspicion * 100.0);
        ImGui::ProgressBar((float)stats.suspicion, ImVec2(360 * sf, 18 * sf), buf);
        ImGui::Text("Erzbloecke: %d   unplausibel: %d   Chunks: %d   Scan: %lld ms",
                    stats.blocks, stats.implausible, stats.scannedChunks,
                    (long long)stats.lastScanMs);
        if (ImGui::BeginTable("##orestats", 3,
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders |
                              ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Erz");
            ImGui::TableSetupColumn("Gefunden");
            ImGui::TableSetupColumn("Prognose (Chunk)");
            ImGui::TableHeadersRow();
            const int pcx = util.playerChunkX(), pcz = util.playerChunkZ();
            int predCount[seed::kOreCount] = {};
            if (util.hasSeed()) {
                if (const auto pred = util.predictedChunk(pcx, pcz))
                    for (const auto& b : *pred) predCount[(int)b.ore]++;
            }
            for (int i = 0; i < seed::kOreCount; ++i) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(seed::oreLabel((seed::OreId)i));
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%d", stats.perOre[(size_t)i]);
                ImGui::TableSetColumnIndex(2);
                ImGui::Text("%d", predCount[i]);
            }
            ImGui::EndTable();
        }
    }
    hint("Paper Anti-Xray Engine 1 ersetzt versteckte Erze durch Stein, Engine 2/3 durch Fake-Erze. "
         "Der Fake-Erz-Filter blendet unplausible Hoehen aus; die Seed-Prognose zeigt echte Erze "
         "auch dort, wo der Server sie verbirgt. Server-Regeln beachten - nur auf eigenen Servern nutzen.");

    section("Seed-Pruefung");
    const bool hasSeed = util.hasSeed();
    if (!hasSeed) {
        ImGui::TextColored(U_ORANGE, "Kein Seed aktiv.");
    } else {
        if (accentButton("Gegen Beobachtungen pruefen", scaled(230, 24, sf))) {
            g_ui.verify = seed::verifySeed(util.activeSeed(), util.observations(), 2);
            g_ui.verified = true;
        }
        ImGui::SameLine();
        ImGui::TextColored(U_DIM, "%d Beobachtungen", (int)util.observations().size());
        if (g_ui.verified) {
            ImGui::TextColored(g_ui.verify.accepted ? U_GREEN : U_RED,
                               "%d / %d passen", g_ui.verify.matched, g_ui.verify.total);
            auto obs = util.observations();
            for (size_t i = 0; i < obs.size(); ++i) {
                auto single = seed::verifySeed(util.activeSeed(), {obs[i]}, 2);
                if (!single.accepted) {
                    ImGui::TextColored(U_RED, "  - %s [%d, %d] (%s) passt nicht",
                                       obs[i].kind == seed::ObservationKind::Structure
                                           ? structureName(obs[i].structure)
                                           : kindLabel(obs[i].kind),
                                       obs[i].chunkX, obs[i].chunkZ, obs[i].source.c_str());
                }
            }
        }
    }

    section("Seed-Profil & Schutz");
    seed::SeedProfile* p = util.activeProfile();
    if (!p) {
        ImGui::TextColored(U_DIM, "Kein Profil aktiv (Seed-Verwaltung).");
    } else {
        ImGui::Text("Profil: %s   Server: %s", p->name.c_str(),
                    p->server.empty() ? "-" : p->server.c_str());
        int ax = antiXrayIndex(p->antiXray);
        ImGui::SetNextItemWidth(230 * sf);
        if (ImGui::BeginCombo("##anx", kAntiLabels[ax])) {
            for (int i = 0; i < 6; ++i) {
                if (ImGui::Selectable(kAntiLabels[i], i == ax)) {
                    p->antiXray = kAntiKeys[i];
                    util.store().save();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::TextColored(U_DIM, "Wird fuer Hinweise und den Fake-Erz-Filter verwendet.");
    }

    section("Weltinfo");
    ImGui::Text("Server: %s   Dimension: %s", w.server.empty() ? "-" : w.server.c_str(),
                w.dimension.c_str());
    ImGui::Text("Position: %.1f / %.1f / %.1f   Chunk: [%d, %d]",
                w.x, w.y, w.z, util.playerChunkX(), util.playerChunkZ());
    ImGui::Text("Worldgen: %s   Seed: %s", util.activeWorldgen().c_str(),
                hasSeed ? seed::formatSeedHex(util.activeSeed()).c_str() : "-");
    hint("Seed-Verwaltung, automatische Server-Bindung und der Slime-Observer laufen im "
         "Hintergrund. Alle Daten bleiben lokal in draxo_seeds.txt neben der DLL.");
}

} // namespace

// ══════════════════════════════════════════════════════════════════════
//  Page
// ══════════════════════════════════════════════════════════════════════
void UtilityPage::render(float sf) {
    UtilitySystem& util = UtilitySystem::instance();
    util.syncWithServer();

    seedHeader(util, sf);

    const char* tabs[] = {"X-RAY", "SEEDCRACKER", "ERZ-PROGNOSE", "SEEDS", "ANALYSE"};
    const float tw = std::min(120.0f * sf, (ImGui::GetContentRegionAvail().x - 4 * 6 * sf) / 5.0f);
    for (int i = 0; i < 5; ++i) {
        ImGui::PushID(i);
        const bool active = g_ui.subtab == i;
        if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.52f, 0.36f, 0.84f, 0.85f));
        if (ImGui::Button(tabs[i], ImVec2(tw, 26 * sf))) g_ui.subtab = i;
        if (active) ImGui::PopStyleColor();
        ImGui::PopID();
        if (i < 4) ImGui::SameLine();
    }
    ImGui::NewLine();

    ImGui::PushID(g_ui.subtab);
    switch (g_ui.subtab) {
        case 0: renderXrayTab(sf); break;
        case 1: renderSeedcrackerTab(sf); break;
        case 2: renderOreTab(sf); break;
        case 3: renderSeedsTab(sf); break;
        default: renderAnalysisTab(sf); break;
    }
    ImGui::PopID();
}
