#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "orc_ini_document.h"
#include "orc_types.h"

/// Собрать пресет скина из уже распарсенного INI (без RW/D3D/ImGui).
void OrcBuildWeaponSkinPresetFromIniDocument(
    const OrcIniDocument& doc,
    const std::vector<WeaponCfg>& baseCfg1,
    const std::vector<WeaponCfg>& baseCfg2,
    std::vector<WeaponCfg>& outW1,
    std::vector<WeaponCfg>& outW2,
    std::vector<HeldWeaponPoseCfg>& outH1,
    std::vector<HeldWeaponPoseCfg>& outH2,
    HeldWeaponCustomOverridesByWeapon* outCustomH1 = nullptr,
    HeldWeaponCustomOverridesByWeapon* outCustomH2 = nullptr);

enum class OrcWeaponSkinPresetLoadStatus { Loaded, Missing, Unreadable };

struct OrcWeaponSkinPresetLoaded {
    std::string skinKey;
    uint64_t writeTicks = 0;
    OrcWeaponSkinPresetLoadStatus status = OrcWeaponSkinPresetLoadStatus::Unreadable;
    OrcIniDocument doc;
};

void OrcWeaponSkinPresetEnqueueLoad(std::string skinKeyLower, std::string iniPath, uint64_t loadedWriteTicks);

/// Снять один готовый результат (главный поток). `false` — очередь пуста.
bool OrcWeaponSkinPresetTryPopCompleted(OrcWeaponSkinPresetLoaded& out);

void OrcWeaponSkinPresetInvalidateAsyncState();
void OrcWeaponSkinPresetAsyncShutdown();

/// Главный поток: объединяет готовые INI с актуальными глобальными позами.
void OrcWeaponSkinPresetDrainCompletedLoads();
