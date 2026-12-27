#include "orc_weapons_ui.h"

#include "orc_app.h"
#include "orc_locale.h"
#include "orc_path.h"
#include "orc_types.h"
#include "orc_ui_shared.h"
#include "orc_ui_bones.h"
#include "orc_weapon_assets.h"
#include "orc_weapon_audio.h"
#include "orc_weapon_runtime.h"
#include "orc_weapon_metadata_cache.h"

#include "samp_bridge.h"

#include "imgui.h"

#include "eWeaponType.h"
#include "CWeaponInfo.h"
#include "common.h"
#include "CPed.h"
#include "CPlayerPed.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

static void OrcWeaponSoundUiClampGlobals() {
    if (g_weaponCustomSoundGain < 0.0f)
        g_weaponCustomSoundGain = 0.0f;
    if (g_weaponCustomSoundDistantThreshold < 1.0f)
        g_weaponCustomSoundDistantThreshold = 1.0f;
    if (g_weaponCustomSoundMaxAlternatives < 1)
        g_weaponCustomSoundMaxAlternatives = 1;
    if (g_weaponCustomSoundMaxAlternatives > 10)
        g_weaponCustomSoundMaxAlternatives = 10;
    if (g_weaponCustomSoundDistantGain < 0.0f)
        g_weaponCustomSoundDistantGain = 0.0f;
}

static const char* WT(OrcTextId id) {
    return OrcText(id);
}

static bool OrcWeaponUiComboRandomPickMode(const char* rowId, int* value) {
    const OrcTextId optIds[] = {
        OrcTextId::RandomPickModeRandom,
        OrcTextId::RandomPickModeSequential,
        OrcTextId::RandomPickModeNoRepeat
    };
    int v = *value;
    if (v < ORC_RANDOM_PICK_RANDOM || v > ORC_RANDOM_PICK_RANDOM_NO_REPEAT)
        v = ORC_RANDOM_PICK_RANDOM;
    if (!OrcUiBeginControlRow(rowId, WT(OrcTextId::RandomPickMode)))
        return false;
    bool changed = false;
    if (ImGui::BeginCombo("##value", WT(optIds[v]))) {
        for (int i = ORC_RANDOM_PICK_RANDOM; i <= ORC_RANDOM_PICK_RANDOM_NO_REPEAT; ++i) {
            if (ImGui::Selectable(WT(optIds[i]), v == i)) {
                if (v != i) {
                    v = i;
                    changed = true;
                }
            }
        }
        ImGui::EndCombo();
    }
    OrcUiEndControlRow();
    if (changed)
        *value = v;
    return changed;
}

static int g_uiWeaponIdx = WEAPONTYPE_M4;
static std::vector<WeaponCfg> g_uiWeapon1;
static std::vector<WeaponCfg> g_uiWeapon2;
static std::vector<HeldWeaponPoseCfg> g_uiHeld1;
static std::vector<HeldWeaponPoseCfg> g_uiHeld2;
static HeldWeaponCustomOverridesByWeapon g_uiHeldCustom1;
static HeldWeaponCustomOverridesByWeapon g_uiHeldCustom2;
static std::string g_uiHeldCustomKey;
static int g_uiWeaponSkinListIdx = 0;
static std::string g_uiWeaponBufferDff;
static std::string g_uiWeaponBufferPath;
static OrcFileSnapshot g_uiWeaponBufferSnapshot{OrcFilePresence::Unavailable, 0};
static bool g_uiWeaponBufferOk = false;
static bool g_uiWeaponBuffersReady = false;
static bool g_uiWeaponSecondary = false;

// Отложенный прогрев: не держать первый кадр вкладки «Оружие» на `OrcLoadWeaponPresetFile`.
static constexpr int kWeaponUiPrewarmDelayFrames = 48;
static int s_weaponUiPrewarmFramesLeft = -1;

static void MarkWeaponUiBuffersReady() {
    g_uiWeaponBuffersReady = true;
    s_weaponUiPrewarmFramesLeft = -1;
}

static void SyncWeaponUiBuffersFromSkinPick();
static void TryInitWeaponSkinListToLocalPed();

void OrcWeaponsUiInvalidateCaches() {
    g_uiWeaponBuffersReady = false;
    s_weaponUiPrewarmFramesLeft = kWeaponUiPrewarmDelayFrames;
}

void OrcWeaponsUiPrewarmOnIdle() {
    if (!g_enabled || g_uiWeaponBuffersReady)
        return;
    if (s_weaponUiPrewarmFramesLeft < 0)
        return;
    if (s_weaponUiPrewarmFramesLeft > 0) {
        --s_weaponUiPrewarmFramesLeft;
        if (s_weaponUiPrewarmFramesLeft != 0)
            return;
    }
    TryInitWeaponSkinListToLocalPed();
    SyncWeaponUiBuffersFromSkinPick();
}

static void SyncWeaponUiBuffersFromSkinPick() {
    std::vector<std::pair<std::string, int>> skins;
    OrcCollectPedSkins(skins);
    if (skins.empty()) {
        g_uiWeaponBufferDff.clear();
        g_uiWeaponBufferPath.clear();
        g_uiWeaponBufferOk = OrcLoadWeaponPresetFile("", g_uiWeapon1, g_uiWeapon2, &g_uiHeld1, &g_uiHeld2, &g_uiHeldCustom1, &g_uiHeldCustom2);
        MarkWeaponUiBuffersReady();
        return;
    }
    if (g_uiWeaponSkinListIdx < 0 || g_uiWeaponSkinListIdx >= (int)skins.size())
        g_uiWeaponSkinListIdx = 0;

    const std::string& dff = skins[(size_t)g_uiWeaponSkinListIdx].first;
    g_uiWeaponBufferDff = dff;
    char wpath[MAX_PATH];
    g_uiWeaponBufferPath.clear();
    if (OrcIsSafeWindowsFileStem(dff)) {
        if (ResolveWeaponsIniForSkinDff(dff.c_str(), wpath, sizeof(wpath)))
            g_uiWeaponBufferPath = wpath;
        else
            g_uiWeaponBufferPath = OrcJoinPath(g_gameWeaponsDir, dff + ".ini");
    }
    g_uiWeaponBufferSnapshot = OrcProbeFileA(g_uiWeaponBufferPath.c_str());
    const bool readOk = OrcLoadWeaponPresetFile(g_uiWeaponBufferPath.c_str(), g_uiWeapon1, g_uiWeapon2,
        &g_uiHeld1, &g_uiHeld2, &g_uiHeldCustom1, &g_uiHeldCustom2);
    g_uiWeaponBufferOk = readOk && OrcSameAvailableFileSnapshot(g_uiWeaponBufferSnapshot,
        OrcProbeFileA(g_uiWeaponBufferPath.c_str()));
    for (size_t i = 0; i < g_uiWeapon1.size() && i < g_cfg.size(); i++)
        g_uiWeapon1[i].name = g_cfg[i].name;
    if (!g_uiHeldCustomKey.empty()) {
        const HeldWeaponCustomOverridesByWeapon& tbl = g_uiWeaponSecondary ? g_uiHeldCustom2 : g_uiHeldCustom1;
        if (g_uiWeaponIdx < 0 || g_uiWeaponIdx >= (int)tbl.size() ||
            tbl[(size_t)g_uiWeaponIdx].find(g_uiHeldCustomKey) == tbl[(size_t)g_uiWeaponIdx].end()) {
            g_uiHeldCustomKey.clear();
        }
    }
    MarkWeaponUiBuffersReady();
}

static void TryInitWeaponSkinListToLocalPed() {
    std::vector<std::pair<std::string, int>> skins;
    OrcCollectPedSkins(skins);
    if (skins.empty()) return;
    CPlayerPed* ped = FindPlayerPed(0);
    const std::string want = ped ? GetPedStdSkinDffName(ped) : std::string{};
    if (want.empty()) return;
    for (int i = 0; i < (int)skins.size(); i++) {
        if (OrcUiLowerAscii(skins[(size_t)i].first) == OrcUiLowerAscii(want)) {
            g_uiWeaponSkinListIdx = i;
            return;
        }
    }
}

static bool ValidateHeldCfg(const HeldWeaponPoseCfg& h) {
    auto Fin = [](float v) { return std::isfinite(v) != 0; };
    if (!Fin(h.x) || !Fin(h.y) || !Fin(h.z) || !Fin(h.rx) || !Fin(h.ry) || !Fin(h.rz) || !Fin(h.scale)) return false;
    if (h.scale <= 0.0f || h.scale > 1000.0f) return false;
    if (std::fabs(h.x) > 100.0f || std::fabs(h.y) > 100.0f || std::fabs(h.z) > 100.0f) return false;
    if (std::fabs(h.rx) > 1000.0f || std::fabs(h.ry) > 1000.0f || std::fabs(h.rz) > 1000.0f) return false;
    return true;
}

static bool CanSaveHeldEditorPoses() {
    for (const auto* poses : {&g_uiHeld1, &g_uiHeld2}) {
        if (!std::all_of(poses->begin(), poses->end(), ValidateHeldCfg))
            return false;
    }
    for (const auto* byWeapon : {&g_uiHeldCustom1, &g_uiHeldCustom2}) {
        for (const auto& variants : *byWeapon) {
            for (const auto& entry : variants) {
                if (!ValidateHeldCfg(entry.second))
                    return false;
            }
        }
    }
    return true;
}

static bool IsDualCapable(int wt) {
    if (!OrcWeaponTypeCanUseVanillaInfoContract(wt, WEAPONTYPE_PARACHUTE))
        return false;
    const auto type = static_cast<eWeaponType>(wt);
    const auto* pro = CWeaponInfo::GetWeaponInfo(type, WEAPSKILL_PRO);
    if (pro && pro->m_nFlags.bTwinPistol)
        return true;
    const auto* standard = CWeaponInfo::GetWeaponInfo(type, WEAPSKILL_STD);
    return standard && standard->m_nFlags.bTwinPistol;
}

static void DrawWeaponPicker(const char* rowId, const char* numberId) {
    const auto labelWeapon = [](char (&label)[128], int wt, bool secondary) {
        const auto& models = secondary ? g_weaponModelId2 : g_weaponModelId;
        const char* name = wt >= 0 && wt < (int)g_cfg.size() ? g_cfg[wt].name : nullptr;
        const int model = wt >= 0 && wt < (int)models.size() ? models[wt] : 0;
        _snprintf_s(label, _TRUNCATE, "%s%s [%d][%d]", name ? name : WT(OrcTextId::Weapon),
            secondary ? " 2" : "", wt, model);
    };
    char preview[128];
    labelWeapon(preview, g_uiWeaponIdx, g_uiWeaponSecondary);
    if (OrcUiBeginControlRow(rowId, WT(OrcTextId::Weapon))) {
        if (ImGui::BeginCombo("##value", preview)) {
            std::array<bool, 256> localHas{};
            if (const CPlayerPed* ped = FindPlayerPed(0)) {
                for (size_t slot = 0; slot < std::size(ped->m_aWeapons); ++slot) {
                    const auto& weapon = ped->m_aWeapons[slot];
                    const auto wt = static_cast<size_t>(weapon.m_eWeaponType);
                    if (wt < localHas.size() && ((slot < 2 || slot > 9) || weapon.m_nAmmoTotal > 0))
                        localHas[wt] = true;
                }
            }
            const auto select = [&](int wt, bool secondary) {
                char label[128];
                labelWeapon(label, wt, secondary);
                if (ImGui::Selectable(label, wt == g_uiWeaponIdx && secondary == g_uiWeaponSecondary)) {
                    g_uiWeaponIdx = wt;
                    g_uiWeaponSecondary = secondary;
                }
                if (wt >= 0 && static_cast<size_t>(wt) < localHas.size() && localHas[wt]) {
                    const ImVec2 min = ImGui::GetItemRectMin();
                    const ImVec2 max = ImGui::GetItemRectMax();
                    ImGui::GetWindowDrawList()->AddRectFilled(min, ImVec2(min.x + OrcUiScaled(3.0f), max.y),
                        IM_COL32(60, 200, 120, 160), 0.0f);
                }
            };
            for (int wt : g_availableWeaponTypes) {
                select(wt, false);
                if (g_considerWeaponSkills && IsDualCapable(wt))
                    select(wt, true);
            }
            ImGui::EndCombo();
        }
        OrcUiEndControlRow();
    }

    int wt = g_uiWeaponIdx;
    if (OrcUiInputInt(numberId, WT(OrcTextId::WeaponSlotId), &wt, 1, 1) &&
        std::binary_search(g_availableWeaponTypes.begin(), g_availableWeaponTypes.end(), wt)) {
        g_uiWeaponIdx = wt;
        g_uiWeaponSecondary = false;
    }
}

static bool WeaponEditorSnapshotCurrent() {
    return g_uiWeaponBufferOk && (g_uiWeaponBufferPath.empty() ||
        OrcSameAvailableFileSnapshot(g_uiWeaponBufferSnapshot, OrcProbeFileA(g_uiWeaponBufferPath.c_str())));
}

static void DrawSaveSkinPresetButton(const std::string& dff) {
    static OrcUiWriteFeedback feedback;
    if (OrcUiButtonFullWidth(WT(OrcTextId::SaveToSkinWeapons))) {
        if (!CanSaveHeldEditorPoses()) {
            feedback.Report(OrcTextId::InvalidWeaponPreset);
        } else {
            // Refuse to overwrite a preset that was unreadable or edited externally.
            const bool validTarget = OrcIsSafeWindowsFileStem(dff) && !g_uiWeaponBufferPath.empty() &&
                _stricmp(dff.c_str(), g_uiWeaponBufferDff.c_str()) == 0 &&
                g_uiWeaponBufferPath.size() < MAX_PATH && WeaponEditorSnapshotCurrent();
            const bool written = validTarget && SaveAllWeaponsToIniFile(g_uiWeaponBufferPath.c_str(),
                g_uiWeapon1, g_uiWeapon2, &g_uiHeld1, &g_uiHeld2, &g_uiHeldCustom1, &g_uiHeldCustom2);
            if (written) {
                g_uiWeaponBufferSnapshot = OrcProbeFileA(g_uiWeaponBufferPath.c_str());
                InvalidatePerSkinWeaponCache();
            }
            feedback.Report(written);
        }
    }
    feedback.Draw();
}

void OrcWeaponsUiDrawWeaponsTab() {
    if (!g_uiWeaponBuffersReady) {
        if (g_enabled && s_weaponUiPrewarmFramesLeft > 0) {
            OrcUiTextDisabledWrapped(WT(OrcTextId::WeaponsPresetLoading));
            return;
        }
        TryInitWeaponSkinListToLocalPed();
        SyncWeaponUiBuffersFromSkinPick();
    }

    static OrcUiWriteFeedback reloadFeedback;
    if (OrcUiButtonFullWidth(WT(OrcTextId::ReloadIni))) {
        const auto result = LoadConfig();
        if (result == OrcMainIniLoadResult::Loaded) {
            DiscoverCustomObjectsAndEnsureIni();
            LoadStandardObjectsFromIni();
            DiscoverCustomSkins();
            LoadStandardSkinsFromIni();
            SyncWeaponUiBuffersFromSkinPick();
            reloadFeedback.Report(OrcTextId::IniReloaded);
        } else {
            reloadFeedback.Report(result == OrcMainIniLoadResult::SaveBlocked
                ? OrcTextId::MainIniReloadBlocked : OrcTextId::MainIniReadFailed);
        }
    }
    reloadFeedback.Draw();

    ImGui::Separator();
    std::vector<std::pair<std::string, int>> pedSkins;
    OrcCollectPedSkins(pedSkins);
    if (pedSkins.empty()) {
        if (!g_uiWeaponBufferDff.empty())
            SyncWeaponUiBuffersFromSkinPick();
        OrcUiTextDisabledWrapped(WT(OrcTextId::NoPedModelsInCacheReconnect));
    } else {
        // The streaming/model index can change when a mod loads/unloads models.
        // Match the edited DFF, not the old row number, before previewing or saving.
        const auto bound = std::find_if(pedSkins.begin(), pedSkins.end(), [](const auto& skin) {
            return _stricmp(skin.first.c_str(), g_uiWeaponBufferDff.c_str()) == 0;
        });
        if (bound != pedSkins.end()) {
            g_uiWeaponSkinListIdx = static_cast<int>(bound - pedSkins.begin());
        } else {
            if (g_uiWeaponSkinListIdx < 0 || g_uiWeaponSkinListIdx >= static_cast<int>(pedSkins.size()))
                g_uiWeaponSkinListIdx = 0;
            SyncWeaponUiBuffersFromSkinPick();
        }
        if (OrcUiPedSkinPickerRowWithMySkin("wskinpick", WT(OrcTextId::PedSkinEditingTarget), pedSkins, &g_uiWeaponSkinListIdx))
            SyncWeaponUiBuffersFromSkinPick();
    }

    const bool skinRowOk = !pedSkins.empty() &&
        g_uiWeaponSkinListIdx >= 0 &&
        g_uiWeaponSkinListIdx < (int)pedSkins.size();

    bool weaponRenderTabActiveThisFrame = false;
    bool weaponHeldTabActiveThisFrame = false;
    if (ImGui::BeginTabBar("OrcOutFitWeaponSubTabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
        if (OrcUiBeginTabItem(OrcTextId::TabWeaponRender)) {
            weaponRenderTabActiveThisFrame = true;
            WeaponCfg* activeArr = g_uiWeapon1.empty() ? nullptr : g_uiWeapon1.data();
            WeaponCfg* activeArr2 = g_uiWeapon2.empty() ? nullptr : g_uiWeapon2.data();
            const int activeCount = (int)g_uiWeapon1.size();
            const int activeCount2 = (int)g_uiWeapon2.size();

            ImGui::Separator();
            struct WeaponCopyBuf {
                bool valid = false;
                bool secondary = false;
                int wt = 0;
                WeaponCfg cfg{};
            };
            static WeaponCopyBuf g_weaponBuf;
            auto ValidateWeaponCfg = [](const WeaponCfg& c) -> bool {
                auto Fin = [](float v) { return std::isfinite(v) != 0; };
                if (!Fin(c.x) || !Fin(c.y) || !Fin(c.z) || !Fin(c.rx) || !Fin(c.ry) || !Fin(c.rz) || !Fin(c.scale)) return false;
                if (c.scale <= 0.0f || c.scale > 1000.0f) return false;
                if (c.boneId < 0 || c.boneId > 1000) return false;
                if (std::fabs(c.x) > 100.0f || std::fabs(c.y) > 100.0f || std::fabs(c.z) > 100.0f) return false;
                if (std::fabs(c.rx) > 1000.0f || std::fabs(c.ry) > 1000.0f || std::fabs(c.rz) > 1000.0f) return false;
                return true;
            };
            DrawWeaponPicker("weapon", "weaponid");
            if (g_considerWeaponSkills && IsDualCapable(g_uiWeaponIdx)) {
                OrcUiCheckbox("edit_second_weapon", WT(OrcTextId::EditSecondWeapon), &g_uiWeaponSecondary);
            } else {
                g_uiWeaponSecondary = false;
            }

            ImGui::Separator();
            WeaponCfg* editingArr = g_uiWeaponSecondary ? activeArr2 : activeArr;
            const int editingCount = g_uiWeaponSecondary ? activeCount2 : activeCount;
            const bool canEdit = (editingArr != nullptr && g_uiWeaponIdx >= 0 && g_uiWeaponIdx < editingCount);
            if (!canEdit) {
                OrcUiTextDisabledWrapped(WT(OrcTextId::WeaponEditorUnavailable));
            } else {
                auto& c = editingArr[g_uiWeaponIdx];
                OrcUiCheckbox("show_on_body", WT(OrcTextId::ShowOnBody), &c.enabled);
                if (ImGui::SmallButton(WT(OrcTextId::Copy))) {
                    g_weaponBuf.valid = true;
                    g_weaponBuf.secondary = g_uiWeaponSecondary;
                    g_weaponBuf.wt = g_uiWeaponIdx;
                    g_weaponBuf.cfg = c;
                    g_weaponBuf.cfg.name = nullptr;
                }
                ImGui::SameLine();
                const bool canPaste = g_weaponBuf.valid && ValidateWeaponCfg(g_weaponBuf.cfg);
                if (!canPaste) ImGui::BeginDisabled();
                if (ImGui::SmallButton(WT(OrcTextId::Paste))) {
                    const char* keepName = c.name;
                    c = g_weaponBuf.cfg;
                    c.name = keepName;
                }
                if (!canPaste) ImGui::EndDisabled();

                int bi = OrcUiBoneComboIndex(c.boneId);
                const OrcUiBoneRow* rows = OrcUiBoneRows();
                const char* bonePreview = WT(rows[bi].label);
                if (OrcUiBeginControlRow("wbone", WT(OrcTextId::Bone))) {
                    if (ImGui::BeginCombo("##value", bonePreview)) {
                        for (int i = 0; i < OrcUiBoneRowCount(); i++) {
                            if (ImGui::Selectable(WT(rows[i].label), i == bi))
                                c.boneId = rows[i].id;
                        }
                        ImGui::EndCombo();
                    }
                    OrcUiEndControlRow();
                }

                OrcUiDragFloat("wx", WT(OrcTextId::OffsetX), &c.x, 0.005f, -2.0f, 2.0f, "%.3f");
                OrcUiDragFloat("wy", WT(OrcTextId::OffsetY), &c.y, 0.005f, -2.0f, 2.0f, "%.3f");
                OrcUiDragFloat("wz", WT(OrcTextId::OffsetZ), &c.z, 0.005f, -2.0f, 2.0f, "%.3f");

                float rxd = c.rx / D2R, ryd = c.ry / D2R, rzd = c.rz / D2R;
                if (OrcUiDragFloat("wrx", WT(OrcTextId::RotationX), &rxd, 0.5f, -180.0f, 180.0f, "%.1f")) c.rx = rxd * D2R;
                if (OrcUiDragFloat("wry", WT(OrcTextId::RotationY), &ryd, 0.5f, -180.0f, 180.0f, "%.1f")) c.ry = ryd * D2R;
                if (OrcUiDragFloat("wrz", WT(OrcTextId::RotationZ), &rzd, 0.5f, -180.0f, 180.0f, "%.1f")) c.rz = rzd * D2R;

                OrcUiDragFloat("wsc", WT(OrcTextId::Scale), &c.scale, 0.01f, 0.05f, 10.0f, "%.3f");

                ImGui::Separator();
                static OrcUiWriteFeedback saveGlobalFeedback;
                if (OrcUiButtonFullWidth(WT(OrcTextId::SaveToGlobal))) {
                    const bool written = WeaponEditorSnapshotCurrent() &&
                        SaveAllWeaponsToIniFile(g_iniPath, g_uiWeapon1, g_uiWeapon2);
                    if (written) {
                        g_cfg = g_uiWeapon1;
                        g_cfg2 = g_uiWeapon2;
                        InvalidatePerSkinWeaponCache();
                    }
                    saveGlobalFeedback.Report(written);
                }
                saveGlobalFeedback.Draw();
                if (skinRowOk)
                    DrawSaveSkinPresetButton(pedSkins[(size_t)g_uiWeaponSkinListIdx].first);

            }

            if (samp_bridge::IsSampBuildKnown()) {
                if (g_sampAllowActivationKey)
                    OrcUiTextDisabledWrapped(OrcFormat(OrcTextId::ToggleCommandAndKeyFormat, g_toggleCommand.c_str(), OrcActivationKeyName(g_activationVk).c_str()).c_str());
                else
                    ImGui::TextWrapped("%s", OrcFormat(OrcTextId::ToggleChatFormat, g_toggleCommand.c_str()).c_str());
            } else {
                OrcUiTextDisabledWrapped(OrcFormat(OrcTextId::ToggleKeyFormat, OrcActivationKeyName(g_activationVk).c_str()).c_str());
                if (samp_bridge::IsSampPresent())
                    OrcUiTextDisabledWrapped(WT(OrcTextId::UnsupportedSampSpMode));
            }
            OrcUiEndTabItem();
        }

        if (OrcUiBeginTabItem(OrcTextId::TabWeaponHeld)) {
            weaponHeldTabActiveThisFrame = true;
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponHeldTabHint));
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponPresetOverwriteHint));
            DrawWeaponPicker("weapon_held", "weaponid_held");
            if (g_considerWeaponSkills && IsDualCapable(g_uiWeaponIdx)) {
                OrcUiCheckbox("edit_second_weapon_held", WT(OrcTextId::EditSecondWeapon), &g_uiWeaponSecondary);
            } else {
                g_uiWeaponSecondary = false;
            }

            std::vector<std::string> heldCustomKeys;
            OrcCollectWeaponReplacementVariantKeys(g_uiWeaponIdx, heldCustomKeys);
            if (std::find(heldCustomKeys.begin(), heldCustomKeys.end(), g_uiHeldCustomKey) == heldCustomKeys.end())
                g_uiHeldCustomKey.clear();
            if (!heldCustomKeys.empty()) {
                std::string previewCustom = g_uiHeldCustomKey.empty() ? WT(OrcTextId::DefaultHeldPose) : g_uiHeldCustomKey;
                bool customSelectionChanged = false;
                if (OrcUiBeginControlRow("held_custom_variant", WT(OrcTextId::CustomWeaponVariant))) {
                    if (ImGui::BeginCombo("##value_held_custom", previewCustom.c_str())) {
                        if (ImGui::Selectable(WT(OrcTextId::DefaultHeldPose), g_uiHeldCustomKey.empty())) {
                            g_uiHeldCustomKey.clear();
                            customSelectionChanged = true;
                        }
                        for (const std::string& key : heldCustomKeys) {
                            const bool selected = (key == g_uiHeldCustomKey);
                            if (ImGui::Selectable(key.c_str(), selected)) {
                                g_uiHeldCustomKey = key;
                                customSelectionChanged = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    OrcUiEndControlRow();
                }
                if (customSelectionChanged) {
                    CPlayerPed* local = FindPlayerPed(0);
                    if (local && g_uiWeaponIdx > 0 && !g_uiHeldCustomKey.empty())
                        OrcPinWeaponReplacementChoiceForPed(local, g_uiWeaponIdx, g_uiHeldCustomKey);
                }
            } else {
                OrcUiTextDisabledWrapped(WT(OrcTextId::NoCustomVariantForWeapon));
            }

            ImGui::Separator();
            auto& activeHeld = g_uiWeaponSecondary ? g_uiHeld2 : g_uiHeld1;
            const bool canEditHeld = g_uiWeaponIdx >= 0 && g_uiWeaponIdx < (int)activeHeld.size();
            if (!canEditHeld) {
                OrcUiTextDisabledWrapped(WT(OrcTextId::WeaponEditorUnavailable));
            } else {
                HeldWeaponPoseCfg* chPtr = &activeHeld[(size_t)g_uiWeaponIdx];
                if (!g_uiHeldCustomKey.empty()) {
                    HeldWeaponCustomOverridesByWeapon& customTbl = g_uiWeaponSecondary ? g_uiHeldCustom2 : g_uiHeldCustom1;
                    if (g_uiWeaponIdx >= 0 && g_uiWeaponIdx < (int)customTbl.size()) {
                        HeldWeaponCustomOverrides& byKey = customTbl[(size_t)g_uiWeaponIdx];
                        auto it = byKey.find(g_uiHeldCustomKey);
                        if (it == byKey.end()) {
                            // Первый выбор custom-варианта: стартуем от базовой позы, чтобы
                            // слайдеры сразу давали видимый результат и не упирались в disabled=0.
                            HeldWeaponPoseCfg seed = *chPtr;
                            if (seed.scale == 0.0f)
                                seed.scale = 1.0f;
                            seed.enabled = true;
                            it = byKey.emplace(g_uiHeldCustomKey, seed).first;
                        }
                        chPtr = &it->second;
                    }
                }
                HeldWeaponPoseCfg& ch = *chPtr;
                if (ch.scale == 0.0f)
                    ch.scale = 1.0f;
                OrcUiCheckbox("held_enable", WT(OrcTextId::HeldAdjustEnabled), &ch.enabled);
                OrcUiDragFloat("held_x", WT(OrcTextId::OffsetX), &ch.x, 0.005f, -2.0f, 2.0f, "%.3f");
                OrcUiDragFloat("held_y", WT(OrcTextId::OffsetY), &ch.y, 0.005f, -2.0f, 2.0f, "%.3f");
                OrcUiDragFloat("held_z", WT(OrcTextId::OffsetZ), &ch.z, 0.005f, -2.0f, 2.0f, "%.3f");
                float rxd = ch.rx / D2R, ryd = ch.ry / D2R, rzd = ch.rz / D2R;
                if (OrcUiDragFloat("held_rx", WT(OrcTextId::RotationX), &rxd, 0.5f, -180.0f, 180.0f, "%.1f")) ch.rx = rxd * D2R;
                if (OrcUiDragFloat("held_ry", WT(OrcTextId::RotationY), &ryd, 0.5f, -180.0f, 180.0f, "%.1f")) ch.ry = ryd * D2R;
                if (OrcUiDragFloat("held_rz", WT(OrcTextId::RotationZ), &rzd, 0.5f, -180.0f, 180.0f, "%.1f")) ch.rz = rzd * D2R;
                OrcUiDragFloat("held_sc", WT(OrcTextId::Scale), &ch.scale, 0.01f, 0.05f, 10.0f, "%.3f");
                ImGui::Separator();
                if (skinRowOk)
                    DrawSaveSkinPresetButton(pedSkins[(size_t)g_uiWeaponSkinListIdx].first);
            }
            OrcUiEndTabItem();
        }

        if (OrcUiBeginTabItem(OrcTextId::TabWeaponReplacement)) {
            bool mainChanged = OrcUiCheckbox("weapon_replacement_enabled", WT(OrcTextId::EnableWeaponReplacement), &g_weaponReplacementEnabled);
            mainChanged |= OrcUiCheckbox("weapon_replacement_body", WT(OrcTextId::ReplaceWeaponsOnBody), &g_weaponReplacementOnBody);
            if (OrcUiCheckbox("weapon_replacement_hands", WT(OrcTextId::ReplaceWeaponsInHands), &g_weaponReplacementInHands)) {
                OrcDestroyAllHeldWeaponReplacementInstances();
                mainChanged = true;
            }
            mainChanged |= OrcUiCheckbox("weapon_hud_icon_guns_txd", WT(OrcTextId::WeaponHudIconFromGunsTxd), &g_weaponHudIconFromGunsTxd);
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponHudIconFromGunsTxdHint));
            mainChanged |= OrcUiCheckbox("weapon_replacement_rand_vanilla",
                WT(OrcTextId::WeaponReplacementRandomIncludeVanilla),
                &g_weaponReplacementRandomIncludeVanilla);
            mainChanged |= OrcWeaponUiComboRandomPickMode("weapon_replacement_pick_mode", &g_weaponReplacementRandomPickMode);
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponReplacementRandomIncludeVanillaHint));
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponReplacementHint));
            WeaponReplacementStats stats = OrcGetWeaponReplacementStats();
            ImGui::Text("%s", OrcFormat(
                OrcTextId::WeaponReplacementStatsFormat,
                stats.randomWeaponWeapons,
                stats.randomSkinWeapons,
                stats.nickWeapons).c_str());
            ImGui::TextWrapped("%s", g_gameWeaponGunsDir);
            ImGui::TextWrapped("%s", g_gameWeaponGunsNickDir);

            if (mainChanged)
                SaveMainIni();
            static OrcUiWriteFeedback rescanFeedback;
            if (OrcUiButtonFullWidth(WT(OrcTextId::RescanWeaponReplacement))) {
                rescanFeedback.Report(DiscoverWeaponReplacements(true)
                    ? OrcTextId::WeaponReplacementRescanned : OrcTextId::WeaponAssetRescanFailed);
            }
            rescanFeedback.Draw();
            OrcUiEndTabItem();
        }

        if (OrcUiBeginTabItem(OrcTextId::TabWeaponSounds)) {
            bool mainChanged = OrcUiCheckbox("weapon_custom_sounds", WT(OrcTextId::EnableCustomWeaponSounds), &g_weaponCustomSounds);
            if (!g_weaponReplacementEnabled)
                OrcUiTextDisabledWrapped(WT(OrcTextId::WeaponSoundNeedsReplacementHint));
            ImGui::BeginDisabled(!g_weaponCustomSounds);
            mainChanged |= OrcUiDragFloat("weapon_sound_gain", WT(OrcTextId::CustomWeaponSoundGain), &g_weaponCustomSoundGain, 0.01f, 0.0f,
                3.0f, "%.2f");
            mainChanged |= OrcUiDragFloat("weapon_sound_dist_thr", WT(OrcTextId::CustomWeaponSoundDistantThreshold),
                &g_weaponCustomSoundDistantThreshold, 0.5f, 1.0f, 200.0f, "%.1f");
            mainChanged |= OrcUiInputInt("weapon_sound_max_alt", WT(OrcTextId::CustomWeaponSoundMaxAlternatives),
                &g_weaponCustomSoundMaxAlternatives, 1, 10);
            mainChanged |= OrcUiDragFloat("weapon_sound_dist_gain", WT(OrcTextId::CustomWeaponSoundDistantGain),
                &g_weaponCustomSoundDistantGain, 0.01f, 0.0f, 3.0f, "%.2f");
            mainChanged |= OrcUiCheckbox("weapon_audio_efx", WT(OrcTextId::WeaponAudioEfxReverb), &g_weaponAudioEfxReverb);
            mainChanged |= OrcUiCheckbox("weapon_audio_efx_int", WT(OrcTextId::WeaponAudioEfxInteriorOnly), &g_weaponAudioEfxInteriorOnly);
            ImGui::EndDisabled();
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponSoundHint));
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponSoundDistantGainHint));
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponSoundEarShotHint));

            if (mainChanged) {
                OrcWeaponSoundUiClampGlobals();
                SaveMainIni();
            }
            if (OrcUiButtonFullWidth(WT(OrcTextId::RescanWeaponSoundCache)))
                OrcWeaponAudioInvalidateCaches();
            OrcUiEndTabItem();
        }

        if (OrcUiBeginTabItem(OrcTextId::TabWeaponTextures)) {
            bool mainChanged = OrcUiCheckbox("weapon_textures_enabled", WT(OrcTextId::EnableWeaponTextures), &g_weaponTexturesEnabled);
            const bool textureNickUiOff = samp_bridge::IsSampPresent() && !samp_bridge::IsSampBuildKnown();
            if (textureNickUiOff)
                ImGui::TextWrapped("%s", WT(OrcTextId::UnsupportedSampTextureNickBinding));
            ImGui::BeginDisabled(textureNickUiOff);
            mainChanged |= OrcUiCheckbox("weapon_texture_nick", WT(OrcTextId::WeaponTextureNickBinding), &g_weaponTextureNickMode);
            ImGui::EndDisabled();
            mainChanged |= OrcUiCheckbox("weapon_texture_random", WT(OrcTextId::WeaponTextureRandomMode), &g_weaponTextureRandomMode);
            mainChanged |= OrcWeaponUiComboRandomPickMode("weapon_texture_pick_mode", &g_weaponTextureRandomPickMode);
            mainChanged |= OrcUiCheckbox("weapon_texture_std_remap",
                WT(OrcTextId::WeaponTextureStandardRemap),
                &g_weaponTextureStandardRemap);
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponTextureStandardRemapHint));
            ImGui::TextWrapped("%s", WT(OrcTextId::WeaponTextureHint));
            WeaponTextureStats stats = OrcGetWeaponTextureStats();
            ImGui::Text("%s", OrcFormat(
                OrcTextId::WeaponTextureStatsFormat,
                stats.indexedTxdFiles,
                stats.uniqueSkinTextures,
                stats.randomSkinTextures,
                stats.nickTextures).c_str());
            OrcUiTextDisabledWrapped(WT(OrcTextId::WeaponTextureStatsRemapNote));
            ImGui::TextWrapped("%s", g_gameWeaponGunsDir);
            ImGui::TextWrapped("%s", g_gameWeaponGunsNickDir);

            if (mainChanged)
                SaveMainIni();
            static OrcUiWriteFeedback rescanFeedback;
            if (OrcUiButtonFullWidth(WT(OrcTextId::RescanWeaponTextures))) {
                rescanFeedback.Report(DiscoverWeaponTextures()
                    ? OrcTextId::WeaponTexturesRescanned : OrcTextId::WeaponAssetRescanFailed);
            }
            rescanFeedback.Draw();
            OrcUiEndTabItem();
        }

        ImGui::EndTabBar();
    }

    // После всех DragFloat/Checkbox: буферы превью = актуальные значения этого же кадра (иначе live на кадр отстаёт,
    // а при рассинхроне имён скина превью могло не совпасть с `GetWeaponSkinIniLookupName` до фикса в main.cpp).
    if (skinRowOk && weaponRenderTabActiveThisFrame) {
        g_livePreviewWeaponsActive = true;
        g_livePreviewWeaponSkinDff = pedSkins[(size_t)g_uiWeaponSkinListIdx].first;
        g_livePreviewWeapon1 = g_uiWeapon1;
        g_livePreviewWeapon2 = g_uiWeapon2;
    }
    if (skinRowOk && weaponHeldTabActiveThisFrame) {
        g_livePreviewHeldActive = true;
        g_livePreviewHeldSkinDff = pedSkins[(size_t)g_uiWeaponSkinListIdx].first;
        g_livePreviewHeld1 = g_uiHeld1;
        g_livePreviewHeld2 = g_uiHeld2;
        g_livePreviewHeldCustom1 = g_uiHeldCustom1;
        g_livePreviewHeldCustom2 = g_uiHeldCustom2;
        g_livePreviewHeldCustomKey = g_uiHeldCustomKey;
        g_livePreviewHeldCustomWeaponType = g_uiWeaponIdx;
        g_livePreviewHeldBaseWeaponType = g_uiWeaponIdx;
        g_livePreviewHeldCustomForceActive = !g_uiHeldCustomKey.empty();
        g_livePreviewHeldBaseForceVanilla = g_uiHeldCustomKey.empty();
        g_livePreviewHeldUseSecondary = g_uiWeaponSecondary;
    }
}
