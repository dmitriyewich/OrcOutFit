// OrcOutFit — custom / standard / random skin discovery, INI and asset lifetime.

#include "plugin.h"
#include "CPed.h"
#include "CPlayerPed.h"
#include "CTxdStore.h"
#include "RenderWare.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "orc_app.h"
#include "orc_attach.h"
#include "orc_ini.h"
#include "orc_ini_cache.h"
#include "orc_log.h"
#include "orc_path.h"
#include "orc_random_pick.h"
#include "orc_skin_native.h"
#include "orc_texture_remap.h"
#include "orc_types.h"
#include "samp_bridge.h"

static std::string StandardSkinsIniPath();
static bool IsMissingSkinPath(DWORD error);

std::vector<CustomSkinCfg> g_customSkins;
std::vector<StandardSkinCfg> g_standardSkins;

static bool g_customSkinLookupDirty = true;
static std::unordered_map<std::string, int> g_customSkinNickLookup;
static int g_selectedSkinCacheIdx = -1;
static std::string g_selectedSkinCacheName;

namespace {
std::unordered_set<CustomSkinCfg*> g_loadedCustomSkins;
bool g_skinTxdPoolFull = false;
}

void InvalidateCustomSkinLookupCache() {
    g_customSkinLookupDirty = true;
    g_customSkinNickLookup.clear();
}

static std::string ToLowerAscii(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

static std::string TrimAscii(std::string s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b++;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) e--;
    return s.substr(b, e - b);
}

static std::vector<std::string> ParseCsvTokens(const char* csv) {
    std::vector<std::string> out;
    if (!csv || !csv[0]) return out;
    std::string token;
    auto flush = [&]() {
        std::string t = TrimAscii(token);
        token.clear();
        if (!t.empty()) out.push_back(t);
    };
    for (const char* p = csv; *p; ++p) {
        if (*p == ',' || *p == ';' || *p == '\r' || *p == '\n') {
            flush();
        } else {
            token += *p;
        }
    }
    flush();
    return out;
}

static constexpr char kCustomSkinIniHeader[] =
    "; OrcOutFit custom skin config.\n"
    "; Nicks: comma-separated (case-insensitive).\n\n";

static void CreateDefaultSkinIniIfMissing(const std::string& iniPath) {
    if (OrcFileExistsA(iniPath.c_str()))
        return;
    const std::vector<OrcIniValue> values = {
        {"NickBinding", "Enabled", "0"},
        {"NickBinding", "Nicks", ""},
    };
    if (!OrcIniWriteValues(iniPath.c_str(), kCustomSkinIniHeader, values))
        OrcLogInfoThrottled(948u, 5000u, "skin: cannot create default INI %s", iniPath.c_str());
}

struct SkinRandomPool {
    std::string folderName;
    std::vector<CustomSkinCfg> variants;
    std::vector<int> choices;
    bool choicesDirty = true;
    bool choicesIncludeVanilla = false;
    std::vector<int> shuffleBag;
    OrcSequentialPickState sequentialState;
    OrcRandomNoRepeatPickState noRepeatState;
    std::unordered_map<std::string, int> trackedAssignments;
};

static constexpr int kSkinRandomVanillaChoice = -1;
static constexpr int kSkinRandomInvalidChoice = -2;

static std::unordered_map<int, SkinRandomPool> g_skinRandomPools;
static std::vector<SkinRandomPoolInfo> g_skinRandomPoolsForUi;
struct PedRandomSkinState {
    int pedRef;
    int modelId;
    int variant;
};
static std::unordered_map<CPed*, PedRandomSkinState> g_pedRandomSkinIdx;
static bool g_skinRandomStateEnabled = false;
static int g_skinRandomStatePickMode = ORC_RANDOM_PICK_RANDOM;

static const char* SkinRandomPickModeToIni(int mode) {
    if (mode == ORC_RANDOM_PICK_RANDOM_NO_REPEAT)
        return "random_no_repeat";
    return mode == ORC_RANDOM_PICK_SEQUENTIAL ? "sequential" : "random";
}

static SkinRandomPool* FindRandomPoolForModelId(int modelId) {
    const auto it = g_skinRandomPools.find(modelId);
    return it != g_skinRandomPools.end() ? &it->second : nullptr;
}

static bool IsValidSkinRandomChoice(const SkinRandomPool& pool, int choice) {
    if (choice == kSkinRandomVanillaChoice)
        return g_skinRandomIncludeVanilla;
    return choice >= 0 && choice < static_cast<int>(pool.variants.size()) &&
        !pool.variants[static_cast<size_t>(choice)].loadFailed;
}

static void ReleasePedRandomSkinTrackedChoice(const PedRandomSkinState& state) {
    if (g_skinRandomStatePickMode == ORC_RANDOM_PICK_RANDOM)
        return;
    SkinRandomPool* pool = FindRandomPoolForModelId(state.modelId);
    if (!pool)
        return;
    const std::string key = std::to_string(state.pedRef);
    if (g_skinRandomStatePickMode == ORC_RANDOM_PICK_SEQUENTIAL) {
        OrcSequentialEraseChoice(pool->sequentialState, pool->trackedAssignments, key);
    } else {
        OrcRandomNoRepeatEraseChoice(pool->noRepeatState, pool->trackedAssignments, key,
            IsValidSkinRandomChoice(*pool, state.variant));
    }
}

void OrcReleasePedRandomSkinChoice(CPed* ped) {
    const auto it = g_pedRandomSkinIdx.find(ped);
    if (it == g_pedRandomSkinIdx.end())
        return;
    ReleasePedRandomSkinTrackedChoice(it->second);
    g_pedRandomSkinIdx.erase(it);
}

static void PrunePedRandomSkinMap() {
    for (auto it = g_pedRandomSkinIdx.begin(); it != g_pedRandomSkinIdx.end();) {
        if (OrcGetLivePedAtRef(it->second.pedRef) != it->first) {
            ReleasePedRandomSkinTrackedChoice(it->second);
            it = g_pedRandomSkinIdx.erase(it);
        } else {
            ++it;
        }
    }
}

static void ResetRandomSkinSelections() {
    g_pedRandomSkinIdx.clear();
    for (auto& entry : g_skinRandomPools) {
        SkinRandomPool& pool = entry.second;
        pool.shuffleBag.clear();
        pool.sequentialState = {};
        pool.noRepeatState = {};
        pool.trackedAssignments.clear();
    }
}

static void SyncRandomSkinSelectionSettings() {
    const bool enabled = g_enabled && g_skinRandomFromPools;
    if (g_skinRandomStateEnabled == enabled && g_skinRandomStatePickMode == g_skinRandomPickMode)
        return;
    ResetRandomSkinSelections();
    g_skinRandomStateEnabled = enabled;
    g_skinRandomStatePickMode = g_skinRandomPickMode;
}

void OrcSkinsPruneRandomSelections() {
    SyncRandomSkinSelectionSettings();
    if (g_pedRandomSkinIdx.empty()) return;
    static DWORD lastPrune = 0;
    const DWORD now = GetTickCount();
    if (now - lastPrune >= 500u) {
        lastPrune = now;
        PrunePedRandomSkinMap();
    }
}

static void PrepareSkinRandomPoolChoices(SkinRandomPool& pool) {
    if (!pool.choicesDirty && pool.choicesIncludeVanilla == g_skinRandomIncludeVanilla)
        return;
    pool.choicesDirty = false;
    pool.choicesIncludeVanilla = g_skinRandomIncludeVanilla;
    pool.choices.clear();
    pool.choices.reserve(pool.variants.size() + (g_skinRandomIncludeVanilla ? 1u : 0u));
    if (g_skinRandomIncludeVanilla)
        pool.choices.push_back(kSkinRandomVanillaChoice);
    for (int i = 0; i < static_cast<int>(pool.variants.size()); ++i) {
        if (IsValidSkinRandomChoice(pool, i))
            pool.choices.push_back(i);
    }
    pool.shuffleBag.clear();
}

static int PickSkinRandomVariant(SkinRandomPool& pool, int pedRef) {
    PrepareSkinRandomPoolChoices(pool);
    if (pool.choices.empty())
        return kSkinRandomInvalidChoice;

    if (g_skinRandomStatePickMode == ORC_RANDOM_PICK_SEQUENTIAL) {
        return OrcSequentialPickSticky(pool.sequentialState, pool.trackedAssignments,
            std::to_string(pedRef), pool.choices, kSkinRandomInvalidChoice);
    }
    if (g_skinRandomStatePickMode == ORC_RANDOM_PICK_RANDOM_NO_REPEAT) {
        return OrcRandomNoRepeatPickSticky(pool.noRepeatState, pool.trackedAssignments,
            std::to_string(pedRef), pool.choices, kSkinRandomInvalidChoice);
    }
    if (pool.shuffleBag.empty()) {
        pool.shuffleBag = pool.choices;
        OrcRandomNoRepeatShuffle(pool.shuffleBag);
    }
    const int choice = pool.shuffleBag.back();
    pool.shuffleBag.pop_back();
    return choice;
}

static bool ResolveRandomSkinForPedModel(CPed* ped, int modelId, CustomSkinCfg** outSkin) {
    SyncRandomSkinSelectionSettings();
    if (!g_skinRandomStateEnabled || !ped)
        return false;

    SkinRandomPool* pool = FindRandomPoolForModelId(modelId);
    auto it = g_pedRandomSkinIdx.find(ped);
    if (!pool && it == g_pedRandomSkinIdx.end())
        return false;

    const int pedRef = OrcSafeGetPedRef(ped);
    if (it != g_pedRandomSkinIdx.end() &&
        (it->second.pedRef != pedRef || it->second.modelId != modelId || !pool ||
         !IsValidSkinRandomChoice(*pool, it->second.variant))) {
        if (pool && it->second.modelId == modelId && it->second.variant >= 0 &&
            !IsValidSkinRandomChoice(*pool, it->second.variant)) {
            pool->choicesDirty = true;
        }
        OrcReleasePedRandomSkinChoice(ped);
        it = g_pedRandomSkinIdx.end();
    }
    if (!pool)
        return false;
    if (it == g_pedRandomSkinIdx.end()) {
        if (OrcGetLivePedAtRef(pedRef) != ped)
            return false;
        if (g_skinRandomStatePickMode != ORC_RANDOM_PICK_RANDOM)
            PrunePedRandomSkinMap();
        int pick = PickSkinRandomVariant(*pool, pedRef);
        // A different ped may have discovered a broken asset since this pool was built.
        if (pick != kSkinRandomInvalidChoice && !IsValidSkinRandomChoice(*pool, pick)) {
            ReleasePedRandomSkinTrackedChoice({pedRef, modelId, pick});
            pool->choicesDirty = true;
            pick = PickSkinRandomVariant(*pool, pedRef);
        }
        if (pick == kSkinRandomInvalidChoice)
            return false;
        it = g_pedRandomSkinIdx.emplace(ped, PedRandomSkinState{pedRef, modelId, pick}).first;
    }

    if (it->second.variant != kSkinRandomVanillaChoice)
        *outSkin = &pool->variants[static_cast<size_t>(it->second.variant)];
    return true;
}

static void EnsureCustomSkinNickLookup() {
    if (!g_customSkinLookupDirty) return;
    g_customSkinNickLookup.clear();
    for (int i = 0; i < (int)g_customSkins.size(); ++i) {
        const CustomSkinCfg& s = g_customSkins[(size_t)i];
        if (!s.bindToNick || s.nicknames.empty()) continue;
        for (const auto& nick : s.nicknames) {
            if (!nick.empty())
                g_customSkinNickLookup.emplace(nick, i);
        }
    }
    g_customSkinLookupDirty = false;
}

void OrcReleasePrivateTxdSlot(int txdSlot) {
    auto* pool = CTxdStore::ms_pTxdPool;
    if (!pool || !pool->m_pObjects || !pool->m_byteMap || txdSlot < 0 || txdSlot >= pool->m_nSize)
        return;
    const TxdDef* txd = pool->GetAt(txdSlot);
    if (!txd || !txd->m_wRefsCount)
        return;

    __try {
        if (CTxdStore::RemoveRefWithoutDelete(txdSlot)->m_wRefsCount == 0) {
            CTxdStore::RemoveTxd(txdSlot);
            CTxdStore::RemoveTxdSlot(txdSlot);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("skin: private TXD release SEH ex=0x%08X slot=%d", GetExceptionCode(), txdSlot);
    }
}

static void DestroyCustomSkinInstance(CustomSkinCfg& s) {
    if (s.rwObject)
        g_loadedCustomSkins.erase(&s);
    OrcDestroyRwObjectInstance(s.rwObject);
    OrcReleasePrivateTxdSlot(s.txdSlot);
    s.txdSlot = -1;
    s.retryLoadAt = 0;
}

void OrcSkinsPruneUnusedAssets() {
    if (g_loadedCustomSkins.empty())
        return;

    const uint32_t now = GetTickCount();
    static uint32_t lastPrune = 0;
    if (!g_skinTxdPoolFull && now - lastPrune < 2000)
        return;
    lastPrune = now;

    const uint32_t customIdleMs = g_skinTxdPoolFull ? 1000 : 30000;
    g_skinTxdPoolFull = false;
    auto* pool = CTxdStore::ms_pTxdPool;
    if (pool && pool->m_pObjects && pool->m_byteMap) {
        for (auto it = g_loadedCustomSkins.begin(); it != g_loadedCustomSkins.end();) {
            auto* skin = *it++;
            if (now - skin->lastUseAt < customIdleMs)
                continue;
            if (skin->txdSlot < 0 || skin->txdSlot >= pool->m_nSize)
                continue;
            const auto* txd = pool->GetAt(skin->txdSlot);
            // Native clones own a separate ref to the private dictionary.
            if (txd && txd->m_wRefsCount == 1)
                DestroyCustomSkinInstance(*skin);
        }
    }
}

static void ReleaseRandomPoolSkinInstances() {
    for (auto& entry : g_skinRandomPools) {
        for (auto& variant : entry.second.variants)
            DestroyCustomSkinInstance(variant);
    }
}

static void DestroyAllRandomPoolSkins() {
    ReleaseRandomPoolSkinInstances();
    g_pedRandomSkinIdx.clear();
    g_skinRandomPools.clear();
    g_skinRandomPoolsForUi.clear();
    g_skinRandomPoolModels = 0;
    g_skinRandomPoolVariants = 0;
}

static bool LoadSkinDictionary(int txdSlot, const char* path) {
    RwStream* stream = nullptr;
    bool loaded = false;
    __try {
        __try {
            stream = RwStreamOpen(rwSTREAMFILENAME, rwSTREAMREAD, const_cast<char*>(path));
            if (stream)
                loaded = CTxdStore::LoadTxd(txdSlot, stream);
        } __finally {
            if (stream)
                RwStreamClose(stream, nullptr);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("skin: TXD stream SEH ex=0x%08X path=%s", GetExceptionCode(), path);
    }
    return loaded;
}

static RpClump* ReadSkinClump(int txdSlot, const char* path) {
    RwStream* stream = nullptr;
    RpClump* clump = nullptr;
    RwTexDictionary* previous = RwTexDictionaryGetCurrent();
    __try {
        __try {
            CTxdStore::SetCurrentTxd(txdSlot);
            stream = RwStreamOpen(rwSTREAMFILENAME, rwSTREAMREAD, const_cast<char*>(path));
            if (stream && RwStreamFindChunk(stream, rwID_CLUMP, nullptr, nullptr))
                clump = RpClumpStreamRead(stream);
        } __finally {
            RwTexDictionarySetCurrent(previous);
            if (stream)
                RwStreamClose(stream, nullptr);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("skin: DFF stream SEH ex=0x%08X path=%s", GetExceptionCode(), path);
    }
    return clump;
}

static bool IsSkinLoadDeferred(uint32_t retryAt, uint32_t now) {
    return retryAt && static_cast<int32_t>(retryAt - now) > 0;
}

static unsigned NormalizeUnmodulatedSkinMaterials(RpClump* clump) {
    unsigned normalized = 0;
    RpClumpForAllAtomics(clump, [](RpAtomic* atomic, void* data) -> RpAtomic* {
        RpGeometry* geometry = atomic->geometry;
        if (!geometry || (geometry->flags & rpGEOMETRYMODULATEMATERIALCOLOR))
            return atomic;

        // Some replacement shaders multiply texture RGB even when modulation is disabled in the DFF.
        RpGeometryForAllMaterials(geometry, [](RpMaterial* material, void* count) -> RpMaterial* {
            auto& color = material->color;
            if (material->texture && material->texture->raster && color.red == 0 && color.green == 0 && color.blue == 0) {
                color.red = color.green = color.blue = 255;
                ++*static_cast<unsigned*>(count);
            }
            return material;
        }, data);
        return atomic;
    }, &normalized);
    return normalized;
}

bool OrcEnsureCustomSkinLoaded(CustomSkinCfg& s) {
    if (s.rwObject) {
        s.lastUseAt = GetTickCount();
        return true;
    }
    if (s.loadFailed)
        return false;

    const uint32_t now = GetTickCount();
    if (IsSkinLoadDeferred(s.retryLoadAt, now))
        return false;

    const auto fail = [&s](const char* reason, const char* path) {
        s.loadFailed = true;
        OrcLogError("skin \"%s\": %s (%s)", s.name.c_str(), reason, path);
        return false;
    };
    if (s.txdPath.empty())
        return fail("TXD missing", s.dffPath.c_str());

    auto* pool = CTxdStore::ms_pTxdPool;
    if (!pool || !pool->m_pObjects || !pool->m_byteMap)
        return false;
    // The stock AddTxdSlot dereferences its allocation when the pool is full.
    if (!pool->GetNoOfFreeSpaces()) {
        g_skinTxdPoolFull = true;
        s.retryLoadAt = now + 1000;
        OrcLogInfoThrottled(945u, 5000u, "skin: TXD pool full; deferred %s", s.name.c_str());
        return false;
    }

    // This slot belongs to the template and to any native clones referencing it.
    const int txdSlot = CTxdStore::AddTxdSlot("orcoutfit_skin");
    if (txdSlot < 0) {
        s.retryLoadAt = now + 1000;
        return false;
    }
    if (!LoadSkinDictionary(txdSlot, s.txdPath.c_str())) {
        CTxdStore::RemoveTxdSlot(txdSlot);
        return fail("LoadTxd failed", s.txdPath.c_str());
    }
    CTxdStore::AddRef(txdSlot);
    s.txdSlot = txdSlot;

    RpClump* clump = ReadSkinClump(txdSlot, s.dffPath.c_str());
    s.rwObject = reinterpret_cast<RwObject*>(clump);
    if (!clump || !RpClumpGetFrame(clump)) {
        DestroyCustomSkinInstance(s);
        return fail("DFF clump load failed", s.dffPath.c_str());
    }
    if (const char* reason = OrcSkinNativeValidateTemplate(clump, true)) {
        DestroyCustomSkinInstance(s);
        return fail(reason, s.dffPath.c_str());
    }
    if (const unsigned normalized = NormalizeUnmodulatedSkinMaterials(clump))
        OrcLogInfo("skin \"%s\": neutralized black RGB on %u unmodulated textured materials", s.name.c_str(), normalized);
    s.retryLoadAt = 0;
    s.lastUseAt = now;
    g_loadedCustomSkins.insert(&s);
    OrcLogInfo("skin \"%s\": clump loaded", s.name.c_str());
    return true;
}

static bool LoadSkinCfgFromIni(CustomSkinCfg& s) {
    const OrcIniDocument* doc = OrcIniCacheGet(s.iniPath.c_str());
    if (!doc || !doc->IsLoaded()) {
        if (GetFileAttributesA(s.iniPath.c_str()) == INVALID_FILE_ATTRIBUTES && IsMissingSkinPath(GetLastError())) {
            CreateDefaultSkinIniIfMissing(s.iniPath);
            return true;
        }
        OrcLogError("custom skin: cannot read bindings from %s", s.iniPath.c_str());
        return false;
    }
    s.bindToNick = doc->GetInt("NickBinding", "Enabled", 0) != 0;
    s.nickListCsv = doc->GetString("NickBinding", "Nicks", "");
    s.nicknames = ParseNickCsv(s.nickListCsv);
    return true;
}

bool SaveSkinCfgToIni(const CustomSkinCfg& s) {
    if (s.iniPath.empty()) return false;
    const std::vector<OrcIniValue> values = {
        {"NickBinding", "Enabled", s.bindToNick ? "1" : "0"},
        {"NickBinding", "Nicks", s.nickListCsv},
    };
    if (!OrcIniWriteValues(s.iniPath.c_str(), kCustomSkinIniHeader, values)) {
        OrcLogError("SaveSkinCfgToIni: cannot write %s", s.iniPath.c_str());
        return false;
    }
    OrcIniCacheInvalidatePath(s.iniPath.c_str());
    InvalidateCustomSkinLookupCache();
    return true;
}

static bool g_standardSkinLookupDirty = true;
static std::unordered_map<std::string, int> g_standardSkinNickLookup;

void InvalidateStandardSkinLookupCache() {
    g_standardSkinLookupDirty = true;
    g_standardSkinNickLookup.clear();
}

static std::string StandardSkinsIniPath() {
    return OrcJoinPath(std::string(g_gameSkinDir), "StandardSkins.ini");
}

static std::string StandardSkinIniSection(const char* dffName) {
    return std::string("Skin.") + (dffName ? dffName : "");
}

StandardSkinCfg* OrcGetStandardSkinCfgByModelId(int modelId, bool createIfMissing) {
    for (auto& s : g_standardSkins) {
        if (s.modelId == modelId)
            return OrcIsValidStandardSkinModel(modelId) ? &s : nullptr;
    }
    if (!createIfMissing || !OrcIsValidStandardSkinModel(modelId))
        return nullptr;
    const char* dff = OrcTryGetPedModelNameById(modelId);
    if (!dff || !dff[0])
        return nullptr;
    StandardSkinCfg s;
    s.modelId = modelId;
    s.dffName = dff;
    g_standardSkins.push_back(std::move(s));
    return &g_standardSkins.back();
}

static bool IsMissingSkinPath(DWORD error) {
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

OrcStandardSkinsLoadResult LoadStandardSkinsFromIni() {
    const std::string path = StandardSkinsIniPath();
    OrcIniCacheInvalidatePath(path.c_str());
    const DWORD attributes = GetFileAttributesA(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES && IsMissingSkinPath(GetLastError())) {
        g_standardSkins.clear();
        g_uiStdSkinEditModelId = -1;
        InvalidateStandardSkinLookupCache();
        OrcLogInfo("standard skins: binding file missing: %s", path.c_str());
        return OrcStandardSkinsLoadResult::Missing;
    }

    const OrcIniDocument* pdoc = OrcIniCacheGet(path.c_str());
    if (!pdoc || !pdoc->IsLoaded()) {
        OrcLogError("standard skins: cannot read bindings from %s", path.c_str());
        return OrcStandardSkinsLoadResult::Failed;
    }
    const OrcIniDocument& doc = *pdoc;
    std::vector<StandardSkinCfg> skins;

    const std::string entriesStr = doc.GetString("StandardSkins", "Entries", "");
    std::unordered_set<std::string> seen;
    for (const std::string& token : ParseCsvTokens(entriesStr.c_str())) {
        const std::string dff = TrimAscii(token);
        if (dff.empty()) continue;
        const std::string dffLower = ToLowerAscii(dff);
        if (!seen.insert(dffLower).second) continue;

        const std::string sec = StandardSkinIniSection(dff.c_str());
        int modelId = doc.GetInt(sec.c_str(), "ModelId", -1);
        const char* modelDff = OrcTryGetPedModelNameById(modelId);
        if (!modelDff || ToLowerAscii(modelDff) != dffLower || !OrcIsValidStandardSkinModel(modelId)) {
            modelId = -1;
            for (int id = 0; id < static_cast<int>(g_pedModelNameById.size()); ++id) {
                if (ToLowerAscii(g_pedModelNameById[static_cast<size_t>(id)]) == dffLower &&
                    OrcIsValidStandardSkinModel(id)) {
                    modelId = id;
                    break;
                }
            }
            if (modelId < 0) {
                OrcLogInfo("standard skin: configured DFF unavailable: %s", dff.c_str());
                continue;
            }
            modelDff = OrcTryGetPedModelNameById(modelId);
        }

        StandardSkinCfg cfg;
        cfg.modelId = modelId;
        cfg.dffName = modelDff;
        cfg.bindToNick = doc.GetInt(sec.c_str(), "Enabled", 0) != 0;
        cfg.nickListCsv = doc.GetString(sec.c_str(), "Nicks", "");
        cfg.nicknames = ParseNickCsv(cfg.nickListCsv);
        skins.push_back(std::move(cfg));
    }
    g_standardSkins = std::move(skins);
    g_uiStdSkinEditModelId = -1;
    InvalidateStandardSkinLookupCache();
    OrcLogInfo("LoadStandardSkinsFromIni: %zu entries from %s", g_standardSkins.size(), path.c_str());
    return OrcStandardSkinsLoadResult::Loaded;
}

static void EnsureStandardSkinNickLookup() {
    if (!g_standardSkinLookupDirty) return;
    g_standardSkinNickLookup.clear();
    for (const auto& s : g_standardSkins) {
        if (!OrcIsValidStandardSkinModel(s.modelId)) continue;
        if (!s.bindToNick || s.nicknames.empty()) continue;
        for (const auto& nick : s.nicknames) {
            if (!nick.empty())
                g_standardSkinNickLookup.emplace(nick, s.modelId);
        }
    }
    g_standardSkinLookupDirty = false;
}

static void AddIniValue(std::vector<OrcIniValue>& values, const char* section, const char* key, const char* value) {
    OrcIniValue v;
    v.section = section ? section : "";
    v.key = key ? key : "";
    v.value = value ? value : "";
    values.push_back(std::move(v));
}

static void AddIniInt(std::vector<OrcIniValue>& values, const char* section, const char* key, int value) {
    char buf[32];
    _snprintf_s(buf, _TRUNCATE, "%d", value);
    AddIniValue(values, section, key, buf);
}

bool SaveStandardSkinCfgToIni(const StandardSkinCfg& s) {
    if (s.modelId < 0 || s.dffName.empty()) return false;
    if (!OrcIsValidStandardSkinModel(s.modelId)) return false;
    const std::string path = StandardSkinsIniPath();

    OrcIniCacheInvalidatePath(path.c_str());
    const OrcIniDocument* doc = OrcIniCacheGet(path.c_str());
    if (!doc && (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES || !IsMissingSkinPath(GetLastError()))) {
        OrcLogError("SaveStandardSkinCfgToIni: cannot read existing bindings from %s", path.c_str());
        return false;
    }
    const std::string entriesBuf = doc ? doc->GetString("StandardSkins", "Entries", "") : std::string{};
    std::vector<std::string> entries = ParseCsvTokens(entriesBuf.c_str());
    const std::string wantLower = ToLowerAscii(s.dffName);
    bool found = false;
    for (std::string& entry : entries) {
        if (ToLowerAscii(TrimAscii(entry)) == wantLower) {
            entry = s.dffName;
            found = true;
            break;
        }
    }
    if (!found)
        entries.push_back(s.dffName);

    std::string entriesCsv;
    for (const std::string& entry : entries) {
        const std::string trimmed = TrimAscii(entry);
        if (trimmed.empty()) continue;
        if (!entriesCsv.empty()) entriesCsv += ",";
        entriesCsv += trimmed;
    }

    const std::string sec = StandardSkinIniSection(s.dffName.c_str());
    std::vector<OrcIniValue> values;
    AddIniValue(values, "StandardSkins", "Entries", entriesCsv.c_str());
    AddIniInt(values, sec.c_str(), "ModelId", s.modelId);
    AddIniInt(values, sec.c_str(), "Enabled", s.bindToNick ? 1 : 0);
    AddIniValue(values, sec.c_str(), "Nicks", s.nickListCsv.c_str());
    if (!OrcIniWriteValues(path.c_str(), "; OrcOutFit standard game skin config.\n\n", values)) {
        OrcLogError("SaveStandardSkinCfgToIni: cannot write %s", path.c_str());
        return false;
    }
    OrcIniCacheInvalidatePath(path.c_str());
    InvalidateStandardSkinLookupCache();
    return true;
}

void OrcAppendSkinFeatureIniValues(std::vector<OrcIniValue>& values) {
    AddIniInt(values, "Features", "SkinMode", g_skinModeEnabled ? 1 : 0);
    AddIniInt(values, "Features", "SkinNickMode", g_skinNickMode ? 1 : 0);
    AddIniInt(values, "Features", "SkinLocalPreferSelected", g_skinLocalPreferSelected ? 1 : 0);
    AddIniInt(values, "Features", "SkinTextureRemap", g_skinTextureRemapEnabled ? 1 : 0);
    AddIniInt(values, "Features", "SkinTextureRemapNickMode", g_skinTextureRemapNickMode ? 1 : 0);
    AddIniInt(values, "Features", "SkinTextureRemapAutoNickMode", g_skinTextureRemapAutoNickMode ? 1 : 0);
    AddIniInt(values, "Features", "SkinTextureRemapRandomMode", g_skinTextureRemapRandomMode);
    AddIniValue(values, "Features", "SkinTextureRemapPickMode", SkinRandomPickModeToIni(g_skinTextureRemapPickMode));
}

void OrcAppendSkinModeIniValues(std::vector<OrcIniValue>& values) {
    AddIniValue(values, "SkinMode", "Selected", g_skinSelectedName.c_str());
    AddIniValue(values, "SkinMode", "SelectedSource", g_skinSelectedSource == SKIN_SELECTED_STANDARD ? "standard" : "custom");
    AddIniInt(values, "SkinMode", "StandardSelected", g_standardSkinSelectedModelId);
    AddIniInt(values, "SkinMode", "RandomFromPools", g_skinRandomFromPools ? 1 : 0);
    AddIniInt(values, "SkinMode", "SkinRandomIncludeVanilla", g_skinRandomIncludeVanilla ? 1 : 0);
    AddIniValue(values, "SkinMode", "RandomPickMode", SkinRandomPickModeToIni(g_skinRandomPickMode));
}

struct SkinFolderFiles {
    std::vector<std::string> dffs;
    std::unordered_map<std::string, std::string> txdsByBasename;
    size_t txdCount = 0;
    DWORD readError = ERROR_SUCCESS;

    std::string FindTxd(const std::string& dir, const std::string& basename) const {
        const auto it = txdsByBasename.find(ToLowerAscii(basename));
        if (it != txdsByBasename.end())
            return OrcJoinPath(dir, it->second);
        if (txdCount == 1)
            return OrcJoinPath(dir, txdsByBasename.begin()->second);
        return {};
    }
};

static SkinFolderFiles ReadSkinFolderFiles(const std::string& dir) {
    SkinFolderFiles files;
    WIN32_FIND_DATAA data{};
    const HANDLE handle = FindFirstFileA(OrcJoinPath(dir, "*").c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND)
            files.readError = error;
        return files;
    }

    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        std::string name = data.cFileName;
        const std::string ext = OrcLowerExt(name);
        if (ext == ".dff") {
            files.dffs.push_back(std::move(name));
        } else if (ext == ".txd") {
            std::string key = ToLowerAscii(OrcBaseNameNoExt(name));
            files.txdsByBasename.emplace(std::move(key), std::move(name));
            ++files.txdCount;
        }
    } while (FindNextFileA(handle, &data));
    const DWORD error = GetLastError();
    FindClose(handle);
    if (error != ERROR_NO_MORE_FILES)
        files.readError = error;
    std::sort(files.dffs.begin(), files.dffs.end(), [](const std::string& a, const std::string& b) {
        constexpr size_t extensionSize = 4; // ".dff"
        const int compared = _strnicmp(a.c_str(), b.c_str(), std::min(a.size(), b.size()) - extensionSize);
        if (compared != 0)
            return compared < 0;
        if (a.size() != b.size())
            return a.size() < b.size();
        return a < b;
    });
    return files;
}

static bool ReadRandomSkinPools(const std::string& randomDir,
    std::unordered_map<int, SkinRandomPool>& pools, int& variants) {
    WIN32_FIND_DATAA fd{};
    const HANDLE handle = FindFirstFileA(OrcJoinPath(randomDir, "*").c_str(), &fd);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        if (IsMissingSkinPath(error)) {
            const DWORD attributes = GetFileAttributesA(randomDir.c_str());
            if ((attributes == INVALID_FILE_ATTRIBUTES && IsMissingSkinPath(GetLastError())) ||
                (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)))
                return true;
        }
        OrcLogError("random skins: cannot open %s (Win32 %lu)", randomDir.c_str(), error);
        return false;
    }

    std::unordered_map<std::string, int> modelIdsByDff;
    for (int id = 0; id < static_cast<int>(g_pedModelNameById.size()); ++id) {
        const std::string& dff = g_pedModelNameById[static_cast<size_t>(id)];
        if (!dff.empty() && OrcIsValidStandardSkinModel(id))
            modelIdsByDff.emplace(ToLowerAscii(dff), id);
    }

    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            continue;
        const std::string folder = fd.cFileName;
        const auto model = modelIdsByDff.find(ToLowerAscii(folder));
        if (model == modelIdsByDff.end())
            continue;

        const std::string poolDir = OrcJoinPath(randomDir, folder);
        const SkinFolderFiles files = ReadSkinFolderFiles(poolDir);
        if (files.readError != ERROR_SUCCESS) {
            FindClose(handle);
            OrcLogError("random skins: cannot read %s (Win32 %lu)", poolDir.c_str(), files.readError);
            return false;
        }
        if (files.dffs.empty())
            continue;

        SkinRandomPool& pool = pools[model->second];
        pool.folderName = folder;
        pool.variants.reserve(files.dffs.size());
        for (const auto& name : files.dffs) {
            const std::string base = OrcBaseNameNoExt(name);
            CustomSkinCfg skin;
            skin.name = folder + "/" + base;
            skin.dffPath = OrcJoinPath(poolDir, name);
            skin.txdPath = files.FindTxd(poolDir, base);
            skin.remapKey = base;
            skin.remapFallbackKey = folder;
            pool.variants.push_back(std::move(skin));
        }
        variants += static_cast<int>(files.dffs.size());
    } while (FindNextFileA(handle, &fd));
    const DWORD error = GetLastError();
    FindClose(handle);
    if (error == ERROR_NO_MORE_FILES)
        return true;
    OrcLogError("random skins: cannot enumerate %s (Win32 %lu)", randomDir.c_str(), error);
    return false;
}

static void PreserveRandomSkinSelections(std::unordered_map<int, SkinRandomPool>& pools) {
    SyncRandomSkinSelectionSettings();
    for (auto it = g_pedRandomSkinIdx.begin(); it != g_pedRandomSkinIdx.end();) {
        PedRandomSkinState& state = it->second;
        auto next = pools.find(state.modelId);
        CPed* ped = OrcGetLivePedAtRef(state.pedRef);
        if (!ped || ped != it->first || ped->m_nModelIndex != state.modelId || next == pools.end()) {
            it = g_pedRandomSkinIdx.erase(it);
            continue;
        }

        SkinRandomPool& pool = next->second;
        if (state.variant >= 0) {
            const auto previous = g_skinRandomPools.find(state.modelId);
            if (previous == g_skinRandomPools.end()
                || static_cast<std::size_t>(state.variant) >= previous->second.variants.size()) {
                it = g_pedRandomSkinIdx.erase(it);
                continue;
            }
            const std::string& name = previous->second.variants[static_cast<size_t>(state.variant)].name;
            const auto match = std::find_if(pool.variants.begin(), pool.variants.end(), [&](const CustomSkinCfg& variant) {
                return _stricmp(variant.name.c_str(), name.c_str()) == 0;
            });
            state.variant = static_cast<int>(match - pool.variants.begin());
        }
        if (!IsValidSkinRandomChoice(pool, state.variant)) {
            it = g_pedRandomSkinIdx.erase(it);
            continue;
        }

        if (g_skinRandomStatePickMode != ORC_RANDOM_PICK_RANDOM) {
            const std::string key = std::to_string(state.pedRef);
            pool.trackedAssignments.emplace(key, state.variant);
            if (g_skinRandomStatePickMode == ORC_RANDOM_PICK_SEQUENTIAL)
                pool.sequentialState.activeChoiceKeys.insert(key);
            else
                pool.noRepeatState.activeChoiceKeys.insert(key);
        }
        ++it;
    }
}

static bool DiscoverRandomSkinPools() {
    const std::string dir = OrcJoinPath(g_gameSkinDir, "Random");
    std::unordered_map<int, SkinRandomPool> pools;
    int variants = 0;
    if (!ReadRandomSkinPools(dir, pools, variants))
        return false;

    std::vector<SkinRandomPoolInfo> skinList;
    skinList.reserve(pools.size());
    for (const auto& entry : pools) {
        SkinRandomPoolInfo info;
        info.dffName = entry.second.folderName;
        info.modelId = entry.first;
        info.variants = static_cast<int>(entry.second.variants.size());
        skinList.push_back(std::move(info));
    }
    std::sort(skinList.begin(), skinList.end(), [](const SkinRandomPoolInfo& a, const SkinRandomPoolInfo& b) {
        return a.modelId < b.modelId;
    });

    PreserveRandomSkinSelections(pools);
    ReleaseRandomPoolSkinInstances();
    g_skinRandomPools.swap(pools);
    g_skinRandomPoolsForUi.swap(skinList);
    g_skinRandomPoolModels = static_cast<int>(g_skinRandomPools.size());
    g_skinRandomPoolVariants = variants;
    OrcLogInfo("DiscoverRandomSkinPools: %d pools, %d variants, %zu retained selections in %s",
               g_skinRandomPoolModels, g_skinRandomPoolVariants, g_pedRandomSkinIdx.size(), dir.c_str());
    return true;
}

bool OrcRescanRandomSkinPools() {
    if (!DiscoverRandomSkinPools())
        return false;
    OrcSkinNativeOnSkinAssetsReleased();
    OrcTextureRemapInvalidateStates();
    OrcTextureRemapRefreshAdditionalTxds();
    return true;
}

bool DiscoverCustomSkins() {
    const std::string dir = g_gameSkinDir;
    const DWORD attributes = GetFileAttributesA(dir.c_str());
    const DWORD attributeError = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
    SkinFolderFiles files;
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        if (!IsMissingSkinPath(attributeError)) {
            OrcLogError("custom skins: cannot open %s (Win32 %lu)", dir.c_str(), attributeError);
            return false;
        }
    } else {
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            OrcLogError("custom skins: path is not a directory: %s", dir.c_str());
            return false;
        }
        files = ReadSkinFolderFiles(dir);
        if (files.readError != ERROR_SUCCESS) {
            OrcLogError("custom skins: cannot enumerate %s (Win32 %lu)", dir.c_str(), files.readError);
            return false;
        }
    }

    for (const auto& skin : g_customSkins)
        OrcIniCacheInvalidatePath(skin.iniPath.c_str());

    bool bindingsLoaded = true;
    const std::string selected = ToLowerAscii(g_skinSelectedName);
    int selectedIdx = 0;
    std::vector<CustomSkinCfg> skins;
    skins.reserve(files.dffs.size());
    for (const auto& name : files.dffs) {
        const std::string base = OrcBaseNameNoExt(name);
        CustomSkinCfg skin;
        skin.name = base;
        skin.dffPath = OrcJoinPath(dir, name);
        skin.txdPath = files.FindTxd(dir, base);
        skin.iniPath = OrcJoinPath(dir, base + ".ini");
        skin.remapKey = base;
        if (!LoadSkinCfgFromIni(skin)) {
            bindingsLoaded = false;
            const auto previous = std::find_if(g_customSkins.begin(), g_customSkins.end(), [&](const CustomSkinCfg& old) {
                return _stricmp(old.iniPath.c_str(), skin.iniPath.c_str()) == 0;
            });
            if (previous != g_customSkins.end()) {
                skin.bindToNick = previous->bindToNick;
                skin.nickListCsv = previous->nickListCsv;
                skin.nicknames = previous->nicknames;
            }
        }
        if (ToLowerAscii(base) == selected)
            selectedIdx = static_cast<int>(skins.size());
        skins.push_back(std::move(skin));
    }

    OrcTextureRemapInvalidateStates();
    OrcTextureRemapRefreshAdditionalTxds();
    OrcSkinNativeOnSkinAssetsReleased();
    for (auto& skin : g_customSkins)
        DestroyCustomSkinInstance(skin);

    g_customSkins.swap(skins);
    g_selectedSkinCacheIdx = -1;
    g_selectedSkinCacheName.clear();
    InvalidateCustomSkinLookupCache();
    g_uiSkinIdx = selectedIdx;
    g_uiSkinEditIdx = -1;
    OrcLogInfo("DiscoverCustomSkins: %zu skins in %s", g_customSkins.size(), g_gameSkinDir);
    const bool poolsLoaded = DiscoverRandomSkinPools();
    return bindingsLoaded && poolsLoaded;
}

const std::vector<SkinRandomPoolInfo>& OrcGetRandomSkinPools() {
    return g_skinRandomPoolsForUi;
}

// OrcCollectPedSkins вынесена в orc_ped_index.cpp.

// Skin preview tab/renderer removed.

static CustomSkinCfg* GetSelectedSkin() {
    if (g_customSkins.empty())
        return nullptr;
    if (g_skinSelectedName.empty())
        return &g_customSkins.front();

    if (g_selectedSkinCacheName != g_skinSelectedName) {
        g_selectedSkinCacheName = g_skinSelectedName;
        g_selectedSkinCacheIdx = -1;
        const std::string want = ToLowerAscii(g_skinSelectedName);
        for (int i = 0; i < static_cast<int>(g_customSkins.size()); ++i) {
            if (ToLowerAscii(g_customSkins[static_cast<size_t>(i)].name) == want) {
                g_selectedSkinCacheIdx = i;
                break;
            }
        }
    }
    return g_selectedSkinCacheIdx < 0 ? nullptr : &g_customSkins[static_cast<size_t>(g_selectedSkinCacheIdx)];
}


static CustomSkinCfg* FindNickSkin(const std::string& nickLower) {
    if (nickLower.empty()) return nullptr;
    EnsureCustomSkinNickLookup();
    const auto it = g_customSkinNickLookup.find(nickLower);
    if (it == g_customSkinNickLookup.end()) return nullptr;
    return &g_customSkins[static_cast<size_t>(it->second)];
}

static StandardSkinCfg* FindNickStandardSkin(const std::string& nickLower) {
    if (nickLower.empty()) return nullptr;
    EnsureStandardSkinNickLookup();
    const auto it = g_standardSkinNickLookup.find(nickLower);
    return it == g_standardSkinNickLookup.end() ? nullptr : OrcGetStandardSkinCfgByModelId(it->second, false);
}

static int GetSelectedStandardSkinModelId() {
    if (g_standardSkinSelectedModelId >= 0)
        return g_standardSkinSelectedModelId;
    for (int id = 0; id < static_cast<int>(g_pedModelNameById.size()); ++id) {
        if (!g_pedModelNameById[static_cast<size_t>(id)].empty() && OrcIsValidStandardSkinModel(id))
            return id;
    }
    return -1;
}

static StandardSkinCfg* GetSelectedStandardSkin() {
    return OrcGetStandardSkinCfgByModelId(GetSelectedStandardSkinModelId(), true);
}

const char* OrcGetSelectedManualSkinDffName() {
    if (g_skinSelectedSource == SKIN_SELECTED_CUSTOM) {
        const auto* skin = GetSelectedSkin();
        return skin ? skin->name.c_str() : nullptr;
    }
    const int modelId = GetSelectedStandardSkinModelId();
    return OrcIsValidStandardSkinModel(modelId) ? OrcTryGetPedModelNameById(modelId) : nullptr;
}

OrcResolvedPedSkin OrcResolveSkinForPed(CPed* ped, CPlayerPed* localPlayer) {
    OrcResolvedPedSkin result;
    if (!ped) return result;
    result.isLocalPed = ped == localPlayer;
    if (!g_skinModeEnabled) return result;

    if (g_skinNickMode && samp_bridge::IsSampBuildKnown()) {
        // Avoid a player-pool lookup per ped when there are no nick bindings.
        EnsureCustomSkinNickLookup();
        EnsureStandardSkinNickLookup();
        if (!g_customSkinNickLookup.empty() || !g_standardSkinNickLookup.empty()) {
            char nick[32] = {};
            bool isLocalBySamp = false;
            if (samp_bridge::GetPedNickname(ped, nick, sizeof(nick), &isLocalBySamp)) {
                result.isLocalPed = result.isLocalPed || isLocalBySamp;
                const std::string nickLower = ToLowerAscii(nick);
                result.custom = FindNickSkin(nickLower);
                if (result.custom)
                    return result;
                result.standard = FindNickStandardSkin(nickLower);
                if (result.standard)
                    return result;
            } else {
                result.retryNickLookup = !result.isLocalPed;
            }
        }
    }

    if (result.isLocalPed && g_skinLocalPreferSelected) {
        if (g_skinSelectedSource == SKIN_SELECTED_CUSTOM)
            result.custom = GetSelectedSkin();
        else
            result.standard = GetSelectedStandardSkin();
    }
    return result;
}

OrcResolvedPedSkin OrcResolveSkinForPedModel(CPed* ped, CPlayerPed* localPlayer, int baseModelId) {
    OrcResolvedPedSkin result = OrcResolveSkinForPed(ped, localPlayer);
    if (!result.custom && !result.standard)
        result.fromRandomPool = ResolveRandomSkinForPedModel(ped, baseModelId, &result.custom);
    return result;
}

void OrcSkinsReleaseAssets() {
    OrcSkinNativeOnSkinAssetsReleased();
    for (auto& s : g_customSkins) DestroyCustomSkinInstance(s);
    ReleaseRandomPoolSkinInstances();
    ResetRandomSkinSelections();
}

void OrcSkinsShutdown() {
    OrcSkinNativeShutdown();
    for (auto& s : g_customSkins) DestroyCustomSkinInstance(s);
    DestroyAllRandomPoolSkins();
}
