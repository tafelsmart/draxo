#include "features/seed_store.h"
#include "util/seed_engine.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace draxo::seed {

namespace {

const char* kHeader = "# DRAXO Seeds v1";
const char* kColumnHint =
    "# name|server|seed|worldgen|antixray|dimension|notes";

std::string escapeField(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (char c : in) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '|':  out += "\\p"; break;
            case '\n': out += "\\n"; break;
            case '\r': break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string unescapeField(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '\\' || i + 1 >= in.size()) { out.push_back(in[i]); continue; }
        const char n = in[++i];
        switch (n) {
            case 'p': out.push_back('|'); break;
            case 'n': out.push_back('\n'); break;
            case '\\': out.push_back('\\'); break;
            default: out.push_back(n); break;
        }
    }
    return out;
}

std::vector<std::string> splitUnescaped(const std::string& line, char sep) {
    std::vector<std::string> out;
    std::string cur;
    bool escaped = false;
    for (char c : line) {
        if (escaped) { cur.push_back('\\'); cur.push_back(c); escaped = false; continue; }
        if (c == '\\') { escaped = true; continue; }
        if (c == sep) { out.push_back(cur); cur.clear(); continue; }
        cur.push_back(c);
    }
    if (escaped) cur.push_back('\\');
    out.push_back(cur);
    return out;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string normalizeServer(const std::string& server) {
    std::string s = lower(server);
    if (s.rfind("mc.", 0) == 0) s = s.substr(3);
    return s;
}

} // namespace

SeedStore::SeedStore(std::string path) : m_path(std::move(path)) {}

void SeedStore::load() {
    m_profiles.clear();
    m_error.clear();
    if (m_path.empty()) { m_error = "no path"; return; }
    std::ifstream f(m_path);
    if (!f.is_open()) return; // first run — an empty list is valid
    std::string line;
    int lineNo = 0;
    while (std::getline(f, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        auto fields = splitUnescaped(line, '|');
        if (fields.size() < 3) {
            m_error = "line " + std::to_string(lineNo) + ": too few columns";
            continue;
        }
        SeedProfile p;
        p.name = unescapeField(fields[0]);
        p.server = unescapeField(fields[1]);
        const std::string seedText = unescapeField(fields[2]);
        p.hasSeed = parseSeed(seedText, p.seed);
        if (fields.size() > 3) p.worldgen = unescapeField(fields[3]);
        if (fields.size() > 4) p.antiXray = unescapeField(fields[4]);
        if (fields.size() > 5) p.dimension = unescapeField(fields[5]);
        if (fields.size() > 6) p.notes = unescapeField(fields[6]);
        if (p.name.empty()) p.name = p.server.empty() ? "Unnamed" : p.server;
        m_profiles.push_back(std::move(p));
    }
}

bool SeedStore::save() const {
    if (m_path.empty()) return false;
    std::error_code ec;
    const std::filesystem::path target(m_path);
    if (target.has_parent_path())
        std::filesystem::create_directories(target.parent_path(), ec);
    const std::filesystem::path tmp = target.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) return false;
        f << kHeader << "\n" << kColumnHint << "\n";
        for (const auto& p : m_profiles)
            f << profileLine(p) << "\n";
        if (!f.good()) return false;
    }
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        // Windows refuses to rename over an existing file. Copy over the
        // target instead of deleting it first, so a failed second step
        // cannot leave the user without any profile file.
        std::error_code copyEc;
        std::filesystem::copy_file(tmp, target,
                                   std::filesystem::copy_options::overwrite_existing, copyEc);
        if (!copyEc) std::filesystem::remove(tmp, copyEc);
        return !copyEc;
    }
    return true;
}

int SeedStore::add(const SeedProfile& profile) {
    SeedProfile p = profile;
    if (p.name.empty()) p.name = p.server.empty() ? "Unnamed" : p.server;
    m_profiles.push_back(std::move(p));
    return static_cast<int>(m_profiles.size()) - 1;
}

bool SeedStore::update(size_t index, const SeedProfile& profile) {
    if (index >= m_profiles.size()) return false;
    m_profiles[index] = profile;
    return true;
}

bool SeedStore::remove(size_t index) {
    if (index >= m_profiles.size()) return false;
    m_profiles.erase(m_profiles.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

int SeedStore::findByServer(const std::string& server) const {
    const std::string needle = normalizeServer(server);
    if (needle.empty()) return -1;
    for (size_t i = 0; i < m_profiles.size(); ++i) {
        if (normalizeServer(m_profiles[i].server) == needle) return static_cast<int>(i);
    }
    // Fallback: profile name matches the host (common when users name a
    // profile after the server instead of filling the server field).
    for (size_t i = 0; i < m_profiles.size(); ++i) {
        if (normalizeServer(m_profiles[i].name) == needle) return static_cast<int>(i);
    }
    return -1;
}

int SeedStore::findByName(const std::string& name) const {
    const std::string needle = lower(name);
    for (size_t i = 0; i < m_profiles.size(); ++i)
        if (lower(m_profiles[i].name) == needle) return static_cast<int>(i);
    return -1;
}

std::string SeedStore::profileLine(const SeedProfile& p) {
    std::ostringstream oss;
    oss << escapeField(p.name) << '|'
        << escapeField(p.server) << '|'
        << (p.hasSeed ? formatSeed(p.seed) : std::string()) << '|'
        << escapeField(p.worldgen) << '|'
        << escapeField(p.antiXray) << '|'
        << escapeField(p.dimension) << '|'
        << escapeField(p.notes);
    return oss.str();
}

std::string SeedStore::exportText() const {
    std::ostringstream oss;
    oss << kHeader << "\n" << kColumnHint << "\n";
    for (const auto& p : m_profiles) oss << profileLine(p) << "\n";
    return oss.str();
}

int SeedStore::importText(const std::string& text, bool merge) {
    std::istringstream in(text);
    std::vector<SeedProfile> parsed;
    std::string line;
    int imported = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        auto fields = splitUnescaped(line, '|');
        if (fields.size() < 3) continue;
        SeedProfile p;
        p.name = unescapeField(fields[0]);
        p.server = unescapeField(fields[1]);
        p.hasSeed = parseSeed(unescapeField(fields[2]), p.seed);
        if (fields.size() > 3) p.worldgen = unescapeField(fields[3]);
        if (fields.size() > 4) p.antiXray = unescapeField(fields[4]);
        if (fields.size() > 5) p.dimension = unescapeField(fields[5]);
        if (fields.size() > 6) p.notes = unescapeField(fields[6]);
        if (p.name.empty()) p.name = p.server.empty() ? "Unnamed" : p.server;
        parsed.push_back(std::move(p));
        ++imported;
    }
    if (imported == 0) { m_error = "no profiles found"; return -1; }
    if (!merge) {
        m_profiles = std::move(parsed);
        return imported;
    }
    for (auto& p : parsed) {
        const int idx = findByName(p.name);
        if (idx >= 0) m_profiles[static_cast<size_t>(idx)] = p;
        else m_profiles.push_back(std::move(p));
    }
    return imported;
}

} // namespace draxo::seed
