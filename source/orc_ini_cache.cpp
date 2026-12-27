#include "orc_ini_cache.h"

#include "orc_path.h"

#include <string>
#include <unordered_map>
#include <utility>

struct OrcIniCacheEntry {
    uint64_t lastWriteTicks = 0;
    OrcIniDocument doc;
};

static std::unordered_map<std::string, OrcIniCacheEntry> g_orcIniDocCache;

const OrcIniDocument* OrcIniCacheGet(const char* pathUtf8) {
    if (!pathUtf8 || !pathUtf8[0]) return nullptr;
    const std::string key = OrcToLowerAscii(pathUtf8);
    const auto before = OrcProbeFileA(pathUtf8);
    if (before.presence == OrcFilePresence::Missing) {
        g_orcIniDocCache.erase(key);
        return nullptr;
    }
    auto it = g_orcIniDocCache.find(key);
    const OrcIniDocument* previous = it == g_orcIniDocCache.end() ? nullptr : &it->second.doc;
    if (before.presence == OrcFilePresence::Unavailable) return previous;
    if (previous && it->second.lastWriteTicks == before.writeTicks && previous->IsLoaded()) return previous;
    OrcIniDocument fresh;
    if (!fresh.LoadFromFile(pathUtf8)) return previous;
    const auto after = OrcProbeFileA(pathUtf8);
    if (after.presence != OrcFilePresence::Present || before.writeTicks != after.writeTicks) return previous;
    OrcIniCacheEntry entry;
    entry.lastWriteTicks = after.writeTicks;
    entry.doc = std::move(fresh);
    const auto ins = g_orcIniDocCache.insert_or_assign(key, std::move(entry));
    return &ins.first->second.doc;
}

void OrcIniCacheInvalidatePath(const char* pathUtf8) {
    if (!pathUtf8 || !pathUtf8[0]) return;
    g_orcIniDocCache.erase(OrcToLowerAscii(pathUtf8));
}

void OrcIniCacheInvalidateAll() { g_orcIniDocCache.clear(); }
