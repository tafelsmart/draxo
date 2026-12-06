#include "pch.h"
#include "features/utility_system.h"

#include "core/config.h"
#include "core/jvm_wrapper.h"
#include "render/esp_renderer.h"
#include "render/notifications.h"
#include "sdk/minecraft.h"
#include "sdk/world.h"

#include <Windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace draxo {

namespace {

int floorDiv16(double v) {
    const int i = static_cast<int>(std::floor(v / 16.0));
    return i;
}

int chunkOf(int v) {
    return v >= 0 ? v / 16 : -(((-v) + 15) / 16);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(),
                                        nullptr, 0, nullptr, nullptr);
    std::string out;
    if (len > 0) {
        out.resize((size_t)len);
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(),
                            out.data(), len, nullptr, nullptr);
    }
    return out;
}

seed::Dimension parseDimension(const std::string& dim) {
    if (dim == "the_nether" || dim == "nether") return seed::Dimension::Nether;
    if (dim == "the_end" || dim == "end") return seed::Dimension::End;
    return seed::Dimension::Overworld;
}

// NBT parsing lives in seed_engine.cpp so it can be unit-tested.

bool readGzipFile(const std::string& path, std::vector<uint8_t>& out, std::string& err) {
    JNIEnv* env = JvmWrapper::getEnv();
    if (!env) { err = "Keine JVM-Verbindung"; return false; }
    env->PushLocalFrame(64);
    bool ok = false;
    jobject fis = nullptr;
    jobject gz = nullptr;
    jbyteArray chunk = nullptr;

    do {
        jclass fisCls = JvmWrapper::findClass("java/io/FileInputStream");
        jclass gzCls = JvmWrapper::findClass("java/util/zip/GZIPInputStream");
        if (!fisCls || !gzCls) { err = "Java-Klassen nicht gefunden"; break; }
        jmethodID fisCtor = env->GetMethodID(fisCls, "<init>", "(Ljava/lang/String;)V");
        jmethodID gzCtor = env->GetMethodID(gzCls, "<init>", "(Ljava/io/InputStream;)V");
        jmethodID read = env->GetMethodID(gzCls, "read", "([B)I");
        jmethodID close = env->GetMethodID(gzCls, "close", "()V");
        if (!fisCtor || !gzCtor || !read || env->ExceptionCheck()) {
            env->ExceptionClear();
            err = "Java-GZIP-API nicht verfuegbar";
            break;
        }
        jstring jpath = env->NewStringUTF(path.c_str());
        fis = env->NewObject(fisCls, fisCtor, jpath);
        env->DeleteLocalRef(jpath);
        if (!fis || env->ExceptionCheck()) {
            env->ExceptionClear();
            err = "level.dat konnte nicht geoeffnet werden";
            break;
        }
        gz = env->NewObject(gzCls, gzCtor, fis);
        if (!gz || env->ExceptionCheck()) {
            env->ExceptionClear();
            err = "level.dat ist keine gueltige GZIP-Datei";
            break;
        }
        // The trimmed jni.h in this project only wraps a subset of JNIEnv_, so
        // call the array functions through the raw function table.
        chunk = env->functions->NewByteArray(env, 65536);
        if (!chunk) { err = "Speicher fuer level.dat fehlt"; break; }
        out.clear();
        out.reserve(1024 * 1024);
        while (out.size() < 32u * 1024u * 1024u) {
            const jint n = env->CallIntMethod(gz, read, chunk);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                err = "Fehler beim Entpacken von level.dat";
                break;
            }
            if (n <= 0) { ok = true; break; }
            const size_t old = out.size();
            out.resize(old + (size_t)n);
            env->functions->GetByteArrayRegion(env, chunk, 0, n,
                                               reinterpret_cast<jbyte*>(out.data() + old));
        }
        if (close) env->CallVoidMethod(gz, close);
        if (env->ExceptionCheck()) env->ExceptionClear();
    } while (false);

    env->PopLocalFrame(nullptr);
    return ok && !out.empty();
}

} // namespace

UtilitySystem& UtilitySystem::instance() {
    static UtilitySystem s;
    return s;
}

// ══════════════════════════════════════════════════════════════════════
//  Lifecycle
// ══════════════════════════════════════════════════════════════════════
void UtilitySystem::init() {
    if (m_initialized) return;
    m_initialized = true;

    m_store = seed::SeedStore(Config::baseDir() + "draxo_seeds.txt");
    m_store.load();
    loadSettings();
    loadObservations();

    if (!m_store.profiles().empty()) {
        // Prefer a profile for the server we are already connected to;
        // otherwise start with the first one so the page has content.
        int idx = 0;
        const std::string server = m_world.server;
        if (!server.empty()) {
            const int match = m_store.findByServer(server);
            if (match >= 0) idx = match;
        }
        setActiveIndex(idx);
    }

    m_running.store(true);
    m_observer = std::thread(&UtilitySystem::observerLoop, this);
    printf("[Draxo] Utility system ready (%zu seed profiles)\n", m_store.profiles().size());
}

void UtilitySystem::shutdown() {
    if (!m_initialized) return;
    m_initialized = false;
    m_running.store(false);
    if (m_observer.joinable()) m_observer.join();
    m_cracker.stop();
    saveSettings();
    saveObservations();
    m_store.save();
}

void UtilitySystem::loadSettings() {
    m_overlayEnabled.store(Config::getBool("Utility", "overlay", false));
    m_structuresOverlay.store(Config::getBool("Utility", "structures", false));
    m_overlayRadius.store(std::clamp(Config::getInt("Utility", "radius", 2), 1, 5));
    m_autoSlime.store(Config::getBool("Utility", "auto_slime", true));
    const std::string profile = Config::getString("Utility", "worldgen", "1.21");
    if (seed::oreProfileByKey(profile)) m_worldgen = profile;
    m_oreMask.store(static_cast<uint32_t>(Config::getInt(
        "Utility", "ore_mask", static_cast<int>(0xFFFFFFFFu))));
}

void UtilitySystem::saveSettings() {
    Config::setBool("Utility", "overlay", m_overlayEnabled.load());
    Config::setBool("Utility", "structures", m_structuresOverlay.load());
    Config::setInt("Utility", "radius", m_overlayRadius.load());
    Config::setBool("Utility", "auto_slime", m_autoSlime.load());
    Config::setString("Utility", "worldgen", m_worldgen);
    Config::setInt("Utility", "ore_mask", static_cast<int>(m_oreMask.load()));
    Config::save();
}

// ══════════════════════════════════════════════════════════════════════
//  Seed-Verwaltung
// ══════════════════════════════════════════════════════════════════════
int UtilitySystem::activeIndex() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_activeIndex;
}

seed::SeedProfile* UtilitySystem::activeProfile() {
    if (m_activeIndex < 0 || static_cast<size_t>(m_activeIndex) >= m_store.profiles().size())
        return nullptr;
    return &m_store.profiles()[static_cast<size_t>(m_activeIndex)];
}

void UtilitySystem::setActiveIndex(int index) {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (index < 0 || static_cast<size_t>(index) >= m_store.profiles().size()) {
        m_activeIndex = -1;
        m_seed = 0;
        m_hasSeed = false;
        m_predictionCache.clear();
        m_cacheSeed = 0;
        m_cacheProfile.clear();
        return;
    }
    m_activeIndex = index;
    const auto& p = m_store.profiles()[static_cast<size_t>(index)];
    m_seed = p.hasSeed ? p.seed : 0;
    m_hasSeed = p.hasSeed;
    if (seed::oreProfileByKey(p.worldgen)) m_worldgen = p.worldgen;
    m_predictionCache.clear();
    m_cacheSeed = 0;
    m_cacheProfile.clear();
}

void UtilitySystem::bindActiveToServer() {
    seed::SeedProfile* p = activeProfile();
    if (!p) return;
    WorldSnapshot w = world();
    if (w.server.empty()) return;
    p->server = w.server;
    if (seed::oreProfileByKey(p->worldgen)) p->worldgen = m_worldgen;
    m_store.save();
    Notifications::push("Seeds", "Profil an " + w.server + " gebunden");
}

std::string UtilitySystem::activeProfileName() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (m_activeIndex < 0 || static_cast<size_t>(m_activeIndex) >= m_store.profiles().size())
        return {};
    return m_store.profiles()[static_cast<size_t>(m_activeIndex)].name;
}

bool UtilitySystem::hasSeed() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_hasSeed;
}

int64_t UtilitySystem::activeSeed() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_hasSeed ? m_seed : 0;
}

void UtilitySystem::setSeed(int64_t seed, bool persist) {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_seed = seed;
        m_hasSeed = true;
        m_predictionCache.clear();
        m_cacheSeed = 0;
        if (persist) {
            if (m_activeIndex >= 0 &&
                static_cast<size_t>(m_activeIndex) < m_store.profiles().size()) {
                auto& p = m_store.profiles()[static_cast<size_t>(m_activeIndex)];
                p.seed = seed;
                p.hasSeed = true;
            } else {
                // Keep a manually entered/cracked seed even without a profile,
                // otherwise it would vanish when the game closes.
                seed::SeedProfile p;
                p.name = "Seed " + seed::formatSeed(seed);
                p.server = m_world.server;
                p.seed = seed;
                p.hasSeed = true;
                p.worldgen = m_worldgen;
                p.notes = "Automatisch gespeichert";
                m_activeIndex = m_store.add(p);
            }
        }
    }
    if (persist) m_store.save();
}

void UtilitySystem::setActiveWorldgen(const std::string& key) {
    if (!seed::oreProfileByKey(key)) return;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_worldgen = key;
        if (m_activeIndex >= 0 && static_cast<size_t>(m_activeIndex) < m_store.profiles().size())
            m_store.profiles()[static_cast<size_t>(m_activeIndex)].worldgen = key;
        m_predictionCache.clear();
    }
    m_store.save();
}

std::string UtilitySystem::activeWorldgen() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_worldgen;
}

// ══════════════════════════════════════════════════════════════════════
//  Welt / Server
// ══════════════════════════════════════════════════════════════════════
UtilitySystem::WorldSnapshot UtilitySystem::world() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_world;
}

void UtilitySystem::syncWithServer() {
    const WorldSnapshot w = world();
    if (!w.inWorld || w.server.empty() || w.server == "singleplayer") {
        m_lastAutoBoundServer.clear();
        return;
    }
    if (w.server == m_lastAutoBoundServer) return;
    const std::string previousServer = m_lastAutoBoundServer;
    m_lastAutoBoundServer = w.server;
    if (!previousServer.empty() && previousServer != w.server) {
        // Candidates from another server's observations must not be adopted.
        m_cracker.stop();
        m_cracker.clearResults();
    }
    const int idx = m_store.findByServer(w.server);
    if (idx >= 0) {
        if (idx != activeIndex()) setActiveIndex(idx);
    } else if (activeIndex() >= 0) {
        // Never keep predicting with the previous server's seed after joining
        // a server that has no profile yet.
        setActiveIndex(-1);
        Notifications::push("Seeds", "Kein Seed-Profil fuer " + w.server +
                                         " - bitte Seed eintragen");
    }
}

std::string UtilitySystem::currentServer() { return world().server; }

seed::Dimension UtilitySystem::currentDimension() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return parseDimension(m_world.dimension);
}

int UtilitySystem::playerChunkX() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return floorDiv16(m_world.x);
}

int UtilitySystem::playerChunkZ() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return floorDiv16(m_world.z);
}

seed::Dimension UtilitySystem::resolveDimensionLocked() const {
    if (m_world.inWorld) return parseDimension(m_world.dimension);
    if (m_activeIndex >= 0 && static_cast<size_t>(m_activeIndex) < m_store.profiles().size())
        return parseDimension(m_store.profiles()[static_cast<size_t>(m_activeIndex)].dimension);
    return seed::Dimension::Overworld;
}

// ══════════════════════════════════════════════════════════════════════
//  Beobachtungen
// ══════════════════════════════════════════════════════════════════════
std::vector<seed::Observation> UtilitySystem::observations() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return seed::observationsForServer(m_observations, m_world.server);
}

namespace {
std::string observationsPath() {
    return Config::baseDir() + "draxo_observations.txt";
}
} // namespace

void UtilitySystem::addObservation(const seed::Observation& obs) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        seed::Observation o = obs;
        if (o.server.empty()) o.server = m_world.server;
        bool duplicate = false;
        for (const auto& existing : m_observations) {
            if (existing.kind == o.kind && existing.chunkX == o.chunkX &&
                existing.chunkZ == o.chunkZ && existing.structure == o.structure &&
                existing.dimension == o.dimension && existing.server == o.server) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate) {
            if (m_observations.size() >= 512) m_observations.erase(m_observations.begin());
            m_observations.push_back(std::move(o));
            changed = true;
        }
    }
    if (changed) saveObservations();
}

void UtilitySystem::removeObservation(size_t index) {
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        // The UI indexes the server-filtered view, not the raw vector.
        const std::vector<size_t> view =
            seed::observationIndicesForServer(m_observations, m_world.server);
        if (index < view.size()) {
            m_observations.erase(m_observations.begin() +
                                 static_cast<std::ptrdiff_t>(view[index]));
            changed = true;
        }
    }
    if (changed) saveObservations();
}

void UtilitySystem::clearObservations() {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_world.server.empty()) {
            m_observations.clear();
        } else {
            // Only remove what the current server view actually shows; keep
            // observations that belong to other servers.
            m_observations.erase(
                std::remove_if(m_observations.begin(), m_observations.end(),
                               [&](const seed::Observation& o) {
                                   return o.server.empty() || o.server == m_world.server;
                               }),
                m_observations.end());
        }
    }
    saveObservations();
}

void UtilitySystem::loadObservations() {
    std::ifstream f(observationsPath());
    if (!f.is_open()) return;
    std::vector<seed::Observation> loaded;
    bool versioned = false;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("# DRAXO observations", 0) == 0) versioned = true;
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> parts;
        size_t start = 0;
        while (true) {
            const size_t sep = line.find('|', start);
            parts.push_back(line.substr(start, sep == std::string::npos ? std::string::npos : sep - start));
            if (sep == std::string::npos) break;
            start = sep + 1;
        }
        if (parts.size() < 7) continue;
        try {
            seed::Observation o;
            const int kind = std::stoi(parts[0]);
            if (kind < 0 || kind > 2) continue;
            o.kind = static_cast<seed::ObservationKind>(kind);
            o.chunkX = std::stoi(parts[1]);
            o.chunkZ = std::stoi(parts[2]);
            const int structure = std::stoi(parts[3]);
            if (structure < 0 || structure >= (int)seed::structureTypes().size()) continue;
            o.structure = seed::structureTypes()[(size_t)structure].id;
            o.expectedKind = std::stoi(parts[4]);
            const int dim = std::stoi(parts[5]);
            if (dim < 0 || dim > 2) continue;
            o.dimension = static_cast<seed::Dimension>(dim);
            o.source = parts[6];
            if (parts.size() > 7) o.server = parts[7];
            loaded.push_back(o);
        } catch (...) {
            // Ignore a corrupted line instead of dropping the whole file.
        }
    }
    // A versioned file is authoritative, even when it has no entries: this is
    // how a cleared observation list survives a restart.
    if (versioned || !loaded.empty()) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_observations = std::move(loaded);
    }
}

void UtilitySystem::saveObservations() {
    std::vector<seed::Observation> copy;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        copy = m_observations;
    }
    std::lock_guard<std::mutex> fileLock(m_obsFileMutex);
    const std::string target = observationsPath();
    const std::string tmp = target + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f.is_open()) { m_obsSaveFailed.store(true); return; }
        f << "# DRAXO observations v2\n";
        for (const auto& o : copy) {
            f << (int)o.kind << '|' << o.chunkX << '|' << o.chunkZ << '|'
              << (int)o.structure << '|' << o.expectedKind << '|' << (int)o.dimension << '|'
              << o.source << '|' << o.server << '\n';
        }
        if (!f.good()) { m_obsSaveFailed.store(true); return; }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        // Do not delete the previous file before the replacement exists.
        std::error_code copyEc;
        std::filesystem::copy_file(tmp, target,
                                   std::filesystem::copy_options::overwrite_existing, copyEc);
        if (copyEc) { m_obsSaveFailed.store(true); return; }
        std::error_code rmEc;
        std::filesystem::remove(tmp, rmEc);
    }
    m_obsSaveFailed.store(false);
}

void UtilitySystem::markCurrentChunk(bool slime) {
    const WorldSnapshot w = world();
    if (!w.inWorld) {
        Notifications::push("Seeds", "Keine Welt geladen");
        return;
    }
    // Slime chunks are an Overworld mechanic. Marking one in the Nether
    // would poison the cracker with an observation that can never match.
    if (parseDimension(w.dimension) != seed::Dimension::Overworld) {
        Notifications::push("Seeds", "Slime-Chunks gibt es nur in der Oberwelt");
        return;
    }
    seed::Observation o;
    o.kind = slime ? seed::ObservationKind::SlimeChunk
                   : seed::ObservationKind::NotSlimeChunk;
    o.chunkX = floorDiv16(w.x);
    o.chunkZ = floorDiv16(w.z);
    o.dimension = parseDimension(w.dimension);
    o.source = "manual";
    addObservation(o);
    Notifications::push("Seeds", std::string(slime ? "Slime-Chunk" : "Kein Slime-Chunk") +
                                  " [" + std::to_string(o.chunkX) + ", " +
                                  std::to_string(o.chunkZ) + "]");
}

void UtilitySystem::setAutoSlimeObserve(bool on) {
    m_autoSlime.store(on);
    Config::setBool("Utility", "auto_slime", on);
    Config::save();
}

bool UtilitySystem::autoSlimeObserve() const { return m_autoSlime.load(); }

// ══════════════════════════════════════════════════════════════════════
//  Cracker
// ══════════════════════════════════════════════════════════════════════
bool UtilitySystem::startCrack(const seed::CrackConfig& config) {
    auto obs = observations();
    if (obs.empty()) return false;
    return m_cracker.start(config, obs);
}

void UtilitySystem::stopCrack() { m_cracker.stop(); }

void UtilitySystem::adoptResult(int64_t seed) {
    setSeed(seed, true);
    Notifications::push("Seeds", "Seed übernommen: " + seed::formatSeed(seed));
}

// ══════════════════════════════════════════════════════════════════════
//  server.properties Import
// ══════════════════════════════════════════════════════════════════════
bool UtilitySystem::importServerProperties(const std::string& path, std::string& message) {
    std::ifstream f(path);
    if (!f.is_open()) {
        message = "Datei konnte nicht geöffnet werden.";
        return false;
    }
    std::string seedText;
    std::string levelName = "world";
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq));
        const std::string value = trim(line.substr(eq + 1));
        if (key == "level-seed") seedText = value;
        else if (key == "level-name" && !value.empty()) levelName = value;
    }
    if (seedText.empty()) {
        // Paper leaves level-seed empty for randomly generated worlds. The
        // actual seed still lives in <level-name>/level.dat, so try that
        // before giving up.
        std::error_code ec;
        std::filesystem::path worldDir = std::filesystem::path(path).parent_path() / levelName;
        std::filesystem::path levelDat = worldDir / "level.dat";
        if (!std::filesystem::exists(levelDat, ec)) {
            message = "level-seed ist leer und level.dat wurde nicht gefunden "
                      "(Paper vergibt dann einen Zufalls-Seed). Seed manuell eintragen "
                      "oder level.dat importieren.";
            return false;
        }
        std::vector<uint8_t> nbt;
        std::string err;
        int64_t seed = 0;
        if (!readGzipFile(levelDat.string(), nbt, err) || !seed::extractSeedFromNbt(nbt, seed)) {
            message = "level.dat konnte nicht gelesen werden: " + err;
            return false;
        }
        seedText = seed::formatSeed(seed);
    }
    int64_t seed = 0;
    if (!seed::parseSeed(seedText, seed)) {
        message = "level-seed ist keine gültige Zahl.";
        return false;
    }
    const WorldSnapshot w = world();
    seed::SeedProfile p;
    p.name = levelName + " (" + (w.server.empty() ? "lokal" : w.server) + ")";
    p.server = w.server.empty() ? "singleplayer" : w.server;
    p.seed = seed;
    p.hasSeed = true;
    p.worldgen = m_worldgen;
    p.dimension = "overworld";
    p.notes = "Importiert aus " + path;
    int idx = m_store.findByServer(p.server);
    if (idx < 0) idx = m_store.add(p);
    else m_store.update(static_cast<size_t>(idx), p);
    const bool saved = m_store.save();
    setActiveIndex(idx);
    message = "Seed " + seed::formatSeed(seed) + " importiert." +
              (saved ? "" : " (Datei konnte nicht geschrieben werden)");
    Notifications::push("Seeds", message);
    return true;
}

bool UtilitySystem::importLevelDat(const std::string& path, std::string& message) {
    std::vector<uint8_t> nbt;
    std::string err;
    int64_t seed = 0;
    if (!readGzipFile(path, nbt, err)) {
        message = err.empty() ? "level.dat konnte nicht gelesen werden." : err;
        return false;
    }
    if (!seed::extractSeedFromNbt(nbt, seed)) {
        message = "In level.dat wurde kein Seed gefunden.";
        return false;
    }
    std::string worldName = std::filesystem::path(path).parent_path().filename().string();
    if (worldName.empty()) worldName = "Welt";
    seed::SeedProfile p;
    p.name = worldName + " (level.dat)";
    p.server = "singleplayer";
    p.seed = seed;
    p.hasSeed = true;
    p.worldgen = m_worldgen;
    p.dimension = "overworld";
    p.notes = "Importiert aus " + path;
    const int existing = m_store.findByName(p.name);
    int idx = existing;
    if (idx < 0) idx = m_store.add(p);
    else m_store.update(static_cast<size_t>(idx), p);
    const bool saved = m_store.save();
    setActiveIndex(idx);
    message = "Seed " + seed::formatSeed(seed) + " aus level.dat importiert." +
              (saved ? "" : " (Datei konnte nicht geschrieben werden)");
    Notifications::push("Seeds", message);
    return true;
}

std::string UtilitySystem::pickServerPropertiesFile() {
    wchar_t buf[4096] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"server.properties\0server.properties\0Alle Dateien\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 4096;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ofn.lpstrTitle = L"DRAXO — server.properties wählen";
    if (!GetOpenFileNameW(&ofn)) return {};
    return wideToUtf8(buf);
}

std::string UtilitySystem::pickLevelDatFile() {
    wchar_t buf[4096] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"level.dat\0level.dat\0Alle Dateien\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 4096;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ofn.lpstrTitle = L"DRAXO — level.dat wählen";
    if (!GetOpenFileNameW(&ofn)) return {};
    return wideToUtf8(buf);
}

// ══════════════════════════════════════════════════════════════════════
//  X-Ray-Statistik / Anti-Xray-Heuristik
// ══════════════════════════════════════════════════════════════════════
void UtilitySystem::reportScanStats(const ScanStats& stats) {
    ScanStats s = stats;
    int total = 0;
    for (int c : s.perOre) total += c;
    s.blocks = total;
    const double fakeRatio = s.blocks > 0 ? (double)s.implausible / (double)s.blocks : 0.0;
    const double perChunk = s.scannedChunks > 0 ? (double)s.blocks / (double)s.scannedChunks : 0.0;
    const double diamondPerChunk = s.scannedChunks > 0
        ? (double)s.perOre[static_cast<int>(seed::OreId::Diamond)] / (double)s.scannedChunks
        : 0.0;

    double suspicion = std::min(1.0, fakeRatio * 2.5);
    if (diamondPerChunk > 120.0) suspicion = std::min(1.0, suspicion + 0.45);
    if (perChunk > 2500.0) suspicion = std::min(1.0, suspicion + 0.30);
    s.suspicion = suspicion;

    if (!s.valid || s.scannedChunks == 0) {
        s.verdict = "Noch kein Scan";
    } else if (s.blocks == 0) {
        s.verdict = "Keine Erze sichtbar - Paper Anti-Xray Engine 1/3 oder kein Erz im Radius";
    } else if (suspicion >= 0.6) {
        s.verdict = "Fake-Erze wahrscheinlich - Anti-Xray aktiv (Engine 2)";
    } else if (s.implausible > 0) {
        s.verdict = "Einzelne unplausible Erze - Anti-Xray moeglich";
    } else {
        s.verdict = "Keine Hinweise auf Fake-Erze";
    }

    std::lock_guard<std::mutex> lk(m_statsMutex);
    m_stats = s;
}

UtilitySystem::ScanStats UtilitySystem::scanStats() const {
    std::lock_guard<std::mutex> lk(m_statsMutex);
    return m_stats;
}

void UtilitySystem::reportActualOres(const std::vector<ActualOrePoint>& points) {
    std::unordered_map<int64_t, ActualChunkCounts> next;
    next.reserve(points.size() / 8 + 16);
    for (const auto& p : points) {
        if (p.ore < 0 || p.ore >= seed::kOreCount) continue;
        const int64_t key = static_cast<int64_t>(packChunk(chunkOf(p.x), chunkOf(p.z)));
        auto& c = next[key];
        c.counts[static_cast<size_t>(p.ore)]++;
        c.total++;
    }
    std::lock_guard<std::mutex> lk(m_statsMutex);
    m_actualChunks.swap(next);
}

int UtilitySystem::actualOreCount(int chunkX, int chunkZ, seed::OreId ore) const {
    const int64_t key = static_cast<int64_t>(packChunk(chunkX, chunkZ));
    std::lock_guard<std::mutex> lk(m_statsMutex);
    auto it = m_actualChunks.find(key);
    if (it == m_actualChunks.end()) return 0;
    return it->second.counts[static_cast<size_t>(ore)];
}

int UtilitySystem::actualChunkTotal(int chunkX, int chunkZ) const {
    const int64_t key = static_cast<int64_t>(packChunk(chunkX, chunkZ));
    std::lock_guard<std::mutex> lk(m_statsMutex);
    auto it = m_actualChunks.find(key);
    return it == m_actualChunks.end() ? 0 : it->second.total;
}

// ══════════════════════════════════════════════════════════════════════
//  Prognose / Overlay
// ══════════════════════════════════════════════════════════════════════
void UtilitySystem::setOverlayEnabled(bool on) {
    m_overlayEnabled.store(on);
    Config::setBool("Utility", "overlay", on);
    Config::save();
}

void UtilitySystem::setStructuresOverlayEnabled(bool on) {
    m_structuresOverlay.store(on);
    Config::setBool("Utility", "structures", on);
    Config::save();
}

void UtilitySystem::setOverlayRadius(int radius) {
    radius = std::clamp(radius, 1, 5);
    m_overlayRadius.store(radius);
    Config::setInt("Utility", "radius", radius);
    Config::save();
}

void UtilitySystem::setOreMask(uint32_t mask) {
    if (m_oreMask.load() == mask) return;
    m_oreMask.store(mask);
    // Cached chunks were generated with the old mask.
    invalidatePredictionCache();
}

uint64_t UtilitySystem::packChunk(int x, int z) const {
    return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) |
            static_cast<uint32_t>(z);
}

void UtilitySystem::invalidatePredictionCache() {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_predictionCache.clear();
    m_cacheSeed = 0;
    m_cacheProfile.clear();
    m_cacheDim = seed::Dimension::Overworld;
}

std::shared_ptr<const std::vector<seed::PredictedOre>> UtilitySystem::predictedChunk(int chunkX, int chunkZ) {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (!m_hasSeed) return nullptr;
    const seed::Dimension dim = resolveDimensionLocked();
    if (m_cacheSeed != static_cast<uint64_t>(m_seed) || m_cacheProfile != m_worldgen ||
        m_cacheDim != dim) {
        m_predictionCache.clear();
        m_cacheSeed = static_cast<uint64_t>(m_seed);
        m_cacheProfile = m_worldgen;
        m_cacheDim = dim;
    }
    const int64_t key = static_cast<int64_t>(packChunk(chunkX, chunkZ));
    auto it = m_predictionCache.find(key);
    if (it != m_predictionCache.end()) return it->second;

    const seed::OreProfile* profile = seed::oreProfileByKey(m_worldgen);
    if (!profile) profile = &seed::defaultOreProfile();
    if (m_predictionCache.size() > 1024) m_predictionCache.clear();
    auto result = std::make_shared<const std::vector<seed::PredictedOre>>(
        seed::predictChunkOres(*profile, m_seed, chunkX, chunkZ, dim,
                               m_oreMask.load(), 3072));
    m_predictionCache.emplace(key, result);
    return result;
}

ImU32 UtilitySystem::oreColor(seed::OreId ore) {
    switch (ore) {
        case seed::OreId::Diamond:        return IM_COL32(80, 240, 255, 210);
        case seed::OreId::Emerald:        return IM_COL32(40, 235, 110, 210);
        case seed::OreId::Gold:           return IM_COL32(255, 210, 50, 210);
        case seed::OreId::Iron:           return IM_COL32(255, 190, 160, 210);
        case seed::OreId::Coal:           return IM_COL32(150, 150, 160, 190);
        case seed::OreId::Redstone:       return IM_COL32(255, 60, 60, 210);
        case seed::OreId::Lapis:          return IM_COL32(70, 110, 255, 210);
        case seed::OreId::Copper:         return IM_COL32(255, 140, 80, 210);
        case seed::OreId::Quartz:         return IM_COL32(245, 240, 230, 200);
        case seed::OreId::NetherGold:     return IM_COL32(255, 200, 40, 210);
        case seed::OreId::AncientDebris:  return IM_COL32(190, 90, 70, 220);
        default:                          return IM_COL32(255, 255, 255, 180);
    }
}

ImU32 UtilitySystem::structureColor(seed::StructureId id) {
    switch (id) {
        case seed::StructureId::Village:         return IM_COL32(120, 235, 120, 200);
        case seed::StructureId::NetherComplex:   return IM_COL32(255, 90, 90, 200);
        case seed::StructureId::OceanMonument:   return IM_COL32(80, 220, 240, 200);
        case seed::StructureId::AncientCity:     return IM_COL32(110, 150, 255, 200);
        case seed::StructureId::WoodlandMansion: return IM_COL32(200, 140, 90, 200);
        case seed::StructureId::TrialChambers:   return IM_COL32(230, 170, 90, 200);
        case seed::StructureId::PillagerOutpost: return IM_COL32(240, 120, 60, 200);
        default:                                 return IM_COL32(190, 190, 255, 180);
    }
}

void UtilitySystem::renderWorldOverlay(double camX, double camY, double camZ) {
    if (!m_overlayEnabled.load() && !m_structuresOverlay.load()) return;
    if (!hasSeed()) return;
    const WorldSnapshot w = world();
    if (!w.inWorld) return;

    const int pcx = floorDiv16(camX);
    const int pcz = floorDiv16(camZ);
    const int radius = m_overlayRadius.load();

    if (m_overlayEnabled.load()) {
        int drawn = 0;
        const int perChunkCap = 180;
        auto valuable = [](seed::OreId ore) {
            return ore == seed::OreId::Diamond || ore == seed::OreId::Emerald ||
                   ore == seed::OreId::AncientDebris || ore == seed::OreId::Gold;
        };
        for (int dx = -radius; dx <= radius && drawn < 3000; ++dx) {
            for (int dz = -radius; dz <= radius && drawn < 3000; ++dz) {
                const auto ores = predictedChunk(pcx + dx, pcz + dz);
                if (!ores) continue;
                int chunkDrawn = 0;
                // Two passes per chunk so the 180-block cap cannot be filled
                // by coal before diamond/emerald veins are reached.
                for (int pass = 0; pass < 2 && chunkDrawn < perChunkCap; ++pass) {
                    for (const auto& o : *ores) {
                        if (valuable(o.ore) != (pass == 0)) continue;
                        if (chunkDrawn >= perChunkCap || drawn >= 3000) break;
                        const ImU32 col = oreColor(o.ore);
                        EspRenderer::draw3DBox(o.x, o.y, o.z, o.x + 1.0, o.y + 1.0,
                                               o.z + 1.0, col, 1.2f);
                        ++chunkDrawn;
                        ++drawn;
                    }
                }
            }
        }
    }

    if (m_structuresOverlay.load()) {
        const seed::Dimension dim = currentDimension();
        const auto preds = seed::predictStructures(activeSeed(), pcx, pcz, 6, dim);
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        for (const auto& p : preds) {
            const double bx = p.chunkX * 16.0 + 8.0;
            const double bz = p.chunkZ * 16.0 + 8.0;
            const ImU32 col = structureColor(p.id);
            EspRenderer::draw3DBox(bx - 2.0, 60.0, bz - 2.0, bx + 2.0, 80.0, bz + 2.0, col, 1.5f);
            ImVec2 sp;
            if (!EspRenderer::worldToScreen(bx, 82.0, bz, sp)) continue;
            const seed::StructureType* type = seed::structureById(p.id);
            std::string label = type ? type->label : "Structure";
            if (p.kind == 0) label = "Nether Fortress";
            else if (p.kind == 1) label = "Bastion Remnant";
            label += "  [" + std::to_string(p.chunkX) + ", " + std::to_string(p.chunkZ) + "]";
            const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
            dl->AddRectFilled(ImVec2(sp.x - 3, sp.y - 1), ImVec2(sp.x + ts.x + 3, sp.y + ts.y + 1),
                              IM_COL32(8, 4, 18, 190), 3.0f);
            dl->AddText(sp, col, label.c_str());
        }
    }
}

// ══════════════════════════════════════════════════════════════════════
//  Observer-Thread: Weltinfo + automatische Slime-Erkennung
// ══════════════════════════════════════════════════════════════════════
void UtilitySystem::observerLoop() {
    JNIEnv* env = nullptr;
    for (int i = 0; i < 100 && m_running.load(); ++i) {
        env = JvmWrapper::getEnv();
        if (env) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    while (m_running.load()) {
        // CMinecraft::getCameraData() uses ImGui::GetFrameCount(); the ImGui
        // context is created by Hooks::init() after ModuleManager::init()
        // started this thread. Never touch the SDK before it exists.
        if (!ImGui::GetCurrentContext()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }
        if (env) {
            refreshWorld(env);
            const auto w = world();
            if (m_autoSlime.load() && w.inWorld &&
                parseDimension(w.dimension) == seed::Dimension::Overworld) {
                autoObserveSlimes(env);
            }
        } else {
            env = JvmWrapper::getEnv();
        }
        for (int i = 0; i < 10 && m_running.load(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (JavaVM* vm = JvmWrapper::getVM()) vm->DetachCurrentThread();
}

void UtilitySystem::refreshWorld(JNIEnv* env) {
    if (!env) return;
    env->PushLocalFrame(512);
    WorldSnapshot w;
    const auto cam = CMinecraft::getCameraData();
    if (cam.valid) {
        w.inWorld = true;
        w.x = cam.x; w.y = cam.y; w.z = cam.z;
    }
    w.server = CMinecraft::getServerIp();
    w.dimension = CMinecraft::getDimension();
    if (w.dimension.empty()) w.dimension = "overworld";
    bool changed = false;
    bool serverChanged = false;
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        changed = (m_world.inWorld != w.inWorld) || (m_world.server != w.server) ||
                  (m_world.dimension != w.dimension);
        serverChanged = (m_world.server != w.server);
        if (changed) {
            m_predictionCache.clear();
            m_cacheSeed = 0;
            m_cacheProfile.clear();
        }
        m_world = w;
    }
    if (changed) {
        // Slime sightings and X-Ray data belong to one world/dimension.
        m_slimeSightingsScratch.clear();
        std::lock_guard<std::mutex> lk(m_statsMutex);
        m_actualChunks.clear();
        m_stats = ScanStats{};
    }
    if (serverChanged) {
        // Never offer candidates from another server's observations.
        m_cracker.stop();
        m_cracker.clearResults();
    }
    env->PopLocalFrame(nullptr);
}

void UtilitySystem::autoObserveSlimes(JNIEnv* env) {
    if (!env) return;
    env->PushLocalFrame(1024);
    jobject world = CMinecraft::getWorld();
    if (world) {
        auto entities = CWorld::getAllEntities(world);
        if (m_slimeSightingsScratch.size() > 2048) m_slimeSightingsScratch.clear();
        for (auto& e : entities) {
            if (!e.isValid()) continue;
            env->PushLocalFrame(96);
            const std::string name = lower(e.getName());
            if (name.find("slime") != std::string::npos &&
                name.find("magma") == std::string::npos) {
                // Swamp slimes spawn at y~50-70 outside slime chunks. Require
                // the cave-level height band used by real slime chunks so a
                // swamp does not poison the seed search with false data.
                if (e.getY() >= 40.0) {
                    env->PopLocalFrame(nullptr);
                    continue;
                }
                const int cx = floorDiv16(e.getX());
                const int cz = floorDiv16(e.getZ());
                const uint64_t key = packChunk(cx, cz);
                // A single sighting can come from a spawner/command — require two.
                int& seen = m_slimeSightingsScratch[key];
                if (++seen == 2) {
                    seed::Observation o;
                    o.kind = seed::ObservationKind::SlimeChunk;
                    o.chunkX = cx;
                    o.chunkZ = cz;
                    o.dimension = seed::Dimension::Overworld;
                    o.source = "slime-entity";
                    addObservation(o);
                }
            }
            env->PopLocalFrame(nullptr);
        }
    }
    env->PopLocalFrame(nullptr);
}

} // namespace draxo
