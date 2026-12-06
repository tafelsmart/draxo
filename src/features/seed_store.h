#pragma once
// ══════════════════════════════════════════════════════════════════════
//  DRAXO — Seed-Verwaltung
//
//  Persistente Liste von Seeds pro Server. Das Format ist bewusst ein
//  lesbarer Text (Pipe-getrennt), damit Profile leicht gesichert,
//  geteilt und von Hand bearbeitet werden können.
//
//  Keine Windows-/ImGui-Abhängigkeit — vollständig testbar.
// ══════════════════════════════════════════════════════════════════════

#include <cstdint>
#include <string>
#include <vector>

namespace draxo::seed {

struct SeedProfile {
    std::string name;
    std::string server;                 // IP/Host oder "singleplayer"
    int64_t seed = 0;
    bool hasSeed = false;
    std::string worldgen = "1.21";      // key aus oreProfiles()
    std::string antiXray = "auto";      // auto | none | paper1 | paper2 | paper3 | orebfuscator
    std::string dimension = "overworld";// overworld | the_nether | the_end
    std::string notes;
};

class SeedStore {
public:
    explicit SeedStore(std::string path);

    void load();
    bool save() const;

    const std::string& path() const { return m_path; }
    const std::string& lastError() const { return m_error; }

    std::vector<SeedProfile>& profiles() { return m_profiles; }
    const std::vector<SeedProfile>& profiles() const { return m_profiles; }

    int add(const SeedProfile& profile);
    bool update(size_t index, const SeedProfile& profile);
    bool remove(size_t index);

    // -1 when not found. Server matching ignores case and a leading "mc.".
    int findByServer(const std::string& server) const;
    int findByName(const std::string& name) const;

    std::string exportText() const;
    // merge=true updates profiles with the same name instead of replacing
    // the whole list. Returns the number of imported profiles, -1 on error.
    int importText(const std::string& text, bool merge = true);

    // Formats one profile as a text block (used by the UI copy button).
    static std::string profileLine(const SeedProfile& profile);

private:
    std::string m_path;
    std::string m_error;
    std::vector<SeedProfile> m_profiles;
};

} // namespace draxo::seed
