#pragma once

#include <cstddef>
#include <string>
#include <vector>

// DFF names captured from weapon IDE and mapped to the loaded weapon data.
extern std::vector<std::string> g_weaponDatIdeName;

struct OrcWeaponModelIds {
    int primary = 0;
    int secondary = 0;
};

void OrcWeaponsEnsureWeaponDatHookInstalled();
const char* OrcTryGetWeaponObjectDffNameByModelId(int modelId);
void OrcWeaponsMapLoadedModelIdToType(int wt, int modelId);
OrcWeaponModelIds OrcWeaponsReadLoadedModelIds(int wt);
/// Build once after weapon.dat/IDE discovery. The live render path only reads this cache.
std::size_t OrcWeaponsRebuildRuntimeModelCache(const std::vector<int>& availableTypes,
    const std::vector<int>& primaryModelIds,
    const std::vector<int>& secondaryModelIds);
int OrcWeaponsFindCachedTypeByModelId(int modelId);
