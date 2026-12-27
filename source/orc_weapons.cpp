#include "orc_weapons.h"

#include "plugin.h"
#include "CWeaponInfo.h"
#include "CModelInfo.h"
#include "eWeaponType.h"

#include "orc_log.h"
#include "orc_weapon_metadata_cache.h"

#include "external/MinHook/include/MinHook.h"

#include <cstring>

static std::vector<int> g_weaponDatModelId;
std::vector<std::string> g_weaponDatIdeName;
static std::vector<std::string> g_weaponObjectDffByModelId;
static OrcWeaponModelTypeCache g_weaponModelTypeCache;

namespace {

bool g_weaponDatHookInstalled = false;
int(__cdecl* g_LoadWeaponObject_Orig)(const char* line) = nullptr;

static void StoreWeaponObjectDffByModelId(int modelId, const char* dffName) {
    if (modelId <= 0 || modelId >= CModelInfo::ms_modelInfoCount || !dffName || !dffName[0])
        return;
    if ((int)g_weaponObjectDffByModelId.size() <= modelId)
        g_weaponObjectDffByModelId.resize(modelId + 1);
    g_weaponObjectDffByModelId[(size_t)modelId] = dffName;
}

// LoadWeaponObject provides the DFF name and the loaded model ID. Type and skill
// live in weapon.dat, so this hook never enumerates CWeaponInfo entries.
int __cdecl LoadWeaponObject_Detour(const char* line) {
    const int modelId = g_LoadWeaponObject_Orig ? g_LoadWeaponObject_Orig(line) : 0;
    if (!line || modelId <= 0)
        return modelId;

    const char* modelToken = line + std::strspn(line, " \t");
    const char* separator = std::strpbrk(modelToken, " \t,");
    if (!separator)
        return modelId;
    const char* name = separator + std::strspn(separator, " \t,");
    const size_t length = std::strcspn(name, " \t,\r\n");
    char dff[96]{};
    if (length == 0 || length >= sizeof(dff))
        return modelId;
    std::memcpy(dff, name, length);
    StoreWeaponObjectDffByModelId(modelId, dff);

    int wt = static_cast<int>(CWeaponInfo::FindWeaponType(dff));
    if (wt <= 0) {
        for (char* c = dff; *c; ++c) {
            if (*c >= 'a' && *c <= 'z')
                *c = static_cast<char>(*c - 'a' + 'A');
        }
        wt = static_cast<int>(CWeaponInfo::FindWeaponType(dff));
    }
    if (wt > 0 && wt <= 255)
        OrcWeaponsMapLoadedModelIdToType(wt, modelId);
    return modelId;
}

} // namespace

const char* OrcTryGetWeaponObjectDffNameByModelId(int modelId) {
    if (modelId <= 0 || modelId >= (int)g_weaponObjectDffByModelId.size())
        return nullptr;
    const std::string& dff = g_weaponObjectDffByModelId[(size_t)modelId];
    return dff.empty() ? nullptr : dff.c_str();
}

void OrcWeaponsMapLoadedModelIdToType(int wt, int modelId) {
    if (wt <= 0 || wt > 255 || modelId <= 0 || modelId >= CModelInfo::ms_modelInfoCount)
        return;
    if ((int)g_weaponDatModelId.size() <= wt)
        g_weaponDatModelId.resize(wt + 1, 0);
    if ((int)g_weaponDatIdeName.size() <= wt)
        g_weaponDatIdeName.resize(wt + 1);

    g_weaponDatModelId[(size_t)wt] = modelId;

    const char* dff = OrcTryGetWeaponObjectDffNameByModelId(modelId);
    g_weaponDatIdeName[static_cast<size_t>(wt)] = dff ? dff : "";
}

OrcWeaponModelIds OrcWeaponsReadLoadedModelIds(int wt) {
    if (wt <= 0 || wt > 255)
        return {};
    const int ideModel = wt < static_cast<int>(g_weaponDatModelId.size()) ? g_weaponDatModelId[wt] : 0;
    const bool vanilla = OrcWeaponTypeCanUseVanillaInfoContract(wt, WEAPONTYPE_PARACHUTE);
    if (!vanilla && (ideModel <= 0 || wt <= WEAPONTYPE_ARMOUR))
        return {ideModel, 0};

    // aWeaponInfo entries beyond the base weapon types are skill variants.
    // Only IDs explicitly resolved via FindWeaponType can reach a mod's extended table.
    __try {
        const CWeaponInfo* info = vanilla
            ? &aWeaponInfo[wt]
            : CWeaponInfo::GetWeaponInfo(static_cast<eWeaponType>(wt), 1);
        if (info) {
            return {
                info->m_nModelId > 0 ? info->m_nModelId : ideModel,
                info->m_nModelId2 > 0 ? info->m_nModelId2 : 0
            };
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("weapon model data: wt=%d IDE model=%d SEH ex=0x%08X", wt, ideModel, GetExceptionCode());
    }
    return {ideModel, 0};
}

std::size_t OrcWeaponsRebuildRuntimeModelCache(const std::vector<int>& availableTypes,
    const std::vector<int>& primaryModelIds,
    const std::vector<int>& secondaryModelIds) {
    g_weaponModelTypeCache.Rebuild(availableTypes, primaryModelIds, secondaryModelIds);
    return g_weaponModelTypeCache.Size();
}

int OrcWeaponsFindCachedTypeByModelId(int modelId) {
    return g_weaponModelTypeCache.FindType(modelId);
}

void OrcWeaponsEnsureWeaponDatHookInstalled() {
    if (g_weaponDatHookInstalled) return;
    if (g_weaponDatModelId.empty()) g_weaponDatModelId.assign(256 + 1, 0);
    if (g_weaponDatIdeName.empty()) g_weaponDatIdeName.assign(256 + 1, {});
    if (g_weaponObjectDffByModelId.empty()) g_weaponObjectDffByModelId.assign(512, {});

    MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
        OrcLogError("LoadWeaponObject hook: MH_Initialize -> %s", MH_StatusToString(st));
        return;
    }
    void* target = reinterpret_cast<void*>(0x5B3FB0);
    st = MH_CreateHook(target, reinterpret_cast<void*>(&LoadWeaponObject_Detour),
        reinterpret_cast<void**>(&g_LoadWeaponObject_Orig));
    if (st != MH_OK && (st != MH_ERROR_ALREADY_CREATED || !g_LoadWeaponObject_Orig)) {
        OrcLogError("LoadWeaponObject hook: MH_CreateHook -> %s", MH_StatusToString(st));
        return;
    }
    st = MH_EnableHook(target);
    if (st != MH_OK && st != MH_ERROR_ENABLED) {
        const MH_STATUS removed = MH_RemoveHook(target);
        if (removed == MH_OK || removed == MH_ERROR_NOT_CREATED) g_LoadWeaponObject_Orig = nullptr;
        OrcLogError("LoadWeaponObject hook: MH_EnableHook -> %s", MH_StatusToString(st));
        return;
    }
    g_weaponDatHookInstalled = true;
    OrcLogInfo("LoadWeaponObject hook installed (0x5B3FB0)");
}
