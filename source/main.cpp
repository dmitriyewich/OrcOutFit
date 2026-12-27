// OrcOutFit — рисует оружие/объекты/скины на локальном игроке.
// Использует plugin-sdk и логику BaseModelRender.

#include "plugin.h"
#include "common.h"
#include "CPed.h"
#include "CPlayerPed.h"
#include "CPlayerInfo.h"
#include "CWeaponInfo.h"
#include "CFileLoader.h"
#include "CStreaming.h"
#include "CTimer.h"
#include "CModelInfo.h"
#include "CBaseModelInfo.h"
#include "eModelInfoType.h"
#include "CPools.h"
#include "CVisibilityPlugins.h"
#include "CPointLights.h"
#include "CTxdStore.h"
#include "CScene.h"
#include "CMirrors.h"
#include "CEntity.h"
#include "RenderWare.h"
#include "ePedType.h"
#include "eModelID.h"
#include "eWeaponType.h"
#include "game_sa/rw/rphanim.h"
#include "game_sa/rw/rpskin.h"
#include "extensions/ScriptCommands.h"

#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdarg>
#include <cmath>
#include <charconv>
#include <algorithm>
#include <array>
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdlib>
#include <utility>

#include "overlay.h"
#include "samp_bridge.h"
#include "orc_types.h"
#include "orc_first_run_weapon_body_poses.h"
#include "orc_app.h"
#include "orc_ini.h"
#include "orc_ini_document.h"
#include "orc_numeric_parse.h"
#include "orc_ini_cache.h"
#include "orc_ini_held.h"
#include "orc_weapon_preset_async.h"
#include "orc_skin_ini_path_cache.h"
#include "orc_locale.h"
#include "orc_ui.h"
#include "orc_weapons_ui.h"
#include "orc_texture_remap.h"
#include "orc_skin_native.h"
#include "orc_silentpatch_compat.h"
#include "orc_weapon_audio.h"
#include "orc_weapon_audio_config.h"
#include "orc_render.h"
#include "orc_weapons.h"
#include "orc_path.h"
#include "orc_log.h"
#include "orc_attach.h"
#include "orc_weapon_assets.h"
#include "orc_weapon_render.h"
#include "orc_weapon_render_policy.h"
#include "orc_weapon_runtime.h"
#include "external/MinHook/include/MinHook.h"

using namespace plugin;

static HMODULE g_module = nullptr;
char    g_iniPath[MAX_PATH] = {};
static OrcIniDocument g_mainIniDoc;
char    g_gameObjDir[MAX_PATH] = {};
char    g_gameWeaponsDir[MAX_PATH] = {};
char    g_gameSkinDir[MAX_PATH] = {};
char    g_gameTextureDir[MAX_PATH] = {};
char    g_gameWeaponGunsDir[MAX_PATH] = {};
char    g_gameWeaponGunsNickDir[MAX_PATH] = {};

static bool LogInit() {
    char modPath[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameA(g_module, modPath, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return false;
    char* slash = strrchr(modPath, '\\');
    char* forwardSlash = strrchr(modPath, '/');
    if (!slash || (forwardSlash && forwardSlash > slash)) slash = forwardSlash;
    if (!slash || !slash[1])
        return false;
    char moduleDir[MAX_PATH] = {};
    const size_t dirLength = static_cast<size_t>(slash - modPath);
    memcpy(moduleDir, modPath, dirLength);
    char* dot = strrchr(slash + 1, '.');
    if (dot) *dot = 0;
    // Relative to plugin location; never continue with truncated paths.
    if (_snprintf_s(g_iniPath, _TRUNCATE, "%s.ini", modPath) < 0 ||
        _snprintf_s(g_gameObjDir, _TRUNCATE, "%s\\OrcOutFit\\Objects", moduleDir) < 0 ||
        _snprintf_s(g_gameWeaponsDir, _TRUNCATE, "%s\\OrcOutFit\\Weapons", moduleDir) < 0 ||
        _snprintf_s(g_gameWeaponGunsDir, _TRUNCATE, "%s\\OrcOutFit\\Weapons\\Guns", moduleDir) < 0 ||
        _snprintf_s(g_gameWeaponGunsNickDir, _TRUNCATE, "%s\\OrcOutFit\\Weapons\\GunsNick", moduleDir) < 0 ||
        _snprintf_s(g_gameSkinDir, _TRUNCATE, "%s\\OrcOutFit\\Skins", moduleDir) < 0 ||
        _snprintf_s(g_gameTextureDir, _TRUNCATE, "%s\\OrcOutFit\\Skins\\Textures", moduleDir) < 0)
        return false;
    OrcLogReloadFromIni(g_iniPath);
    std::srand(static_cast<unsigned>(GetTickCount()));
    return true;
}

// ----------------------------------------------------------------------------
// Config: per-weapon attachment (типы и кости: orc_types.h)
// ----------------------------------------------------------------------------
bool g_enabled = true;
bool g_orcRuntimeShuttingDown = false;
bool g_renderAllPedsWeapons = false;
bool g_renderAllPedsObjects = false;
float g_renderAllPedsRadius = 80.0f;
int  g_activationVk = VK_F7;
bool g_sampAllowActivationKey = false;
std::string g_toggleCommand = "/orcoutfit";
bool g_uiAutoScale = false;
float g_uiScale = 1.0f;
float g_uiFontSize = 15.0f;
bool g_considerWeaponSkills = true;
bool g_renderCustomObjects = true;
bool g_renderStandardObjects = true;
bool g_weaponReplacementEnabled = true;
bool g_weaponReplacementOnBody = true;
bool g_weaponReplacementInHands = true;
bool g_weaponReplacementRandomIncludeVanilla = false;
int g_weaponReplacementRandomPickMode = ORC_RANDOM_PICK_RANDOM;
bool g_weaponTexturesEnabled = true;
bool g_weaponTextureNickMode = true;
bool g_weaponTextureRandomMode = true;
int g_weaponTextureRandomPickMode = ORC_RANDOM_PICK_RANDOM;
bool g_weaponTextureStandardRemap = true;
bool g_weaponHudIconFromGunsTxd = true;
bool g_weaponCustomSounds = false;
float g_weaponCustomSoundGain = 1.0f;
float g_weaponCustomSoundDistantThreshold = 50.0f;
int g_weaponCustomSoundMaxAlternatives = 10;
float g_weaponCustomSoundDistantGain = 0.0f;
bool g_weaponAudioEfxReverb = true;
bool g_weaponAudioEfxInteriorOnly = true;
bool g_heldPoseDebug = false;
int  g_heldWeaponTrace = 0;
int  g_heldWeaponStatusIntervalMs = 10000;
std::vector<WeaponCfg> g_cfg;
std::vector<WeaponCfg> g_cfg2; // secondary dual-wield placement

// These are RenderWare plugin destructor callbacks, not RwRasterDestroy.
// GTA SA 1.0 US registers them via RpGeometryRegisterPlugin (skin),
// RwFrameRegisterPlugin (HAnim) and RpMaterialRegisterPlugin (env map).
static constexpr uintptr_t kAddr_SkinGeometryDestructor = 0x7C6A10;
static constexpr uintptr_t kAddr_SkinFreeList = 0xC978B8;
static constexpr uintptr_t kAddr_HAnimDestructor = 0x7C4770;
static constexpr uintptr_t kAddr_EnvMaterialDestructor = 0x5D95B0;

using RwDestructorFn = void*(__cdecl*)(void*, int, int);
static RwDestructorFn g_skinGeometryDestructorOriginal = nullptr;
static RwDestructorFn g_hAnimDestructorOriginal = nullptr;
static RwDestructorFn g_envMaterialDestructorOriginal = nullptr;
static bool g_renderWareShutdownGuardsInstalled = false;

static void* GetSkinFreeList() {
    __try {
        return *reinterpret_cast<void**>(kAddr_SkinFreeList);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void* __cdecl SkinGeometryDestructor_Detour(void* object, int offset, int size) {
    if (g_orcRuntimeShuttingDown && object && !GetSkinFreeList()) {
        OrcLogInfoThrottled(511, 3000u, "shutdown guard: skip late skin geometry destructor object=%p", object);
        return object;
    }
    return g_skinGeometryDestructorOriginal ? g_skinGeometryDestructorOriginal(object, offset, size) : object;
}

static void* __cdecl HAnimDestructor_Detour(void* object, int offset, int size) {
    if (g_orcRuntimeShuttingDown) {
        OrcLogInfoThrottled(512, 3000u, "shutdown guard: skip late HAnim destructor object=%p", object);
        return object;
    }
    return g_hAnimDestructorOriginal ? g_hAnimDestructorOriginal(object, offset, size) : object;
}

static void* __cdecl EnvMaterialDestructor_Detour(void* object, int offset, int size) {
    // The env-material pool can already be gone when plugin clones are destroyed.
    // Maintain RenderWare's return-object contract instead of writing a naked RET.
    if (g_orcRuntimeShuttingDown)
        return object;
    return g_envMaterialDestructorOriginal ? g_envMaterialDestructorOriginal(object, offset, size) : object;
}

static bool ShutdownGuardEntryMatches(const void* target, const BYTE* expected, size_t count) {
    __try {
        return std::memcmp(target, expected, count) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void InstallShutdownGuard(uintptr_t address, const BYTE* expected, size_t count,
    RwDestructorFn detour, RwDestructorFn& original, const char* label) {
    void* target = reinterpret_cast<void*>(address);
    if (!ShutdownGuardEntryMatches(target, expected, count)) {
        OrcLogError("shutdown guard: %s entry changed; leaving other patch intact", label);
        return;
    }
    MH_STATUS status = MH_CreateHook(target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&original));
    if (status != MH_OK) {
        OrcLogError("shutdown guard: MH_CreateHook %s -> %s", label, MH_StatusToString(status));
        return;
    }
    status = MH_EnableHook(target);
    if (status != MH_OK) {
        MH_RemoveHook(target);
        original = nullptr;
        OrcLogError("shutdown guard: MH_EnableHook %s -> %s", label, MH_StatusToString(status));
        return;
    }
    OrcLogInfo("shutdown guard installed: %s", label);
}

static void EnsureRenderWareShutdownGuardsInstalled() {
    if (g_renderWareShutdownGuardsInstalled)
        return;
    g_renderWareShutdownGuardsInstalled = true;
    const MH_STATUS status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) {
        OrcLogError("shutdown guard: MH_Initialize -> %s", MH_StatusToString(status));
        return;
    }
    // Verified against the GTA executable from the 1TEST installation.
    constexpr BYTE skin[] = {0xA1, 0xA8, 0x78, 0xC9, 0x00, 0x56, 0x57, 0x8B};
    constexpr BYTE hanim[] = {0xA1, 0xC8, 0xB8, 0xC9, 0x00, 0x8B, 0x54, 0x24};
    constexpr BYTE env[] = {0x56, 0x8B, 0x74, 0x24, 0x08, 0x57, 0x8B, 0x7C};
    InstallShutdownGuard(kAddr_SkinGeometryDestructor, skin, sizeof(skin), &SkinGeometryDestructor_Detour,
        g_skinGeometryDestructorOriginal, "skin geometry");
    InstallShutdownGuard(kAddr_HAnimDestructor, hanim, sizeof(hanim), &HAnimDestructor_Detour,
        g_hAnimDestructorOriginal, "HAnim frame");
    InstallShutdownGuard(kAddr_EnvMaterialDestructor, env, sizeof(env), &EnvMaterialDestructor_Detour,
        g_envMaterialDestructorOriginal, "environment material");
}

bool g_livePreviewWeaponsActive = false;
std::string g_livePreviewWeaponSkinDff;
std::vector<WeaponCfg> g_livePreviewWeapon1;
std::vector<WeaponCfg> g_livePreviewWeapon2;
bool g_livePreviewHeldActive = false;
std::string g_livePreviewHeldSkinDff;
std::vector<HeldWeaponPoseCfg> g_livePreviewHeld1;
std::vector<HeldWeaponPoseCfg> g_livePreviewHeld2;
HeldWeaponCustomOverridesByWeapon g_livePreviewHeldCustom1;
HeldWeaponCustomOverridesByWeapon g_livePreviewHeldCustom2;
std::string g_livePreviewHeldCustomKey;
int g_livePreviewHeldCustomWeaponType = 0;
bool g_livePreviewHeldCustomForceActive = false;
int g_livePreviewHeldBaseWeaponType = 0;
bool g_livePreviewHeldBaseForceVanilla = false;
bool g_livePreviewHeldUseSecondary = false;
std::vector<int> g_availableWeaponTypes;
std::vector<int> g_weaponModelId;
std::vector<int> g_weaponModelId2;
static std::vector<std::string> g_weaponNameStore;
static bool g_weaponTypesReady = false;

static bool g_pedDatHookInstalled = false;
static int(__cdecl* g_LoadPedObject_Orig)(const char* line) = nullptr;
std::vector<std::string> g_pedModelNameById; // modelId -> name

static int __cdecl LoadPedObject_Detour(const char* line) {
    const int modelId = g_LoadPedObject_Orig ? g_LoadPedObject_Orig(line) : -1;
    if (!line || modelId < 0 || modelId >= CModelInfo::ms_modelInfoCount)
        return modelId;

    // The verified native loader returns the parsed model ID. Never cache an
    // incomplete/contradictory line or use an unrelated ID as a fallback.
    const std::string_view input(line);
    size_t start = input.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos)
        return modelId;
    size_t next = input.find_first_of(" \t\r\n", start);
    if (next == std::string_view::npos)
        return modelId;
    int parsedId = -1;
    const auto parsed = std::from_chars(input.data() + start, input.data() + next, parsedId);
    if (parsed.ec != std::errc{} || parsed.ptr != input.data() + next || parsedId != modelId)
        return modelId;
    start = input.find_first_not_of(" \t", next);
    if (start == std::string_view::npos)
        return modelId;
    next = input.find_first_of(" \t\r\n", start);
    if (next == std::string_view::npos || next == start || next - start >= 64)
        return modelId;
    const auto name = input.substr(start, next - start);
    char dff[64] = {};
    memcpy(dff, name.data(), name.size());
    if (_stricmp(dff, "null") == 0)
        return modelId;

    if (g_pedModelNameById.size() <= static_cast<size_t>(modelId))
        g_pedModelNameById.resize(static_cast<size_t>(modelId) + 1);
    g_pedModelNameById[static_cast<size_t>(modelId)] = dff;
    return modelId;
}

static void EnsurePedDatHookInstalled() {
    if (g_pedDatHookInstalled) return;
    if (g_pedModelNameById.empty()) {
        g_pedModelNameById.resize(1000);
        // The stock peds.ide uses "null" for CJ; player.dff is in gta3.img.
        g_pedModelNameById[MODEL_PLAYER] = "player";
        OrcLogInfo("ped name cache: model %d fallback DFF=player", MODEL_PLAYER);
    }

    MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
        OrcLogError("LoadPedObject hook: MH_Initialize -> %s", MH_StatusToString(st));
        return;
    }
    void* target = reinterpret_cast<void*>(0x5B7420);
    st = MH_CreateHook(target, reinterpret_cast<void*>(&LoadPedObject_Detour),
                       reinterpret_cast<void**>(&g_LoadPedObject_Orig));
    if (st != MH_OK) {
        OrcLogError("LoadPedObject hook: MH_CreateHook -> %s", MH_StatusToString(st));
        return;
    }
    st = MH_EnableHook(target);
    if (st != MH_OK) {
        OrcLogError("LoadPedObject hook: MH_EnableHook -> %s", MH_StatusToString(st));
        if (MH_RemoveHook(target) == MH_OK)
            g_LoadPedObject_Orig = nullptr;
        return;
    }
    g_pedDatHookInstalled = true;
    OrcLogInfo("LoadPedObject hook installed (0x5B7420)");
}

const char* OrcTryGetPedModelNameById(int modelId) {
    if (modelId < 0) return nullptr;
    if (modelId >= (int)g_pedModelNameById.size()) return nullptr;
    if (g_pedModelNameById[modelId].empty()) return nullptr;
    return g_pedModelNameById[modelId].c_str();
}

static void InitWeaponTypesAndStorage() {
    if (g_weaponTypesReady)
        return;

    OrcWeaponsEnsureWeaponDatHookInstalled();
    EnsurePedDatHookInstalled();

    g_availableWeaponTypes.clear();
    g_weaponModelId.assign(256, 0);
    g_weaponModelId2.assign(256, 0);
    int maxId = WEAPONTYPE_PARACHUTE;
    size_t namedFromIde = 0;
    for (int wt = 1; wt <= 255; ++wt) {
        const OrcWeaponModelIds models = OrcWeaponsReadLoadedModelIds(wt);
        if (models.primary <= 0)
            continue;
        g_availableWeaponTypes.push_back(wt);
        maxId = std::max(maxId, wt);
        g_weaponModelId[wt] = models.primary;
        g_weaponModelId2[wt] = models.secondary;
        OrcWeaponsMapLoadedModelIdToType(wt, models.primary);
        if (!g_weaponDatIdeName[wt].empty())
            ++namedFromIde;
    }

    g_weaponModelId.resize(maxId + 1);
    g_weaponModelId2.resize(maxId + 1);
    g_cfg.assign(maxId + 1, {});
    g_cfg2.assign(maxId + 1, {});
    g_weaponNameStore.assign(maxId + 1, {});
    const size_t modelCacheEntries = OrcWeaponsRebuildRuntimeModelCache(
        g_availableWeaponTypes, g_weaponModelId, g_weaponModelId2);
    g_weaponTypesReady = true;
    OrcLogInfo("weapon types ready: %zu entries, dff names=%zu", g_availableWeaponTypes.size(), namedFromIde);
    OrcLogInfo("weapon model cache ready: entries=%zu source=weaponDat modelResolveGetWeaponInfo=0",
        modelCacheEntries);
}

bool g_skinModeEnabled = false;
bool g_skinNickMode = true;
bool g_skinLocalPreferSelected = false;
bool g_skinTextureRemapEnabled = false;
bool g_skinTextureRemapNickMode = true;
bool g_skinTextureRemapAutoNickMode = true;
int g_skinTextureRemapRandomMode = TEXTURE_REMAP_RANDOM_LINKED_VARIANT;
int g_skinTextureRemapPickMode = ORC_RANDOM_PICK_RANDOM;
bool g_skinRandomFromPools = false;
bool g_skinRandomIncludeVanilla = false;
int g_skinRandomPickMode = ORC_RANDOM_PICK_RANDOM;
int g_skinRandomPoolModels = 0;
int g_skinRandomPoolVariants = 0;
std::string g_skinSelectedName;
int g_skinSelectedSource = SKIN_SELECTED_CUSTOM;
int g_standardSkinSelectedModelId = -1;

// Секция INI → индекс оружия. Дефолтные расположения в стиле тактической выкладки.
// Оси кости (наблюдение): X = вдоль "right", Y = вдоль "up" (spine) / "at" (бедро), Z = "at/up".
// Параметры подбирались так, чтобы длинные стволы шли по диагонали за спиной,
// пистолеты висели в бедренных кобурах, SMG — под левой рукой у пояса.
static void Set(int wt, const char* name, int bone,
                float x, float y, float z,
                float rxDeg = 0, float ryDeg = 0, float rzDeg = 0,
                float scale = 1.0f) {
    if (wt <= 0 || wt >= (int)g_cfg.size()) return;
    auto& c = g_cfg[wt];
    c.enabled = true;
    c.name    = name;
    c.boneId  = bone;
    c.x = x; c.y = y; c.z = z;
    c.rx = rxDeg * D2R; c.ry = ryDeg * D2R; c.rz = rzDeg * D2R;
    c.scale = scale;
}

static void Set2(int wt, int bone,
                float x, float y, float z,
                float rxDeg = 0, float ryDeg = 0, float rzDeg = 0,
                float scale = 1.0f) {
    if (wt <= 0 || wt >= (int)g_cfg2.size()) return;
    auto& c = g_cfg2[wt];
    c.enabled = true;
    c.name    = nullptr;
    c.boneId  = bone;
    c.x = x; c.y = y; c.z = z;
    c.rx = rxDeg * D2R; c.ry = ryDeg * D2R; c.rz = rzDeg * D2R;
    c.scale = scale;
}

// 10 слотов SA → распределение по разным костям.
// Slot 1 melee / Slot 2 pistols / Slot 3 shotguns / Slot 4 SMG /
// Slot 5 assault / Slot 6 rifles / Slot 7 heavy / Slot 8 thrown и т.д.
static void SetupDefaults() {
    InitWeaponTypesAndStorage();

    for (auto& c : g_cfg) { c = {}; }
    for (auto& c : g_cfg2) { c = {}; }

    // Re-apply stable names for all ids (needed for full-range combo 0..256).
    for (int wt = 0; wt < (int)g_cfg.size(); wt++) {
        if (wt >= (int)g_weaponNameStore.size()) continue;
        if (wt > 0 && wt < (int)g_weaponDatIdeName.size() && !g_weaponDatIdeName[wt].empty())
            g_weaponNameStore[wt] = g_weaponDatIdeName[wt];
        else if (g_weaponNameStore[wt].empty())
            g_weaponNameStore[wt] = "Weapon" + std::to_string(wt);
        g_cfg[wt].name = g_weaponNameStore[wt].c_str();
    }

    // --- Slot 1: холодное оружие ---
    Set(WEAPONTYPE_KNIFE,        "Knife",        BONE_R_CALF,   0.02f, -0.08f,  0.05f,   0, 0,   0);
    Set(WEAPONTYPE_BASEBALLBAT,  "BaseballBat",  BONE_SPINE1,   0.25f, -0.05f,  0.00f,  15, 0,   0);
    Set(WEAPONTYPE_GOLFCLUB,     "GolfClub",     BONE_SPINE1,   0.25f, -0.05f,  0.00f,  15, 0,   0);
    Set(WEAPONTYPE_NIGHTSTICK,   "Nightstick",   BONE_R_THIGH,  0.06f, -0.05f,  0.08f,   0, 0, -10);
    Set(WEAPONTYPE_SHOVEL,       "Shovel",       BONE_SPINE1,   0.25f, -0.05f,  0.00f, -15, 0,   0);
    Set(WEAPONTYPE_POOLCUE,      "PoolCue",      BONE_SPINE1,   0.25f, -0.05f,  0.00f, -15, 0,   0);
    Set(WEAPONTYPE_KATANA,       "Katana",       BONE_SPINE1,   0.27f, -0.08f,  0.00f, -20, 0,   0);
    Set(WEAPONTYPE_CHAINSAW,     "Chainsaw",     BONE_SPINE1,   0.28f, -0.18f,  0.00f,   0, 0,  90);

    // --- Slot 2: пистолеты — правая бедренная кобура ---
    Set(WEAPONTYPE_PISTOL,          "Pistol",          BONE_R_THIGH, 0.05f, -0.08f, 0.08f);
    Set(WEAPONTYPE_PISTOL_SILENCED, "PistolSilenced",  BONE_R_THIGH, 0.05f, -0.08f, 0.08f);
    Set(WEAPONTYPE_DESERT_EAGLE,    "DesertEagle",     BONE_R_THIGH, 0.06f, -0.08f, 0.10f);
    // Secondary (dual wield) defaults: left thigh holster.
    Set2(WEAPONTYPE_PISTOL,          BONE_L_THIGH, 0.05f, -0.08f, -0.08f);
    Set2(WEAPONTYPE_PISTOL_SILENCED, BONE_L_THIGH, 0.05f, -0.08f, -0.08f);
    Set2(WEAPONTYPE_DESERT_EAGLE,    BONE_L_THIGH, 0.06f, -0.08f, -0.10f);

    // --- Slot 3: дробовики ---
    Set(WEAPONTYPE_SHOTGUN, "Shotgun", BONE_SPINE1,  0.27f, -0.13f,  0.00f,  20, 0, 0);
    Set(WEAPONTYPE_SAWNOFF, "Sawnoff", BONE_L_CALF,  0.00f, -0.10f,  0.06f,   0, 0, 0);  // на ноге
    Set(WEAPONTYPE_SPAS12,  "Spas12",  BONE_SPINE1,  0.27f, -0.13f,  0.00f, -20, 0, 0);

    // --- Slot 4: SMG — левое плечо/бок ---
    Set(WEAPONTYPE_MICRO_UZI, "MicroUzi", BONE_L_CLAVIC, 0.05f, -0.12f,  0.08f, 0, 0, -15);
    Set(WEAPONTYPE_MP5,       "MP5",      BONE_L_UPARM,  0.00f, -0.15f,  0.08f, 0, 0,   0);
    Set(WEAPONTYPE_TEC9,      "Tec9",     BONE_L_THIGH,  0.06f, -0.08f, -0.06f, 0, 0,   0);

    // --- Slot 5: штурмовые винтовки — перевязь через спину ---
    Set(WEAPONTYPE_AK47, "AK47", BONE_SPINE1, 0.28f, -0.10f, 0.05f,  10, 0,  0);
    Set(WEAPONTYPE_M4,   "M4",   BONE_SPINE1, 0.28f, -0.10f, 0.05f,  10, 0,  0);

    // --- Slot 6: ружья/снайперки — правое плечо ---
    Set(WEAPONTYPE_COUNTRYRIFLE, "CountryRifle", BONE_R_CLAVIC, 0.05f, -0.12f, -0.06f, 0, 0,  15);
    Set(WEAPONTYPE_SNIPERRIFLE,  "SniperRifle",  BONE_R_CLAVIC, 0.05f, -0.12f, -0.06f, 0, 0,  15);

    // --- Slot 7: тяжёлое — центр спины ---
    Set(WEAPONTYPE_RLAUNCHER,    "RocketLauncher",   BONE_SPINE1, 0.30f, -0.08f, 0.00f);
    Set(WEAPONTYPE_RLAUNCHER_HS, "HeatseekLauncher", BONE_SPINE1, 0.30f, -0.08f, 0.00f);
    Set(WEAPONTYPE_FTHROWER,     "Flamethrower",     BONE_SPINE1, 0.30f, -0.08f, 0.00f);
    Set(WEAPONTYPE_MINIGUN,      "Minigun",          BONE_SPINE1, 0.32f, -0.08f, 0.00f, 0, 0, 0, 0.9f);

    // --- Slot 8: метательное — пояс ---
    Set(WEAPONTYPE_GRENADE,        "Grenade",  BONE_PELVIS, 0.10f, -0.05f,  0.08f);
    Set(WEAPONTYPE_TEARGAS,        "Teargas",  BONE_PELVIS, 0.10f, -0.05f, -0.08f);
    Set(WEAPONTYPE_MOLOTOV,        "Molotov",  BONE_PELVIS,-0.10f, -0.05f,  0.08f);
    Set(WEAPONTYPE_SATCHEL_CHARGE, "Satchel",  BONE_PELVIS,-0.10f, -0.05f, -0.08f);

    // --- Slot 9: gift (редко) — выключено по умолчанию ---
    // --- Slot 10: специальные (камера/spraycan/огнетушитель/парашют) ---
    Set(WEAPONTYPE_EXTINGUISHER,  "Extinguisher", BONE_SPINE1, 0.30f, -0.08f, 0.00f);
    Set(WEAPONTYPE_SPRAYCAN,      "Spraycan",     BONE_PELVIS,  0.00f, -0.05f, 0.10f);
    Set(WEAPONTYPE_CAMERA,        "Camera",       BONE_PELVIS,  0.00f, -0.05f, 0.10f);
    Set(WEAPONTYPE_PARACHUTE,     "Parachute",    BONE_SPINE1,  0.25f, -0.05f, 0.00f, 0, 0, 0, 1.0f);

    // --- Slot 11: детонатор — на поясе ---
    Set(WEAPONTYPE_DETONATOR, "Detonator", BONE_PELVIS, 0.12f, -0.02f, 0.00f);
}

static void ReadSectionFromIni(WeaponCfg& c, const char* section, const OrcIniDocument& doc) {
    auto F = [&](const char* key, float def, float low, float high) -> float {
        return OrcIniBoundedFloat(doc.GetString(section, key, ""), def, low, high);
    };
    c.enabled = doc.GetInt(section, "Enabled", c.enabled ? 1 : 0) != 0;
    const int bone = doc.GetInt(section, "Bone", c.boneId);
    if (bone >= 0 && bone <= 1000)
        c.boneId = bone;
    c.x = F("OffsetX", c.x, -100.0f, 100.0f);
    c.y = F("OffsetY", c.y, -100.0f, 100.0f);
    c.z = F("OffsetZ", c.z, -100.0f, 100.0f);
    c.rx = F("RotationX", c.rx / D2R, -1000.0f / D2R, 1000.0f / D2R) * D2R;
    c.ry = F("RotationY", c.ry / D2R, -1000.0f / D2R, 1000.0f / D2R) * D2R;
    c.rz = F("RotationZ", c.rz / D2R, -1000.0f / D2R, 1000.0f / D2R) * D2R;
    const float scale = F("Scale", c.scale, 0.0f, 1000.0f);
    if (scale > 0.0f)
        c.scale = scale;
}

static void LoadHeldWeaponPresetFromIni(const OrcIniDocument* doc,
                                       std::vector<HeldWeaponPoseCfg>& outHeld1,
                                       std::vector<HeldWeaponPoseCfg>& outHeld2,
                                       const std::vector<WeaponCfg>& nameSrc) {
    outHeld1.assign(nameSrc.size(), HeldWeaponPoseCfg{});
    outHeld2.assign(nameSrc.size(), HeldWeaponPoseCfg{});
    for (size_t i = 0; i < outHeld1.size(); i++) {
        outHeld1[i].scale = 1.0f;
        outHeld2[i].scale = 1.0f;
    }
    if (!doc || !doc->IsLoaded())
        return;

    for (int wt = 1; wt < (int)nameSrc.size(); wt++) {
        HeldWeaponPoseCfg h1{};
        h1.scale = 1.0f;
        const WeaponCfg& wc = nameSrc[(size_t)wt];
        char secNum[32];
        _snprintf_s(secNum, _TRUNCATE, "Weapon%d", wt);
        const bool hasAlias = wc.name && wc.name[0] && _stricmp(wc.name, secNum) != 0;
        if (hasAlias)
            OrcReadHeldWeaponSectionFromIni(h1, *doc, wc.name);
        OrcReadHeldWeaponSectionFromIni(h1, *doc, secNum);
        outHeld1[(size_t)wt] = h1;

        HeldWeaponPoseCfg h2{};
        h2.scale = 1.0f;
        if (hasAlias) {
            char sec2[64];
            _snprintf_s(sec2, _TRUNCATE, "%s2", wc.name);
            OrcReadHeldWeaponSectionFromIni(h2, *doc, sec2);
        }
        char secNum2[32];
        _snprintf_s(secNum2, _TRUNCATE, "Weapon%d_2", wt);
        OrcReadHeldWeaponSectionFromIni(h2, *doc, secNum2);
        outHeld2[(size_t)wt] = h2;
    }
}

static void LoadHeldWeaponCustomPresetFromIni(const OrcIniDocument* doc,
                                              HeldWeaponCustomOverridesByWeapon& outHeld1,
                                              HeldWeaponCustomOverridesByWeapon& outHeld2,
                                              size_t weaponCount) {
    outHeld1.assign(weaponCount, HeldWeaponCustomOverrides{});
    outHeld2.assign(weaponCount, HeldWeaponCustomOverrides{});
    if (!doc || !doc->IsLoaded())
        return;
    std::vector<std::string> sections;
    doc->GetAllSectionNames(sections);
    for (const std::string& sec : sections) {
        if (_strnicmp(sec.c_str(), "Weapon", 6) != 0)
            continue;
        const char* first = sec.data() + 6;
        const char* last = sec.data() + sec.size();
        int wt = 0;
        const auto [p, ec] = std::from_chars(first, last, wt);
        if (ec != std::errc{} || wt <= 0 || static_cast<size_t>(wt) >= weaponCount)
            continue;
        const char* suffix = p;
        bool secondary = false;
        if (suffix[0] == '_' && suffix[1] == '2') {
            secondary = true;
            suffix += 2;
        }
        if (_strnicmp(suffix, ".Custom.", 8) != 0 || last - suffix <= 8)
            continue;
        HeldWeaponPoseCfg cfg{};
        cfg.scale = 1.0f;
        OrcReadHeldWeaponSectionFromIni(cfg, *doc, sec.c_str());
        if (!OrcIniSectionHasAnyHeldKey(*doc, sec.c_str()))
            continue;
        const std::string keyLower = OrcToLowerAscii(std::string(suffix + 8));
        if (secondary)
            outHeld2[(size_t)wt][keyLower] = cfg;
        else
            outHeld1[(size_t)wt][keyLower] = cfg;
    }
}

static bool HasWeaponSection(const char* section, const OrcIniDocument& doc) {
    if (!doc.SectionExists(section))
        return false;
    static constexpr const char* keys[] = {
        "Enabled", "Bone", "OffsetX", "OffsetY", "OffsetZ", "RotationX", "RotationY", "RotationZ", "Scale"
    };
    return std::any_of(std::begin(keys), std::end(keys), [&](const char* key) {
        return doc.KeyExists(section, key);
    });
}

static void ReadWeaponBodySections(const OrcIniDocument& doc, int wt, WeaponCfg& primary, WeaponCfg& secondary) {
    char numeric[32];
    _snprintf_s(numeric, _TRUNCATE, "Weapon%d", wt);
    const bool hasAlias = primary.name && primary.name[0] && _stricmp(primary.name, numeric) != 0;
    if (hasAlias && HasWeaponSection(primary.name, doc))
        ReadSectionFromIni(primary, primary.name, doc);
    if (HasWeaponSection(numeric, doc)) {
        if ((!primary.name || !primary.name[0]) && doc.GetInt(numeric, "Bone", 0) != 0)
            primary.enabled = true;
        ReadSectionFromIni(primary, numeric, doc);
    }

    bool hasExplicitSecondaryEnabled = false;
    const auto readSecondary = [&](const char* section) {
        if (!HasWeaponSection(section, doc))
            return;
        hasExplicitSecondaryEnabled |= doc.KeyExists(section, "Enabled");
        if (!hasExplicitSecondaryEnabled && doc.GetInt(section, "Bone", 0) != 0)
            secondary.enabled = true;
        ReadSectionFromIni(secondary, section, doc);
    };
    if (hasAlias) {
        char alias[96];
        _snprintf_s(alias, _TRUNCATE, "%s2", primary.name);
        readSecondary(alias);
    }
    _snprintf_s(numeric, _TRUNCATE, "Weapon%d_2", wt);
    readSecondary(numeric);
}

static float ClampConfigFloat(float value, float minValue, float maxValue, float fallback) {
    if (!std::isfinite(value))
        value = fallback;
    if (value < minValue)
        return minValue;
    if (value > maxValue)
        return maxValue;
    return value;
}

static float ReadIniFloat(const char* section, const char* key, float fallback, const OrcIniDocument& doc) {
    const std::string s = doc.GetString(section, key, "");
    if (s.empty()) return fallback;
    return OrcIniFiniteFloat(s, fallback);
}

static int ParseActivationVk(const char* text) {
    return OrcParseActivationKey(text ? text : "", VK_F7);
}

static const char* ActivationVkToIni(int vk) {
    switch (vk) {
    case VK_F1: return "F1";
    case VK_F2: return "F2";
    case VK_F3: return "F3";
    case VK_F4: return "F4";
    case VK_F5: return "F5";
    case VK_F6: return "F6";
    case VK_F7: return "F7";
    case VK_F8: return "F8";
    case VK_F9: return "F9";
    case VK_F10: return "F10";
    case VK_F11: return "F11";
    case VK_F12: return "F12";
    default: break;
    }
    static char buf[16];
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        _snprintf_s(buf, _TRUNCATE, "%c", vk);
    else
        _snprintf_s(buf, _TRUNCATE, "%02d", vk);
    return buf;
}

std::string OrcActivationKeyName(int vk) {
    if (vk >= VK_F1 && vk <= VK_F24)
        return "F" + std::to_string(vk - VK_F1 + 1);
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        return std::string(1, static_cast<char>(vk));
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
        return "Num " + std::to_string(vk - VK_NUMPAD0);
    switch (vk) {
    case VK_MULTIPLY: return "Num *";
    case VK_ADD: return "Num +";
    case VK_SUBTRACT: return "Num -";
    case VK_DECIMAL: return "Num .";
    case VK_DIVIDE: return "Num /";
    default: break;
    }

    const UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC_EX);
    if (scan) {
        LONG keyData = static_cast<LONG>((scan & 0xFF) << 16);
        // Some layouts return the numpad scan code for navigation keys without the E0 prefix.
        if ((scan & 0xFF00) == 0xE000 || (vk >= VK_PRIOR && vk <= VK_DOWN)
            || vk == VK_INSERT || vk == VK_DELETE || vk == VK_NUMLOCK || vk == VK_SNAPSHOT
            || vk == VK_RCONTROL || vk == VK_RMENU)
            keyData |= 1L << 24;
        wchar_t name[64]{};
        char utf8[256]{};
        if (GetKeyNameTextW(keyData, name, static_cast<int>(std::size(name))) > 0
            && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, utf8, sizeof(utf8), nullptr, nullptr))
            return utf8;
    }
    return "VK " + std::to_string(vk);
}

void OrcSetToggleCommand(std::string command) {
    if (command.empty() || command == "/")
        command = "/orcoutfit";
    if (command[0] != '/')
        command.insert(command.begin(), '/');
    g_toggleCommand = std::move(command);
    samp_bridge::SetToggleCommand(g_toggleCommand.c_str());
}

static int ParseRandomPickMode(const char* text) {
    const std::string value = OrcToLowerAscii(std::string(text ? text : ""));
    if (value == "random_no_repeat" || value == "no_repeat" || value == "unique_random" || value == "2")
        return ORC_RANDOM_PICK_RANDOM_NO_REPEAT;
    if (value == "sequential" || value == "sequence" || value == "seq" || value == "1")
        return ORC_RANDOM_PICK_SEQUENTIAL;
    return ORC_RANDOM_PICK_RANDOM;
}

static const char* RandomPickModeToIni(int mode) {
    if (mode == ORC_RANDOM_PICK_RANDOM_NO_REPEAT)
        return "random_no_repeat";
    return mode == ORC_RANDOM_PICK_SEQUENTIAL ? "sequential" : "random";
}

static void ToggleOverlayFromSamp() {
    overlay::Toggle();
}

void RefreshActivationRouting() {
    overlay::SetToggleVirtualKey(g_activationVk);
    const bool hotkeyAllowed = !samp_bridge::IsCommandHookReady() || g_sampAllowActivationKey;
    overlay::SetHotkeyEnabled(hotkeyAllowed);
}

static bool FlushPendingMainIniSaveForce();

OrcMainIniLoadResult LoadConfig() {
    if (!FlushPendingMainIniSaveForce())
        return OrcMainIniLoadResult::SaveBlocked;

    OrcIniDocument nextDoc;
    if (!nextDoc.LoadFromFile(g_iniPath)) {
        const DWORD attributes = GetFileAttributesA(g_iniPath);
        const DWORD error = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
            OrcLogError("LoadConfig: cannot read %s", g_iniPath);
            return OrcMainIniLoadResult::ReadFailed;
        }
    }

    SetupDefaults();
    const OrcIniDocument& ini = nextDoc;

    const bool v_enabled = ini.GetInt("Main", "Enabled", 1) != 0;
    const bool v_renderAllPedsWeapons = ini.GetInt("Features", "RenderAllPedsWeapons", 0) != 0;
    const bool v_renderAllPedsObjects = ini.GetInt("Features", "RenderAllPedsObjects", 0) != 0;
    float v_renderAllPedsRadius = (float)ini.GetInt("Features", "RenderAllPedsRadius", 80);
    const bool v_considerWeaponSkills = ini.GetInt("Features", "ConsiderWeaponSkills", 1) != 0;
    const bool v_renderCustomObjects = ini.GetInt("Features", "CustomObjects", 1) != 0;
    const bool v_renderStandardObjects = ini.GetInt("Features", "StandardObjects", 1) != 0;
    const bool v_skinModeEnabled = ini.GetInt("Features", "SkinMode", 0) != 0;
    const bool v_skinNickMode = ini.GetInt("Features", "SkinNickMode", 1) != 0;
    // По умолчанию 1: пресеты `Weapons\<выбранный скин>.ini` для локального игрока, иначе часто остаётся basename модели
    // из стриминга (не совпадает с кастомным DFF вроде TRUTH) — Held выглядит «мёртвым».
    const bool v_skinLocalPreferSelected = ini.GetInt("Features", "SkinLocalPreferSelected", 1) != 0;
    const bool v_skinTextureRemapEnabled = ini.GetInt("Features", "SkinTextureRemap", 0) != 0;
    const bool v_skinTextureRemapNickMode = ini.GetInt("Features", "SkinTextureRemapNickMode", 1) != 0;
    const bool v_skinTextureRemapAutoNickMode = ini.GetInt("Features", "SkinTextureRemapAutoNickMode", 1) != 0;
    int v_skinTextureRemapRandomMode = ini.GetInt("Features", "SkinTextureRemapRandomMode", TEXTURE_REMAP_RANDOM_LINKED_VARIANT);
    if (v_skinTextureRemapRandomMode < TEXTURE_REMAP_RANDOM_PER_TEXTURE ||
        v_skinTextureRemapRandomMode > TEXTURE_REMAP_RANDOM_LINKED_VARIANT) {
        v_skinTextureRemapRandomMode = TEXTURE_REMAP_RANDOM_LINKED_VARIANT;
    }
    const int v_skinTextureRemapPickMode =
        ParseRandomPickMode(ini.GetString("Features", "SkinTextureRemapPickMode", "random").c_str());
    const bool v_sampAllowActivationKey = ini.GetInt("Main", "SampAllowActivationKey", 0) != 0;
    const bool v_uiAutoScale = ini.GetInt("Main", "UiAutoScale", 0) != 0;
    const float v_uiScale = ClampConfigFloat(ReadIniFloat("Main", "UiScale", 1.0f, ini), 0.75f, 1.60f, 1.0f);
    const float v_uiFontSize = ClampConfigFloat(ReadIniFloat("Main", "UiFontSize", 15.0f, ini), 13.0f, 22.0f, 15.0f);
    const OrcUiLanguage v_orcUiLanguage = OrcParseLanguage(ini.GetString("Main", "Language", "ru").c_str());
    const int v_activationVk = ParseActivationVk(ini.GetString("Main", "ActivationKey", "F7").c_str());
    std::string v_toggleCommand = ini.GetString("Main", "Command", "/orcoutfit");
    v_renderAllPedsRadius = ClampConfigFloat(v_renderAllPedsRadius, 5.0f, 500.0f, 80.0f);
    const bool v_weaponReplacementEnabled = ini.GetInt("Features", "WeaponReplacement", 1) != 0;
    const bool v_weaponReplacementOnBody = ini.GetInt("Features", "WeaponReplacementOnBody", 1) != 0;
    const bool v_weaponReplacementInHands = ini.GetInt("Features", "WeaponReplacementInHands", 1) != 0;
    const bool v_weaponReplacementRandomIncludeVanilla =
        ini.GetInt("Features", "WeaponReplacementRandomIncludeVanilla", 0) != 0;
    const int v_weaponReplacementRandomPickMode =
        ParseRandomPickMode(ini.GetString("Features", "WeaponReplacementRandomPickMode", "random").c_str());
    const bool v_weaponTexturesEnabled = ini.GetInt("Features", "WeaponTextures", 1) != 0;
    const bool v_weaponTextureNickMode = ini.GetInt("Features", "WeaponTextureNickMode", 1) != 0;
    const bool v_weaponTextureRandomMode = ini.GetInt("Features", "WeaponTextureRandomMode", 1) != 0;
    const int v_weaponTextureRandomPickMode =
        ParseRandomPickMode(ini.GetString("Features", "WeaponTextureRandomPickMode", "random").c_str());
    const bool v_weaponTextureStandardRemap = ini.GetInt("Features", "WeaponTextureStandardRemap", 1) != 0;
    const bool v_weaponHudIconFromGunsTxd = ini.GetInt("Features", "WeaponHudIconFromGunsTxd", 1) != 0;
    const bool v_weaponCustomSounds = ini.GetInt("Features", "CustomWeaponSounds", 0) != 0;
    const float v_weaponCustomSoundGain = ReadIniFloat("Features", "CustomWeaponSoundGain", 1.0f, ini);
    const float v_weaponCustomSoundDistantThreshold = ReadIniFloat("Features", "CustomWeaponSoundDistantThreshold", 50.0f, ini);
    int v_weaponCustomSoundMaxAlternatives = ini.GetInt("Features", "CustomWeaponSoundMaxAlternatives", 10);
    if (v_weaponCustomSoundMaxAlternatives < 1)
        v_weaponCustomSoundMaxAlternatives = 1;
    if (v_weaponCustomSoundMaxAlternatives > 10)
        v_weaponCustomSoundMaxAlternatives = 10;
    const float v_weaponCustomSoundDistantGain = ReadIniFloat("Features", "CustomWeaponSoundDistantGain", 0.0f, ini);
    const bool v_heldPoseDebug = ini.GetInt("Features", "HeldPoseDebug", 0) != 0;
    int v_heldWeaponTrace = ini.GetInt("Features", "HeldWeaponTrace", 0);
    if (v_heldWeaponTrace < 0)
        v_heldWeaponTrace = 0;
    if (v_heldWeaponTrace > 2)
        v_heldWeaponTrace = 2;
    int v_heldWeaponStatusIntervalMs = ini.GetInt("Features", "HeldWeaponStatusIntervalMs", 10000);
    if (v_heldWeaponStatusIntervalMs > 0 && v_heldWeaponStatusIntervalMs < 3000)
        v_heldWeaponStatusIntervalMs = 3000;

    std::vector<WeaponCfg> nextCfg = g_cfg;
    std::vector<WeaponCfg> nextCfg2 = g_cfg2;
    for (int wt : g_availableWeaponTypes) {
        if (wt > 0 && wt < (int)nextCfg.size() && wt < (int)nextCfg2.size())
            ReadWeaponBodySections(ini, wt, nextCfg[wt], nextCfg2[wt]);
    }

    const bool v_skinRandomFromPools = ini.GetInt("SkinMode", "RandomFromPools", 0) != 0;
    const bool v_skinRandomIncludeVanilla = ini.GetInt("SkinMode", "SkinRandomIncludeVanilla", 0) != 0;
    const int v_skinRandomPickMode =
        ParseRandomPickMode(ini.GetString("SkinMode", "RandomPickMode", "random").c_str());
    std::string v_skinSelectedName = ini.GetString("SkinMode", "Selected", "");
    const std::string selectedSource = ini.GetString("SkinMode", "SelectedSource", "custom");
    const int v_skinSelectedSource =
        (OrcToLowerAscii(selectedSource) == "standard") ? SKIN_SELECTED_STANDARD : SKIN_SELECTED_CUSTOM;
    const int v_standardSkinSelectedModelId = ini.GetInt("SkinMode", "StandardSelected", -1);

    // Снапшот: одно присвоение глобалов на главном потоке (рендер не видит половину INI).
    g_mainIniDoc = std::move(nextDoc);
    OrcWeaponAudioConfigApplyFromMainIni(g_mainIniDoc);
    g_cfg = std::move(nextCfg);
    g_cfg2 = std::move(nextCfg2);
    g_enabled = v_enabled;
    g_renderAllPedsWeapons = v_renderAllPedsWeapons;
    g_renderAllPedsObjects = v_renderAllPedsObjects;
    g_renderAllPedsRadius = v_renderAllPedsRadius;
    g_considerWeaponSkills = v_considerWeaponSkills;
    g_renderCustomObjects = v_renderCustomObjects;
    g_renderStandardObjects = v_renderStandardObjects;
    g_skinModeEnabled = v_skinModeEnabled;
    g_skinNickMode = v_skinNickMode;
    g_skinLocalPreferSelected = v_skinLocalPreferSelected;
    g_skinTextureRemapEnabled = v_skinTextureRemapEnabled;
    g_skinTextureRemapNickMode = v_skinTextureRemapNickMode;
    g_skinTextureRemapAutoNickMode = v_skinTextureRemapAutoNickMode;
    g_skinTextureRemapRandomMode = v_skinTextureRemapRandomMode;
    g_skinTextureRemapPickMode = v_skinTextureRemapPickMode;
    g_sampAllowActivationKey = v_sampAllowActivationKey;
    g_uiAutoScale = v_uiAutoScale;
    g_uiScale = v_uiScale;
    g_uiFontSize = v_uiFontSize;
    g_orcUiLanguage = v_orcUiLanguage;
    g_activationVk = v_activationVk;
    OrcSetToggleCommand(std::move(v_toggleCommand));
    g_weaponReplacementEnabled = v_weaponReplacementEnabled;
    g_weaponReplacementOnBody = v_weaponReplacementOnBody;
    g_weaponReplacementInHands = v_weaponReplacementInHands;
    g_weaponReplacementRandomIncludeVanilla = v_weaponReplacementRandomIncludeVanilla;
    g_weaponReplacementRandomPickMode = v_weaponReplacementRandomPickMode;
    g_weaponTexturesEnabled = v_weaponTexturesEnabled;
    g_weaponTextureNickMode = v_weaponTextureNickMode;
    g_weaponTextureRandomMode = v_weaponTextureRandomMode;
    g_weaponTextureRandomPickMode = v_weaponTextureRandomPickMode;
    g_weaponTextureStandardRemap = v_weaponTextureStandardRemap;
    g_weaponHudIconFromGunsTxd = v_weaponHudIconFromGunsTxd;
    g_weaponCustomSounds = v_weaponCustomSounds;
    g_weaponCustomSoundGain = ClampConfigFloat(v_weaponCustomSoundGain, 0.0f, 3.0f, 1.0f);
    g_weaponCustomSoundDistantThreshold = ClampConfigFloat(v_weaponCustomSoundDistantThreshold, 1.0f, 200.0f, 50.0f);
    g_weaponCustomSoundMaxAlternatives = v_weaponCustomSoundMaxAlternatives;
    g_weaponCustomSoundDistantGain = ClampConfigFloat(v_weaponCustomSoundDistantGain, 0.0f, 3.0f, 0.0f);
    g_heldPoseDebug = v_heldPoseDebug;
    g_heldWeaponTrace = v_heldWeaponTrace;
    g_heldWeaponStatusIntervalMs = v_heldWeaponStatusIntervalMs;
    g_skinRandomFromPools = v_skinRandomFromPools;
    g_skinRandomIncludeVanilla = v_skinRandomIncludeVanilla;
    g_skinRandomPickMode = v_skinRandomPickMode;
    g_skinSelectedName = std::move(v_skinSelectedName);
    g_skinSelectedSource = v_skinSelectedSource;
    g_standardSkinSelectedModelId = v_standardSkinSelectedModelId;

    RefreshActivationRouting();
    InvalidatePerSkinWeaponCache();
    InvalidateObjectSkinParamCache();
    InvalidateStandardObjectSkinParamCache();
    InvalidateStandardSkinLookupCache();
    OrcLogReloadFromIniDocument(g_iniPath, g_mainIniDoc);
    OrcLogInfo("LoadConfig: %s", g_iniPath);
    OrcWeaponsUiInvalidateCaches();
    // Weapon types are discovered in SetupDefaults (InitWeaponTypesAndStorage).
    return OrcMainIniLoadResult::Loaded;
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

static void AddIniFloat0(std::vector<OrcIniValue>& values, const char* section, const char* key, float value) {
    char buf[32];
    _snprintf_s(buf, _TRUNCATE, "%.0f", value);
    AddIniValue(values, section, key, buf);
}

static void AddIniFloat(std::vector<OrcIniValue>& values, const char* section, const char* key, float value, const char* fmt) {
    char buf[32];
    _snprintf_s(buf, _TRUNCATE, fmt, value);
    AddIniValue(values, section, key, buf);
}

static void AppendMainIniValues(std::vector<OrcIniValue>& values) {
    AddIniInt(values, "Main", "Enabled", g_enabled ? 1 : 0);
    AddIniValue(values, "Main", "Language", OrcLanguageId(g_orcUiLanguage));
    AddIniValue(values, "Main", "ActivationKey", ActivationVkToIni(g_activationVk));
    AddIniValue(values, "Main", "Command", g_toggleCommand.c_str());
    AddIniInt(values, "Main", "SampAllowActivationKey", g_sampAllowActivationKey ? 1 : 0);
    AddIniInt(values, "Main", "UiAutoScale", g_uiAutoScale ? 1 : 0);
    AddIniFloat(values, "Main", "UiScale", g_uiScale, "%.2f");
    AddIniFloat(values, "Main", "UiFontSize", g_uiFontSize, "%.0f");

    AddIniInt(values, "Features", "RenderAllPedsWeapons", g_renderAllPedsWeapons ? 1 : 0);
    AddIniInt(values, "Features", "RenderAllPedsObjects", g_renderAllPedsObjects ? 1 : 0);
    AddIniFloat0(values, "Features", "RenderAllPedsRadius", g_renderAllPedsRadius);
    AddIniInt(values, "Features", "ConsiderWeaponSkills", g_considerWeaponSkills ? 1 : 0);
    AddIniInt(values, "Features", "CustomObjects", g_renderCustomObjects ? 1 : 0);
    AddIniInt(values, "Features", "StandardObjects", g_renderStandardObjects ? 1 : 0);
    AddIniInt(values, "Features", "WeaponReplacement", g_weaponReplacementEnabled ? 1 : 0);
    AddIniInt(values, "Features", "WeaponReplacementOnBody", g_weaponReplacementOnBody ? 1 : 0);
    AddIniInt(values, "Features", "WeaponReplacementInHands", g_weaponReplacementInHands ? 1 : 0);
    AddIniInt(values, "Features", "WeaponReplacementRandomIncludeVanilla",
        g_weaponReplacementRandomIncludeVanilla ? 1 : 0);
    AddIniValue(values, "Features", "WeaponReplacementRandomPickMode",
        RandomPickModeToIni(g_weaponReplacementRandomPickMode));
    AddIniInt(values, "Features", "WeaponTextures", g_weaponTexturesEnabled ? 1 : 0);
    AddIniInt(values, "Features", "WeaponTextureNickMode", g_weaponTextureNickMode ? 1 : 0);
    AddIniInt(values, "Features", "WeaponTextureRandomMode", g_weaponTextureRandomMode ? 1 : 0);
    AddIniValue(values, "Features", "WeaponTextureRandomPickMode",
        RandomPickModeToIni(g_weaponTextureRandomPickMode));
    AddIniInt(values, "Features", "WeaponTextureStandardRemap", g_weaponTextureStandardRemap ? 1 : 0);
    AddIniInt(values, "Features", "WeaponHudIconFromGunsTxd", g_weaponHudIconFromGunsTxd ? 1 : 0);
    AddIniInt(values, "Features", "CustomWeaponSounds", g_weaponCustomSounds ? 1 : 0);
    AddIniFloat(values, "Features", "CustomWeaponSoundGain", g_weaponCustomSoundGain, "%.2f");
    AddIniFloat(values, "Features", "CustomWeaponSoundDistantThreshold", g_weaponCustomSoundDistantThreshold, "%.1f");
    AddIniInt(values, "Features", "CustomWeaponSoundMaxAlternatives", g_weaponCustomSoundMaxAlternatives);
    AddIniFloat(values, "Features", "CustomWeaponSoundDistantGain", g_weaponCustomSoundDistantGain, "%.2f");
    OrcWeaponAudioConfigAppendMainIniValues(values);
    OrcAppendSkinFeatureIniValues(values);
    AddIniInt(values, "Features", "DebugLogLevel", static_cast<int>(g_orcLogLevel.load(std::memory_order_relaxed)));
    AddIniInt(values, "Features", "DebugLog", (g_orcLogLevel >= OrcLogLevel::Info) ? 1 : 0);
    AddIniInt(values, "Features", "HeldPoseDebug", g_heldPoseDebug ? 1 : 0);
    AddIniInt(values, "Features", "HeldWeaponTrace", g_heldWeaponTrace);
    AddIniInt(values, "Features", "HeldWeaponStatusIntervalMs", g_heldWeaponStatusIntervalMs);
    OrcAppendSkinModeIniValues(values);
}

static void AppendFirstRunWeaponBodyPoses(std::string& text);

static void SaveDefaultConfig() {
    if (GetFileAttributesA(g_iniPath) != INVALID_FILE_ATTRIBUTES)
        return;

    std::string text =
          "; OrcOutFit configuration.\n"
          "; Bone IDs (RpHAnim NODE IDs):\n"
          ";   1=Root 2=Pelvis 3=Spine1 4=Spine 5=Neck 6=Head\n"
          ";   21=R_Clavicle 22=R_UpperArm 23=R_Forearm 24=R_Hand 25=R_Finger\n"
          ";   31=L_Clavicle 32=L_UpperArm 33=L_Forearm 34=L_Hand 35=L_Finger\n"
          ";   41=L_Thigh 42=L_Calf 43=L_Foot\n"
          ";   51=R_Thigh 52=R_Calf 53=R_Foot\n"
          "; Offsets are in meters along bone local axes (X=right, Y=up, Z=at).\n"
          "; Rotations are in degrees, applied pre-concat in model space.\n"
          ";   RX tilts around bone right, RY around up, RZ around at.\n"
          "; Для нестандартного оружия (мод) можно добавить секцию [WeaponNN],\n"
          "; где NN = числовой eWeaponType (например [Weapon50]).\n\n"
          "[Main]\n"
          "Enabled=1\n"
          "Language=ru\n"
          "ActivationKey=F7\n"
          "SampAllowActivationKey=0\n"
          "Command=/orcoutfit\n"
          "UiAutoScale=0\n"
          "UiScale=1.00\n"
          "UiFontSize=15\n\n"
          "[Features]\n"
          "RenderAllPedsWeapons=0\n"
          "RenderAllPedsObjects=0\n"
          "RenderAllPedsRadius=80\n"
          "ConsiderWeaponSkills=1\n"
          "CustomObjects=1\n"
          "StandardObjects=1\n"
          "WeaponReplacement=1\n"
          "WeaponReplacementOnBody=1\n"
          "WeaponReplacementInHands=1\n"
          "; WeaponReplacementRandomIncludeVanilla=1: vanilla game weapon can be picked in Guns random pools.\n"
          "WeaponReplacementRandomIncludeVanilla=0\n"
          "WeaponReplacementRandomPickMode=random\n"
          "WeaponTextures=1\n"
          "WeaponTextureNickMode=1\n"
          "WeaponTextureRandomMode=1\n"
          "WeaponTextureRandomPickMode=random\n"
          "WeaponTextureStandardRemap=1\n"
          "; HUD weapon icon uses `<weapon>icon` from Orc Guns texture / replacement dictionary when present (local player).\n"
          "WeaponHudIconFromGunsTxd=1\n"
          "; CustomWeaponSounds=1: звуки рядом с DFF замены: .wav/.mp3/.flac/.ogg (см. wiki); OpenAL в ASI.\n"
          "CustomWeaponSounds=0\n"
          "CustomWeaponSoundGain=1.0\n"
          "CustomWeaponSoundDistantThreshold=50.0\n"
          "CustomWeaponSoundMaxAlternatives=10\n"
          "CustomWeaponSoundDistantGain=0.0\n"
          "SkinMode=0\n"
          "SkinNickMode=1\n"
          "SkinLocalPreferSelected=1\n"
          "SkinTextureRemap=0\n"
          "SkinTextureRemapNickMode=1\n"
          "SkinTextureRemapAutoNickMode=1\n"
          "SkinTextureRemapRandomMode=1\n"
          "SkinTextureRemapPickMode=random\n"
          "; DebugLogLevel: 0=off, 1=errors only, 2=info (full). Legacy DebugLog=1 equals level 2.\n"
          "DebugLogLevel=0\n"
          "DebugLog=0\n"
          "; HeldPoseDebug=1: короче throttle для held chain/pose (см. также HeldWeaponTrace).\n"
          "HeldPoseDebug=0\n"
          "; HeldWeaponTrace: 0=off, 1=held status по интервалу + лог хуков RWPFPC/RWCB, 2=чаще строки по хукам.\n"
          "HeldWeaponTrace=0\n"
          "; Интервал строки held status (мс), по умолчанию 10000; 0=выкл только блок status (хуки при trace>=1 остаются).\n"
          "HeldWeaponStatusIntervalMs=10000\n"
          "; [WeaponAudio]: OpenAL 3D attenuation / EFX (см. README).\n"
          "[WeaponAudio]\n"
          "EfxReverb=1\n"
          "EfxReverbInteriorOnly=1\n"
          "\n"
          "[SkinMode]\n"
          "Selected=\n"
          "SelectedSource=custom\n"
          "StandardSelected=-1\n"
          "RandomFromPools=0\n"
          "SkinRandomIncludeVanilla=0\n"
          "RandomPickMode=random\n\n";

    AppendFirstRunWeaponBodyPoses(text);
    if (!OrcCreateTextFileAtomic(g_iniPath, text) &&
        GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES) {
        OrcLogError("SaveDefaultConfig: cannot create %s", g_iniPath);
    }
}

static OrcMainIniSaveStatus s_mainIniSaveStatus = OrcMainIniSaveStatus::Idle;
static DWORD s_mainIniSaveFlushAtMs = 0;
static constexpr DWORD kMainIniSaveDebounceMs = 450u;
static constexpr DWORD kMainIniSaveRetryMs = 3000u;

OrcMainIniSaveStatus OrcGetMainIniSaveStatus() {
    return s_mainIniSaveStatus;
}

void SaveMainIni() {
    s_mainIniSaveFlushAtMs = GetTickCount() + kMainIniSaveDebounceMs;
    if (s_mainIniSaveStatus == OrcMainIniSaveStatus::Idle)
        s_mainIniSaveStatus = OrcMainIniSaveStatus::Pending;
}

static bool FlushPendingMainIniSaveForce() {
    if (s_mainIniSaveStatus == OrcMainIniSaveStatus::Idle)
        return true;

    std::vector<OrcIniValue> values;
    AppendMainIniValues(values);
    if (!OrcIniWriteValues(g_iniPath, "; OrcOutFit configuration.\n\n", values)) {
        if (s_mainIniSaveStatus != OrcMainIniSaveStatus::Error)
            OrcLogError("SaveMainIni: cannot write %s; retrying", g_iniPath);
        s_mainIniSaveStatus = OrcMainIniSaveStatus::Error;
        s_mainIniSaveFlushAtMs = GetTickCount() + kMainIniSaveRetryMs;
        return false;
    }

    s_mainIniSaveStatus = OrcMainIniSaveStatus::Idle;
    if (g_mainIniDoc.LoadFromFile(g_iniPath)) {
        OrcWeaponAudioConfigApplyFromMainIni(g_mainIniDoc);
        OrcLogReloadFromIniDocument(g_iniPath, g_mainIniDoc);
    }
    OrcLogInfo("SaveMainIni: wrote %s", g_iniPath);
    return true;
}

static void FlushPendingMainIniSave() {
    if (s_mainIniSaveStatus != OrcMainIniSaveStatus::Idle &&
        static_cast<LONG>(GetTickCount() - s_mainIniSaveFlushAtMs) >= 0)
        FlushPendingMainIniSaveForce();
}


static void LoadWeaponOverridesFromIni(const OrcIniDocument& doc,
                                       std::vector<WeaponCfg>& primary, std::vector<WeaponCfg>& secondary) {
    if (!doc.IsLoaded())
        return;
    const auto count = std::min(primary.size(), secondary.size());
    for (int wt = 1; wt < (int)count; ++wt)
        ReadWeaponBodySections(doc, wt, primary[wt], secondary[wt]);
}

void OrcBuildWeaponSkinPresetFromIniDocument(
    const OrcIniDocument& doc,
    const std::vector<WeaponCfg>& baseCfg1,
    const std::vector<WeaponCfg>& baseCfg2,
    std::vector<WeaponCfg>& outW1,
    std::vector<WeaponCfg>& outW2,
    std::vector<HeldWeaponPoseCfg>& outH1,
    std::vector<HeldWeaponPoseCfg>& outH2,
    HeldWeaponCustomOverridesByWeapon* outCustomH1,
    HeldWeaponCustomOverridesByWeapon* outCustomH2) {
    outW1 = baseCfg1;
    outW2 = baseCfg2;
    if (outCustomH1) outCustomH1->assign(outW1.size(), HeldWeaponCustomOverrides{});
    if (outCustomH2) outCustomH2->assign(outW2.size(), HeldWeaponCustomOverrides{});
    if (!doc.IsLoaded()) {
        LoadHeldWeaponPresetFromIni(nullptr, outH1, outH2, outW1);
        return;
    }
    LoadWeaponOverridesFromIni(doc, outW1, outW2);
    LoadHeldWeaponPresetFromIni(&doc, outH1, outH2, outW1);
    if (outCustomH1 && outCustomH2)
        LoadHeldWeaponCustomPresetFromIni(&doc, *outCustomH1, *outCustomH2, outW1.size());
}

bool OrcLoadWeaponPresetFile(const char* fullPath, std::vector<WeaponCfg>& w1, std::vector<WeaponCfg>& w2,
                            std::vector<HeldWeaponPoseCfg>* outHeld1,
                            std::vector<HeldWeaponPoseCfg>* outHeld2,
                            HeldWeaponCustomOverridesByWeapon* outHeldCustom1,
                            HeldWeaponCustomOverridesByWeapon* outHeldCustom2) {
    w1 = g_cfg;
    w2 = g_cfg2;
    if (outHeldCustom1) outHeldCustom1->assign(w1.size(), HeldWeaponCustomOverrides{});
    if (outHeldCustom2) outHeldCustom2->assign(w2.size(), HeldWeaponCustomOverrides{});
    const bool defaultOnly = !fullPath || !fullPath[0];
    const auto initial = defaultOnly ? OrcFileSnapshot{OrcFilePresence::Missing, 0} : OrcProbeFileA(fullPath);
    if (initial.presence != OrcFilePresence::Present) {
        if (outHeld1 || outHeld2) {
            std::vector<HeldWeaponPoseCfg> h1, h2;
            LoadHeldWeaponPresetFromIni(nullptr, h1, h2, w1);
            if (outHeld1) *outHeld1 = std::move(h1);
            if (outHeld2) *outHeld2 = std::move(h2);
        }
        return initial.presence == OrcFilePresence::Missing;
    }
    // Editing a preset requires a fresh, stable read, not the runtime's last-good cache.
    OrcIniDocument fresh;
    const OrcIniDocument* presetDoc = &fresh;
    if (!fresh.LoadFromFile(fullPath) || !OrcSameAvailableFileSnapshot(initial, OrcProbeFileA(fullPath))) {
        if (outHeld1 || outHeld2) {
            std::vector<HeldWeaponPoseCfg> h1, h2;
            LoadHeldWeaponPresetFromIni(nullptr, h1, h2, w1);
            if (outHeld1) *outHeld1 = std::move(h1);
            if (outHeld2) *outHeld2 = std::move(h2);
        }
        return false;
    }
    LoadWeaponOverridesFromIni(*presetDoc, w1, w2);
    if (outHeld1 || outHeld2) {
        std::vector<HeldWeaponPoseCfg> h1, h2;
        LoadHeldWeaponPresetFromIni(presetDoc, h1, h2, w1);
        if (outHeld1) *outHeld1 = std::move(h1);
        if (outHeld2) *outHeld2 = std::move(h2);
    }
    if (outHeldCustom1 && outHeldCustom2)
        LoadHeldWeaponCustomPresetFromIni(presetDoc, *outHeldCustom1, *outHeldCustom2, w1.size());
    return true;
}

struct WeaponSkinPresetState {
    uint64_t writeTicks = 0;
    DWORD lastPollMs = 0;
    bool readFailed = false;
    std::vector<WeaponCfg> primary;
    std::vector<WeaponCfg> secondary;
    std::vector<HeldWeaponPoseCfg> heldPrimary;
    std::vector<HeldWeaponPoseCfg> heldSecondary;
    HeldWeaponCustomOverridesByWeapon customPrimary;
    HeldWeaponCustomOverridesByWeapon customSecondary;
};

static std::unordered_map<std::string, WeaponSkinPresetState> g_weaponSkinPresets;
static std::unordered_map<std::string, OrcWeaponSkinIniPathState> g_weaponSkinIniPaths;
static constexpr DWORD kWeaponSkinIniMtimePollIntervalMs = 750u;

/// Выбранный в UI `Weapons\<picker>.ini` тот же файл, что и у ped (`lookup` / сырой DFF), даже при рассинхроне строк
/// (`SkinAlwaysSelected` → «orc», `LoadPedObject` → «TRUTH»).
static bool OrcWeaponUiPickerMatchesPedWeaponsIni(CPed* ped, const char* pickerDffRaw) {
    if (!ped || !pickerDffRaw || !pickerDffRaw[0])
        return false;
    const std::string pickLower = OrcToLowerAscii(std::string(pickerDffRaw));
    const std::string lookupLower = OrcToLowerAscii(GetWeaponSkinIniLookupName(ped));
    const std::string rawLower = OrcToLowerAscii(GetPedStdSkinDffName(ped));
    if (!pickLower.empty() && !lookupLower.empty() && pickLower == lookupLower)
        return true;
    if (!pickLower.empty() && !rawLower.empty() && pickLower == rawLower)
        return true;

    char pathPick[MAX_PATH]{};
    if (!ResolveWeaponsIniForSkinDff(pickerDffRaw, pathPick, sizeof(pathPick)))
        return false;

    char pathOther[MAX_PATH]{};
    if (!lookupLower.empty() && ResolveWeaponsIniForSkinDff(lookupLower.c_str(), pathOther, sizeof(pathOther))) {
        if (_stricmp(pathPick, pathOther) == 0)
            return true;
    }
    if (!rawLower.empty() && ResolveWeaponsIniForSkinDff(rawLower.c_str(), pathOther, sizeof(pathOther))) {
        if (_stricmp(pathPick, pathOther) == 0)
            return true;
    }
    return false;
}

bool OrcWeaponUiLivePreviewMatchesPedWeaponsIni(CPed* ped) {
    if (!ped || !g_livePreviewHeldActive)
        return false;
    return OrcWeaponUiPickerMatchesPedWeaponsIni(ped, g_livePreviewHeldSkinDff.c_str());
}

// Начать фоновое чтение локального пресета до первого появления оружия.
static constexpr int kWeaponSkinRuntimePrewarmDelayFrames = 12;
static int s_weaponSkinRuntimePrewarmFramesLeft = -1;
static DWORD s_runtimePrewarmPhaseStartedTick = 0;
static DWORD s_runtimePrewarmLastPoll = 0;

void InvalidatePerSkinWeaponCache() {
    OrcWeaponSkinPresetInvalidateAsyncState();
    g_weaponSkinPresets.clear();
    g_weaponSkinIniPaths.clear();
    s_weaponSkinRuntimePrewarmFramesLeft = kWeaponSkinRuntimePrewarmDelayFrames;
    s_runtimePrewarmPhaseStartedTick = 0;
    s_runtimePrewarmLastPoll = 0;
}

std::string GetPedStdSkinDffName(CPed* ped) {
    if (!ped) return {};
    if (const char* hook = OrcTryGetPedModelNameById((int)ped->m_nModelIndex))
        return std::string(hook);
    if (ped->IsPlayer()) {
        auto* pl = reinterpret_cast<CPlayerPed*>(ped);
        CPlayerInfo* pi = pl->GetPlayerInfoForThisPlayerPed();
        if (pi && pi->m_szSkinName[0])
            return std::string(pi->m_szSkinName, strnlen_s(pi->m_szSkinName, sizeof(pi->m_szSkinName)));
    }
    return {};
}

std::string GetWeaponSkinIniLookupName(CPed* ped) {
    std::string dff = GetPedStdSkinDffName(ped);
    CPlayerPed* pl = FindPlayerPed(0);
    const bool isLocal = ped && pl && ped == pl;

    if (isLocal && g_skinLocalPreferSelected) {
        if (g_skinModeEnabled) {
            if (const char* selected = OrcGetSelectedManualSkinDffName())
                return selected;
            return dff;
        }
        if (g_skinSelectedSource == SKIN_SELECTED_CUSTOM) {
            if (!g_skinSelectedName.empty())
                return g_skinSelectedName;
        } else if (g_skinSelectedSource == SKIN_SELECTED_STANDARD && g_standardSkinSelectedModelId >= 0) {
            if (const char* n = OrcTryGetPedModelNameById(g_standardSkinSelectedModelId))
                return std::string(n);
        }
    }

    if (dff.empty() && isLocal && !g_skinSelectedName.empty() && g_skinSelectedSource == SKIN_SELECTED_CUSTOM)
        return g_skinSelectedName;

    if (dff.empty() && isLocal && g_skinSelectedSource == SKIN_SELECTED_STANDARD && g_standardSkinSelectedModelId >= 0) {
        if (const char* n = OrcTryGetPedModelNameById(g_standardSkinSelectedModelId))
            return std::string(n);
    }

    return dff;
}

bool ResolveWeaponsIniForSkinDff(const char* skinDffName, char* outPath, size_t outPathChars) {
    if (!skinDffName || !skinDffName[0] || !outPath || outPathChars == 0)
        return false;
    outPath[0] = 0;
    if (!OrcIsSafeWindowsFileStem(skinDffName))
        return false;

    const std::string key = OrcToLowerAscii(skinDffName);
    auto& cached = g_weaponSkinIniPaths[key];
    const auto& resolved = cached.Resolve(GetTickCount(), kWeaponSkinIniMtimePollIntervalMs, [&]() -> std::string {
        const std::string filename = std::string(skinDffName) + ".ini";
        const std::string path = OrcJoinPath(g_gameWeaponsDir, filename);
        WIN32_FIND_DATAA data{};
        const HANDLE found = FindFirstFileA(path.c_str(), &data);
        if (found != INVALID_HANDLE_VALUE) {
            FindClose(found);
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && _stricmp(data.cFileName, filename.c_str()) == 0)
                return OrcJoinPath(g_gameWeaponsDir, data.cFileName);
        } else {
            const DWORD error = GetLastError();
            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
                OrcLogError("weapon skin preset: cannot resolve %s (error %lu)", path.c_str(), error);
            }
        }
        return {};
    });
    return !resolved.empty() && _snprintf_s(outPath, outPathChars, _TRUNCATE, "%s", resolved.c_str()) >= 0;
}

bool ResolveWeaponsPresetIniForPed(CPed* ped, char* outPath, size_t outPathChars, std::string* outKeyLower) {
    if (!ped || !outPath || outPathChars == 0)
        return false;
    outPath[0] = 0;
    if (outKeyLower)
        outKeyLower->clear();

    const auto tryName = [&](const std::string& name) {
        if (name.empty() || !ResolveWeaponsIniForSkinDff(name.c_str(), outPath, outPathChars))
            return false;
        if (outKeyLower)
            *outKeyLower = OrcToLowerAscii(name);
        return true;
    };
    const std::string raw = GetPedStdSkinDffName(ped);
    if (tryName(raw))
        return true;
    const std::string selected = GetWeaponSkinIniLookupName(ped);
    return _stricmp(raw.c_str(), selected.c_str()) != 0 && tryName(selected);
}

static const WeaponSkinPresetState* GetWeaponSkinPreset(const std::string& key, const char* iniPath) {
    auto [entry, inserted] = g_weaponSkinPresets.try_emplace(key);
    auto& preset = entry->second;
    const DWORD now = GetTickCount();
    if (inserted || now - preset.lastPollMs >= kWeaponSkinIniMtimePollIntervalMs) {
        preset.lastPollMs = now;
        OrcWeaponSkinPresetEnqueueLoad(key, iniPath, preset.writeTicks);
    }
    return preset.writeTicks != 0 ? &preset : nullptr;
}

void OrcWeaponSkinPresetDrainCompletedLoads() {
    OrcWeaponSkinPresetLoaded result;
    // Bound the amount of preset merging work in a single GTA frame.
    for (unsigned applied = 0; applied < 8 && OrcWeaponSkinPresetTryPopCompleted(result); ++applied) {
        auto entry = g_weaponSkinPresets.find(result.skinKey);
        if (entry == g_weaponSkinPresets.end())
            continue;
        if (result.status == OrcWeaponSkinPresetLoadStatus::Missing) {
            g_weaponSkinIniPaths.erase(result.skinKey);
            g_weaponSkinPresets.erase(entry);
            continue;
        }
        auto& preset = entry->second;
        if (result.status == OrcWeaponSkinPresetLoadStatus::Unreadable) {
            if (!preset.readFailed)
                OrcLogError("weapon skin preset: cannot read %s.ini; retrying", result.skinKey.c_str());
            preset.readFailed = true;
            continue;
        }
        OrcBuildWeaponSkinPresetFromIniDocument(result.doc, g_cfg, g_cfg2, preset.primary, preset.secondary,
            preset.heldPrimary, preset.heldSecondary, &preset.customPrimary, &preset.customSecondary);
        preset.writeTicks = result.writeTicks;
        preset.readFailed = false;
        OrcLogInfo("weapon skin preset: applied %s.ini", result.skinKey.c_str());
    }
}

static void OrcWeaponSkinRuntimeCachesPrewarmOnIdle() {
    if (!g_enabled)
        return;
    if (s_weaponSkinRuntimePrewarmFramesLeft < 0)
        return;
    if (s_weaponSkinRuntimePrewarmFramesLeft > 0) {
        --s_weaponSkinRuntimePrewarmFramesLeft;
        if (s_weaponSkinRuntimePrewarmFramesLeft != 0)
            return;
        s_runtimePrewarmPhaseStartedTick = GetTickCount();
    }
    if (s_runtimePrewarmPhaseStartedTick == 0)
        s_runtimePrewarmPhaseStartedTick = GetTickCount();

    const DWORD now = GetTickCount();
    if (s_runtimePrewarmLastPoll && now - s_runtimePrewarmLastPoll < kWeaponSkinIniMtimePollIntervalMs)
        return;
    s_runtimePrewarmLastPoll = now;
    const DWORD phaseElapsed = now - s_runtimePrewarmPhaseStartedTick;

    CPlayerPed* ped = FindPlayerPed(0);
    if (!ped) {
        if (phaseElapsed > 120000u) {
            OrcLogInfo("weapon skin runtime: prewarm abandoned (no local ped for 120s)");
            s_weaponSkinRuntimePrewarmFramesLeft = -1;
            s_runtimePrewarmPhaseStartedTick = 0;
        }
        return;
    }

    char wpath[MAX_PATH];
    std::string presetKey;
    if (!ResolveWeaponsPresetIniForPed(ped, wpath, sizeof(wpath), &presetKey)) {
        OrcLogInfoThrottled(
            507,
            8000u,
            "weapon skin runtime: prewarm waiting (no preset path yet) raw=%s sel=%s",
            GetPedStdSkinDffName(ped).c_str(),
            GetWeaponSkinIniLookupName(ped).c_str());
        if (phaseElapsed > 60000u) {
            OrcLogInfo(
                "weapon skin runtime: prewarm abandoned after 60s (no Weapons\\<skin>.ini) raw=%s sel=%s",
                GetPedStdSkinDffName(ped).c_str(),
                GetWeaponSkinIniLookupName(ped).c_str());
            s_weaponSkinRuntimePrewarmFramesLeft = -1;
            s_runtimePrewarmPhaseStartedTick = 0;
        }
        return;
    }

    (void)GetWeaponSkinPreset(presetKey, wpath);
    s_weaponSkinRuntimePrewarmFramesLeft = -1;
    s_runtimePrewarmPhaseStartedTick = 0;
}

const WeaponCfg& GetWeaponCfgForPed(CPed* ped, int wt) {
    static const WeaponCfg fallback{};
    if (!ped || wt < 0 || wt >= (int)g_cfg.size()) return fallback;
    if (g_livePreviewWeaponsActive &&
        OrcWeaponUiPickerMatchesPedWeaponsIni(ped, g_livePreviewWeaponSkinDff.c_str()) &&
        wt < (int)g_livePreviewWeapon1.size()) {
        return g_livePreviewWeapon1[wt];
    }
    char wpath[MAX_PATH];
    std::string presetKey;
    if (!ResolveWeaponsPresetIniForPed(ped, wpath, sizeof(wpath), &presetKey))
        return g_cfg[wt];
    const auto* preset = GetWeaponSkinPreset(presetKey, wpath);
    return preset && wt < (int)preset->primary.size() ? preset->primary[wt] : g_cfg[wt];
}

const WeaponCfg& GetWeaponCfg2ForPed(CPed* ped, int wt) {
    static const WeaponCfg fallback{};
    if (!ped || wt < 0 || wt >= (int)g_cfg2.size()) return fallback;
    if (g_livePreviewWeaponsActive &&
        OrcWeaponUiPickerMatchesPedWeaponsIni(ped, g_livePreviewWeaponSkinDff.c_str()) &&
        wt < (int)g_livePreviewWeapon2.size()) {
        return g_livePreviewWeapon2[wt];
    }
    char wpath[MAX_PATH];
    std::string presetKey;
    if (!ResolveWeaponsPresetIniForPed(ped, wpath, sizeof(wpath), &presetKey))
        return g_cfg2[wt];
    const auto* preset = GetWeaponSkinPreset(presetKey, wpath);
    return preset && wt < (int)preset->secondary.size() ? preset->secondary[wt] : g_cfg2[wt];
}

static const HeldWeaponPoseCfg g_heldPoseFallback{};

const HeldWeaponPoseCfg& GetHeldPoseForPed(CPed* ped, int wt, bool secondary,
    const std::string* drawKey) {
    if (!ped || wt < 0 || wt >= (int)g_cfg.size())
        return g_heldPoseFallback;
    const auto logPoseDecision = [&](int logId, const char* source, const char* detail, const char* replKey, const HeldWeaponPoseCfg* pose) {
        if (!g_heldPoseDebug || g_orcLogLevel < OrcLogLevel::Info)
            return;
        OrcLogInfoThrottled(logId, 5000u,
            "held pose: source=%s pedRef=%d wt=%d secondary=%d detail=%s replKey=%s liveAct=%d liveForced=%d liveWt=%d liveKey=%s en=%d xyz=%.3f %.3f %.3f rot=%.2f %.2f %.2f sc=%.3f",
            source ? source : "-", OrcSafeGetPedRef(ped), wt, secondary ? 1 : 0, detail ? detail : "-",
            (replKey && replKey[0]) ? replKey : "-", g_livePreviewHeldActive ? 1 : 0,
            g_livePreviewHeldCustomForceActive ? 1 : 0, g_livePreviewHeldCustomWeaponType,
            g_livePreviewHeldCustomKey.empty() ? "-" : g_livePreviewHeldCustomKey.c_str(),
            pose ? (pose->enabled ? 1 : 0) : -1,
            pose ? pose->x : 0.0f, pose ? pose->y : 0.0f, pose ? pose->z : 0.0f,
            pose ? (pose->rx / D2R) : 0.0f, pose ? (pose->ry / D2R) : 0.0f, pose ? (pose->rz / D2R) : 0.0f,
            pose ? pose->scale : 0.0f);
    };
    std::string capturedKey;
    if (!drawKey) {
        OrcGetHeldReplacementKeyForPed(ped, wt, capturedKey);
        drawKey = &capturedKey;
    }
    const std::string& activeReplKeyLower = *drawKey;
    if (g_livePreviewHeldActive &&
        wt == g_livePreviewHeldBaseWeaponType &&
        secondary == g_livePreviewHeldUseSecondary &&
        OrcWeaponUiPickerMatchesPedWeaponsIni(ped, g_livePreviewHeldSkinDff.c_str())) {
        const bool liveCustomForced =
            g_livePreviewHeldCustomForceActive &&
            wt == g_livePreviewHeldCustomWeaponType &&
            !g_livePreviewHeldCustomKey.empty() &&
            g_livePreviewHeldCustomKey == activeReplKeyLower;
        if (liveCustomForced) {
            const HeldWeaponCustomOverridesByWeapon& tbl =
                g_livePreviewHeldUseSecondary ? g_livePreviewHeldCustom2 : g_livePreviewHeldCustom1;
            if (wt < (int)tbl.size()) {
                auto it = tbl[(size_t)wt].find(g_livePreviewHeldCustomKey);
                if (it != tbl[(size_t)wt].end()) {
                    logPoseDecision(971, "liveCustom", "forced custom hit", g_livePreviewHeldCustomKey.c_str(), &it->second);
                    return it->second;
                }
                if (g_heldPoseDebug && g_orcLogLevel >= OrcLogLevel::Info) {
                    OrcLogInfoThrottled(970, 5000u,
                        "held pose: live custom forced but key missing -> runtime fallback pedRef=%d wt=%d key=%s",
                        OrcSafeGetPedRef(ped), wt, g_livePreviewHeldCustomKey.c_str());
                }
            }
        }
        const std::vector<HeldWeaponPoseCfg>& buf = g_livePreviewHeldUseSecondary ? g_livePreviewHeld2 : g_livePreviewHeld1;
        if (!g_livePreviewHeldCustomForceActive && wt < (int)buf.size()) {
            logPoseDecision(972, "liveBase", "live held base pose", "", &buf[(size_t)wt]);
            return buf[(size_t)wt];
        }
    }
    char wpath[MAX_PATH];
    std::string presetKey;
    if (!ResolveWeaponsPresetIniForPed(ped, wpath, sizeof(wpath), &presetKey)) {
        logPoseDecision(973, "fallback", "no preset ini", "", nullptr);
        return g_heldPoseFallback;
    }
    const auto* preset = GetWeaponSkinPreset(presetKey, wpath);
    if (!preset) {
        logPoseDecision(975, "fallback", "preset pending", activeReplKeyLower.c_str(), nullptr);
        return g_heldPoseFallback;
    }
    const auto& custom = secondary ? preset->customSecondary : preset->customPrimary;
    if (!activeReplKeyLower.empty() && wt < (int)custom.size()) {
        auto pose = custom[wt].find(activeReplKeyLower);
        if (pose != custom[wt].end()) {
            logPoseDecision(974, "diskCustom", "custom hit for drawn mesh", activeReplKeyLower.c_str(), &pose->second);
            return pose->second;
        }
    }
    const auto& base = secondary ? preset->heldSecondary : preset->heldPrimary;
    if (wt >= (int)base.size())
        return g_heldPoseFallback;
    logPoseDecision(976, "diskBase", "base held section", activeReplKeyLower.c_str(), &base[wt]);
    return base[wt];
}

void OrcClearUiLivePreview() {
    g_livePreviewObjectActive = false;
    g_livePreviewObjectIniPath.clear();
    g_livePreviewObjectSkinDff.clear();
    g_livePreviewStandardObjectActive = false;
    g_livePreviewStandardObjectSkinDff.clear();
    g_livePreviewWeaponsActive = false;
    g_livePreviewWeaponSkinDff.clear();
    g_livePreviewWeapon1.clear();
    g_livePreviewWeapon2.clear();
    g_livePreviewHeldActive = false;
    g_livePreviewHeldSkinDff.clear();
    g_livePreviewHeld1.clear();
    g_livePreviewHeld2.clear();
    g_livePreviewHeldCustom1.clear();
    g_livePreviewHeldCustom2.clear();
    g_livePreviewHeldCustomKey.clear();
    g_livePreviewHeldCustomWeaponType = 0;
    g_livePreviewHeldCustomForceActive = false;
    g_livePreviewHeldBaseWeaponType = 0;
    g_livePreviewHeldBaseForceVanilla = false;
    g_livePreviewHeldUseSecondary = false;
}

// Queued from UI; applied at the start of drawingEvent (see ApplyPendingLocalPlayerModel).
static int g_pendingLocalPedModelId = -1;

bool OrcApplyLocalPlayerModelById(int modelId) {
    if (!OrcIsValidStandardSkinModel(modelId)) return false;
    g_pendingLocalPedModelId = modelId;
    return true;
}

int OrcGetLocalPlayerModelId() {
    CPlayerPed* ped = FindPlayerPed(0);
    return ped ? (int)ped->m_nModelIndex : -1;
}

static void AppendFormat(std::string& out, const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    out += buf;
}

static bool NearlyEqualCfgFloat(float a, float b) {
    return std::fabs(a - b) < 1e-4f;
}

static bool WeaponBodyMatchesRef(const WeaponCfg& c, const WeaponCfg& ref) {
    if (c.enabled != ref.enabled) return false;
    if (c.boneId != ref.boneId) return false;
    if (!NearlyEqualCfgFloat(c.x, ref.x) || !NearlyEqualCfgFloat(c.y, ref.y) || !NearlyEqualCfgFloat(c.z, ref.z))
        return false;
    if (!NearlyEqualCfgFloat(c.rx, ref.rx) || !NearlyEqualCfgFloat(c.ry, ref.ry) || !NearlyEqualCfgFloat(c.rz, ref.rz))
        return false;
    return NearlyEqualCfgFloat(c.scale, ref.scale);
}

static bool HeldPoseMatchesRef(const HeldWeaponPoseCfg& h, const HeldWeaponPoseCfg& ref) {
    if (h.enabled != ref.enabled) return false;
    if (!NearlyEqualCfgFloat(h.x, ref.x) || !NearlyEqualCfgFloat(h.y, ref.y) || !NearlyEqualCfgFloat(h.z, ref.z))
        return false;
    if (!NearlyEqualCfgFloat(h.rx, ref.rx) || !NearlyEqualCfgFloat(h.ry, ref.ry) || !NearlyEqualCfgFloat(h.rz, ref.rz))
        return false;
    return NearlyEqualCfgFloat(h.scale, ref.scale);
}

static void AppendWeaponSectionTextPartial(std::string& out, const char* section, const WeaponCfg& c,
                                          const HeldWeaponPoseCfg* held, bool writeBody, bool writeHeldBlock) {
    if (!writeBody && !writeHeldBlock)
        return;
    out += "[";
    out += section ? section : "";
    out += "]\n";
    if (writeBody) {
        AppendFormat(out,
            "Enabled=%d\n"
            "Bone=%d\n"
            "OffsetX=%.3f\n"
            "OffsetY=%.3f\n"
            "OffsetZ=%.3f\n"
            "RotationX=%.2f\n"
            "RotationY=%.2f\n"
            "RotationZ=%.2f\n"
            "Scale=%.3f\n",
            c.enabled ? 1 : 0,
            c.boneId,
            c.x, c.y, c.z,
            c.rx / D2R, c.ry / D2R, c.rz / D2R,
            c.scale);
    }
    if (writeHeldBlock && held) {
        AppendFormat(out,
            "HeldEnabled=%d\n"
            "HeldOffsetX=%.3f\n"
            "HeldOffsetY=%.3f\n"
            "HeldOffsetZ=%.3f\n"
            "HeldRotationX=%.2f\n"
            "HeldRotationY=%.2f\n"
            "HeldRotationZ=%.2f\n"
            "HeldScale=%.3f\n",
            held->enabled ? 1 : 0,
            held->x, held->y, held->z,
            held->rx / D2R, held->ry / D2R, held->rz / D2R,
            held->scale);
    }
    out += "\n";
}

static void AppendFirstRunWeaponBodyPoses(std::string& text) {
    for (const auto& pose : kOrcFirstRunWeaponBodyPoses) {
        char section[32];
        _snprintf_s(section, _TRUNCATE, "Weapon%d%s", static_cast<int>(pose.weaponType), pose.secondary ? "_2" : "");
        const WeaponCfg cfg{
            true, pose.boneId, pose.x, pose.y, pose.z,
            pose.rxDeg * D2R, pose.ryDeg * D2R, pose.rzDeg * D2R, pose.scale
        };
        AppendWeaponSectionTextPartial(text, section, cfg, nullptr, true, false);
    }
}

static void AppendWeaponBodyIniValues(std::vector<OrcIniValue>& values, const char* section, const WeaponCfg& cfg) {
    AddIniInt(values, section, "Enabled", cfg.enabled ? 1 : 0);
    AddIniInt(values, section, "Bone", cfg.boneId);
    AddIniFloat(values, section, "OffsetX", cfg.x, "%.3f");
    AddIniFloat(values, section, "OffsetY", cfg.y, "%.3f");
    AddIniFloat(values, section, "OffsetZ", cfg.z, "%.3f");
    AddIniFloat(values, section, "RotationX", cfg.rx / D2R, "%.2f");
    AddIniFloat(values, section, "RotationY", cfg.ry / D2R, "%.2f");
    AddIniFloat(values, section, "RotationZ", cfg.rz / D2R, "%.2f");
    AddIniFloat(values, section, "Scale", cfg.scale, "%.3f");
}

static bool SaveGlobalWeaponBodyPoses(const std::vector<WeaponCfg>& w1, const std::vector<WeaponCfg>& w2) {
    std::vector<OrcIniValue> values;
    const auto count = std::min({w1.size(), w2.size(), g_cfg.size(), g_cfg2.size()});
    // Model names may be shared by multiple weapon types. The numeric sections
    // are unique per type and LoadConfig reads them after the named sections.
    for (int wt : g_availableWeaponTypes) {
        if (wt <= 0 || static_cast<size_t>(wt) >= count)
            continue;

        char primary[32], secondary[32];
        _snprintf_s(primary, _TRUNCATE, "Weapon%d", wt);
        _snprintf_s(secondary, _TRUNCATE, "Weapon%d_2", wt);
        if (!WeaponBodyMatchesRef(w1[wt], g_cfg[wt]) || HasWeaponSection(primary, g_mainIniDoc))
            AppendWeaponBodyIniValues(values, primary, w1[wt]);
        if (!WeaponBodyMatchesRef(w2[wt], g_cfg2[wt]) || HasWeaponSection(secondary, g_mainIniDoc))
            AppendWeaponBodyIniValues(values, secondary, w2[wt]);
    }

    if (!OrcIniWriteValues(g_iniPath, "; OrcOutFit configuration.\n\n", values)) {
        OrcLogError("SaveGlobalWeaponBodyPoses: cannot write %s", g_iniPath);
        return false;
    }
    if (!values.empty()) {
        g_mainIniDoc.LoadFromFile(g_iniPath);
        OrcLogInfo("SaveGlobalWeaponBodyPoses: wrote %s", g_iniPath);
    }
    return true;
}

bool SaveAllWeaponsToIniFile(const char* iniPath, const std::vector<WeaponCfg>& w1, const std::vector<WeaponCfg>& w2,
                            const std::vector<HeldWeaponPoseCfg>* held1,
                            const std::vector<HeldWeaponPoseCfg>* held2,
                            const HeldWeaponCustomOverridesByWeapon* heldCustom1,
                            const HeldWeaponCustomOverridesByWeapon* heldCustom2) {
    if (!iniPath || !iniPath[0] || w1.size() <= 1 || w2.size() <= 1)
        return false;
    if (_stricmp(iniPath, g_iniPath) == 0)
        return SaveGlobalWeaponBodyPoses(w1, w2);

    const bool writeHeld = held1 && held2 && held1->size() >= w1.size() && held2->size() >= w2.size();
    const HeldWeaponPoseCfg heldRef{};
    const bool writeHeldCustom =
        heldCustom1 && heldCustom2 && heldCustom1->size() >= w1.size() && heldCustom2->size() >= w2.size();
    const bool skinDiffMode =
        w1.size() <= g_cfg.size() && w2.size() <= g_cfg2.size() && w1.size() == w2.size();

    std::string text;
    text.reserve(8192 + (w1.size() + w2.size()) * 256);
    if (skinDiffMode) {
        text += "; OrcOutFit weapon preset — only sections that differ from global OrcOutFit.ini (on-body weapon) "
                "and from default held pose (Held off, scale 1.0).\n";
        text += "; [WeaponN] and [WeaponN_2] store the primary and secondary poses for weapon type N.\n\n";
    } else {
        text += "; OrcOutFit weapon preset (same section layout as OrcOutFit.ini).\n\n";
    }

    bool anyWeaponSection = false;
    int diffSlotCount = 0;

    for (int wt = 1; wt < (int)w1.size() && wt < (int)w2.size(); wt++) {
        const WeaponCfg& c = w1[wt];
        const HeldWeaponPoseCfg* ph1 = writeHeld ? &(*held1)[(size_t)wt] : nullptr;
        const WeaponCfg& c2 = w2[wt];
        const HeldWeaponPoseCfg* ph2 = writeHeld ? &(*held2)[(size_t)wt] : nullptr;
        const bool body1Diff = !skinDiffMode || !WeaponBodyMatchesRef(c, g_cfg[wt]);
        const bool body2Diff = !skinDiffMode || !WeaponBodyMatchesRef(c2, g_cfg2[wt]);
        const bool held1Diff = ph1 && (!skinDiffMode || !HeldPoseMatchesRef(*ph1, heldRef));
        const bool held2Diff = ph2 && (!skinDiffMode || !HeldPoseMatchesRef(*ph2, heldRef));
        if (body1Diff || held1Diff) {
            char section[32];
            _snprintf_s(section, _TRUNCATE, "Weapon%d", wt);
            AppendWeaponSectionTextPartial(text, section, c, ph1, body1Diff, held1Diff);
            anyWeaponSection = true;
        }
        if (body2Diff || held2Diff) {
            char section[32];
            _snprintf_s(section, _TRUNCATE, "Weapon%d_2", wt);
            AppendWeaponSectionTextPartial(text, section, c2, ph2, body2Diff, held2Diff);
            anyWeaponSection = true;
        }
        if (body1Diff || held1Diff || body2Diff || held2Diff)
            diffSlotCount++;
    }

    if (writeHeldCustom) {
        for (int wt = 1; wt < (int)w1.size() && wt < (int)w2.size(); ++wt) {
            const auto& c1 = (*heldCustom1)[(size_t)wt];
            const auto& c2 = (*heldCustom2)[(size_t)wt];
            for (const auto& kv : c1) {
                const std::string sec = "Weapon" + std::to_string(wt) + ".Custom." + kv.first;
                if (!OrcIniSafeSectionName(sec)) {
                    OrcLogError("SaveAllWeaponsToIniFile: invalid custom section name");
                    return false;
                }
                AppendWeaponSectionTextPartial(text, sec.c_str(), w1[(size_t)wt], &kv.second, false, true);
                anyWeaponSection = true;
            }
            for (const auto& kv : c2) {
                const std::string sec = "Weapon" + std::to_string(wt) + "_2.Custom." + kv.first;
                if (!OrcIniSafeSectionName(sec)) {
                    OrcLogError("SaveAllWeaponsToIniFile: invalid custom section name");
                    return false;
                }
                AppendWeaponSectionTextPartial(text, sec.c_str(), w2[(size_t)wt], &kv.second, false, true);
                anyWeaponSection = true;
            }
        }
    }

    if (skinDiffMode && !anyWeaponSection)
        text += "; (no per-slot overrides in this file — runtime uses global OrcOutFit.ini for all weapon slots.)\n\n";

    if (!OrcWriteTextFileAtomic(iniPath, text)) {
        OrcLogError("SaveAllWeaponsToIniFile: cannot write %s", iniPath);
        return false;
    }
    OrcIniCacheInvalidatePath(iniPath);
    if (skinDiffMode)
        OrcLogInfo("SaveAllWeaponsToIniFile: skin diff preset written %s (slots with overrides: %d)", iniPath,
            diffSlotCount);
    return true;
}

static bool TrySetLocalPlayerModel(CPlayerPed* player, int modelId) {
    __try {
        return OrcSkinNativeChangeBaseModel(player, modelId);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("ApplyPendingLocalPlayerModel: model %d change SEH ex=0x%08X", modelId, GetExceptionCode());
        return false;
    }
}

static void ApplyPendingLocalPlayerModel() {
    if (g_pendingLocalPedModelId < 0) return;

    CPlayerPed* p = FindPlayerPed(0);
    if (OrcSkinNativeIsPedModelChangeUnsafe(p))
        return;

    const int modelId = g_pendingLocalPedModelId;
    g_pendingLocalPedModelId = -1;
    if (!OrcIsValidStandardSkinModel(modelId)) {
        OrcLogError("ApplyPendingLocalPlayerModel: model %d is missing or is not MODEL_INFO_PED", modelId);
        return;
    }

    const int previousModelId = p->m_nModelIndex;
    RwObject* previousObject = p->m_pRwObject;
    if (modelId == previousModelId && previousObject)
        return;

    if (!CStreaming::HasModelLoaded(modelId)) {
        CStreaming::RequestModel(modelId, DEFAULT);
        CStreaming::LoadAllRequestedModels(false);
    }
    const auto* model = CModelInfo::GetModelInfo(modelId);
    if (!CStreaming::HasModelLoaded(modelId) || !model || !model->m_pRwObject) {
        OrcLogError("ApplyPendingLocalPlayerModel: model %d unavailable after streaming", modelId);
        return;
    }

    OrcWeaponClearLocalRendered();
    const bool applied = TrySetLocalPlayerModel(p, modelId);
    if (!applied) {
        OrcLogError("ApplyPendingLocalPlayerModel: model %d failed, previous model %d", modelId, previousModelId);
        return;
    }
    InvalidatePerSkinWeaponCache();
    InvalidateObjectSkinParamCache();
    InvalidateStandardObjectSkinParamCache();
    OrcObjectsDestroyAllStandardInstances();
    OrcLogInfo("ApplyPendingLocalPlayerModel: set local ped model id=%d", modelId);
}




static void ReleaseRuntimeAttachmentInstances() {
    OrcRestoreWeaponTextureOverrides();
    OrcTextureRemapClearRuntimeState();
    OrcWeaponClearLocalRendered();
    OrcWeaponClearOtherPedsRendered();
    OrcDestroyAllHeldWeaponReplacementInstances();
    OrcSkinsReleaseAssets();
    OrcSkinNativeClearRuntimeState();
    OrcObjectsReleaseAllInstances();
}

static void MaintainHeldWeaponInstances() {
    OrcPruneHeldWeaponReplacementInstances();
}

static void CollectNearbyPeds(CPlayerPed* player, std::vector<CPed*>& outPeds) {
    outPeds.clear();
    if (!player || (!g_renderAllPedsWeapons && !g_renderAllPedsObjects) || !CPools::ms_pPedPool)
        return;

    const auto* pool = CPools::ms_pPedPool;
    if (!pool->m_pObjects || !pool->m_byteMap || pool->m_nSize <= 0)
        return;
    const int poolSize = pool->m_nSize;
    if (poolSize > 0 && outPeds.capacity() < static_cast<size_t>(poolSize))
        outPeds.reserve(static_cast<size_t>(poolSize));
    const CVector& playerPos = player->GetPosition();
    const float radiusSquared = g_renderAllPedsRadius * g_renderAllPedsRadius;
    for (int i = 0; i < poolSize; ++i) {
        CPed* ped = CPools::ms_pPedPool->GetAt(i);
        if (!ped || ped == player || !ped->m_pRwClump)
            continue;
        const CVector& pedPos = ped->GetPosition();
        const float dx = pedPos.x - playerPos.x;
        const float dy = pedPos.y - playerPos.y;
        const float dz = pedPos.z - playerPos.z;
        if ((dx * dx + dy * dy + dz * dz) <= radiusSquared)
            outPeds.push_back(ped);
    }
}

static unsigned NextBodyCacheSyncSerial() {
    static unsigned serial = 0u;
    ++serial;
    if (serial == 0u)
        ++serial;
    return serial;
}

static const char* g_weaponBodyCacheSyncPhase = "idle";

static void SyncWeaponBodyCaches(CPlayerPed* player,
    const std::vector<CPed*>& nearbyPeds,
    bool attachmentSceneRendererAvailable) {
    static std::vector<char> suppress;
    g_weaponBodyCacheSyncPhase = "localInit";
    suppress.assign(g_cfg.size(), 0);
    if (OrcShouldApplyObjectSuppressionToWeaponBody(attachmentSceneRendererAvailable)) {
        g_weaponBodyCacheSyncPhase = "localObjectSuppress";
        OrcObjectsApplyWeaponSuppression(player, &suppress);
    }
    g_weaponBodyCacheSyncPhase = "localHeldSuppress";
    OrcWeaponSuppressBodyForHeldVisualWeapon(player, &suppress);
    g_weaponBodyCacheSyncPhase = "localBodySync";
    OrcSyncPedWeapons(player, g_rendered, &suppress);

    if (!g_renderAllPedsWeapons) {
        OrcWeaponClearOtherPedsRendered();
        g_weaponBodyCacheSyncPhase = "idle";
        return;
    }

    static std::vector<char> remoteSuppress;
    const unsigned syncSerial = NextBodyCacheSyncSerial();
    g_weaponBodyCacheSyncPhase = "remoteInit";
    for (CPed* ped : nearbyPeds) {
        const int pedRef = OrcSafeGetPedRef(ped);
        if (pedRef < 0)
            continue;
        PedWeaponCache& cache = g_otherPedsRendered[pedRef];
        cache.lastSyncSerial = syncSerial;
        remoteSuppress.assign(g_cfg.size(), 0);
        if (OrcShouldApplyObjectSuppressionToWeaponBody(attachmentSceneRendererAvailable)) {
            g_weaponBodyCacheSyncPhase = "remoteObjectSuppress";
            OrcObjectsApplyWeaponSuppression(ped, &remoteSuppress);
        }
        g_weaponBodyCacheSyncPhase = "remoteHeldSuppress";
        OrcWeaponSuppressBodyForHeldVisualWeapon(ped, &remoteSuppress);
        g_weaponBodyCacheSyncPhase = "remoteBodySync";
        OrcSyncPedWeapons(ped, cache.weapons.data(), &remoteSuppress);
    }
    g_weaponBodyCacheSyncPhase = "prune";
    for (auto it = g_otherPedsRendered.begin(); it != g_otherPedsRendered.end();) {
        if (it->second.lastSyncSerial != syncSerial) {
            for (RenderedWeapon& weapon : it->second.weapons)
                OrcDestroyRenderedWeapon(weapon);
            it = g_otherPedsRendered.erase(it);
        } else {
            ++it;
        }
    }
    g_weaponBodyCacheSyncPhase = "idle";
}

static const char* g_attachmentScenePhase = "idle";

// RenderWare callbacks can be supplied by another ASI. Isolate each state
// update so one failure does not prevent restoration of the remaining states.
static bool TrySetAttachmentRenderState(RwRenderState state, int value) {
    __try {
        return RwRenderStateSet(state, reinterpret_cast<void*>(value)) != FALSE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SetAttachmentBaseRenderStates(int cull, int zt, int zw, int shade, int fog) {
    bool ok = TrySetAttachmentRenderState(rwRENDERSTATECULLMODE, cull);
    ok &= TrySetAttachmentRenderState(rwRENDERSTATEZTESTENABLE, zt);
    ok &= TrySetAttachmentRenderState(rwRENDERSTATEZWRITEENABLE, zw);
    ok &= TrySetAttachmentRenderState(rwRENDERSTATESHADEMODE, shade);
    ok &= TrySetAttachmentRenderState(rwRENDERSTATEFOGENABLE, fog);
    return ok;
}

static bool SetAttachmentBlendRenderStates(int vertexAlpha, int srcBlend, int dstBlend, int alphaRef) {
    bool ok = TrySetAttachmentRenderState(rwRENDERSTATEVERTEXALPHAENABLE, vertexAlpha);
    ok &= TrySetAttachmentRenderState(rwRENDERSTATESRCBLEND, srcBlend);
    ok &= TrySetAttachmentRenderState(rwRENDERSTATEDESTBLEND, dstBlend);
    ok &= TrySetAttachmentRenderState(rwRENDERSTATEALPHATESTFUNCTIONREF, alphaRef);
    return ok;
}

static void RenderAttachmentScene(CPlayerPed* player,
    const std::vector<CPed*>& nearbyPeds,
    bool renderBodyWeapons,
    bool renderObjects) {
    static std::vector<char> objectUsed;

    int active = renderBodyWeapons ? 1 : 0;
    if (renderObjects) {
        objectUsed.assign(g_customObjects.size(), 0);
        g_attachmentScenePhase = "objectsPrepass";
        OrcObjectsBeginFrame();
        OrcObjectsPrepassLocalPlayer(player, active, objectUsed);
        if (g_renderStandardObjects && !g_standardObjects.empty())
            active++;
        if (g_renderAllPedsObjects && CPools::ms_pPedPool)
            active++;
    }
    if (!active) {
        if (renderObjects)
            OrcObjectsFinalizeFrame(objectUsed);
        g_attachmentScenePhase = "idle";
        return;
    }

    g_attachmentScenePhase = "rwStateCapture";
    int oldCull = 0, oldZT = 0, oldZW = 0, oldShade = 0, oldFog = 0;
    int oldVertexAlpha = 0, oldSrcBlend = 0, oldDstBlend = 0, oldAlphaRef = 0;
    if (!RwRenderStateGet(rwRENDERSTATECULLMODE, &oldCull) ||
        !RwRenderStateGet(rwRENDERSTATEZTESTENABLE, &oldZT) ||
        !RwRenderStateGet(rwRENDERSTATEZWRITEENABLE, &oldZW) ||
        !RwRenderStateGet(rwRENDERSTATESHADEMODE, &oldShade) ||
        !RwRenderStateGet(rwRENDERSTATEFOGENABLE, &oldFog) ||
        !RwRenderStateGet(rwRENDERSTATEVERTEXALPHAENABLE, &oldVertexAlpha) ||
        !RwRenderStateGet(rwRENDERSTATESRCBLEND, &oldSrcBlend) ||
        !RwRenderStateGet(rwRENDERSTATEDESTBLEND, &oldDstBlend) ||
        !RwRenderStateGet(rwRENDERSTATEALPHATESTFUNCTIONREF, &oldAlphaRef)) {
        OrcLogInfoThrottled(965, 2000, "attachment scene: unable to capture D3D render state");
        if (renderObjects) OrcObjectsFinalizeFrame(objectUsed);
        g_attachmentScenePhase = "idle";
        return;
    }

    bool canRender = true;
    __try {
        g_attachmentScenePhase = "rwStateSetup";
        if (!SetAttachmentBaseRenderStates(rwCULLMODECULLBACK, TRUE, TRUE, rwSHADEMODEGOURAUD, FALSE)) {
            OrcLogInfoThrottled(966, 2000, "attachment scene: unable to set D3D render state");
            if (renderObjects) OrcObjectsFinalizeFrame(objectUsed);
            __leave;
        }

        if (renderBodyWeapons) {
            g_attachmentScenePhase = "weaponBody";
            int rendered = 0;
            __try {
                __try {
                    rendered = OrcRenderCachedBodyWeaponsForAttachmentScene(player);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    static bool bodySceneSehLogged = false;
                    if (!bodySceneSehLogged) {
                        bodySceneSehLogged = true;
                        OrcLogError("weapon body attachment scene SEH ex=0x%08X; objects continue",
                            GetExceptionCode());
                    }
                }
            } __finally {
                // A failed foreign atomic/pipeline must not poison the following object/skin draws.
                canRender = SetAttachmentBaseRenderStates(rwCULLMODECULLBACK, TRUE, TRUE, rwSHADEMODEGOURAUD, FALSE);
                canRender &= SetAttachmentBlendRenderStates(oldVertexAlpha, oldSrcBlend, oldDstBlend, oldAlphaRef);

            }
            OrcLogInfoThrottled(496u,
                5000u,
                "weapon body pass: path=worldAttachment instances=%d",
                rendered);
        }

        if (renderObjects && !canRender) {
            OrcLogInfoThrottled(966, 2000, "attachment scene: unable to restore intermediate D3D render state");
            OrcObjectsFinalizeFrame(objectUsed);
        } else if (renderObjects) {
            g_attachmentScenePhase = "objectsLocal";
            OrcObjectsRenderLocalPlayer(player, objectUsed);
            if (g_renderAllPedsObjects) {
                g_attachmentScenePhase = "objectsRemote";
                for (CPed* ped : nearbyPeds)
                    OrcObjectsRenderForRemotePed(ped, objectUsed);
            }
            g_attachmentScenePhase = "objectsFinalize";
            OrcObjectsFinalizeFrame(objectUsed);
        }
    } __finally {
        g_attachmentScenePhase = "rwStateRestore";
        // `OnDrawingEvent` catches SEH outside this function. Restore the states before control reaches that catch;
        // otherwise one bad DFF or stale RW pointer poisons all later weapon/ped lighting in the frame.
        bool restored = SetAttachmentBaseRenderStates(oldCull, oldZT, oldZW, oldShade, oldFog);
        restored &= SetAttachmentBlendRenderStates(oldVertexAlpha, oldSrcBlend, oldDstBlend, oldAlphaRef);
        if (!restored)
            OrcLogInfoThrottled(966, 2000, "attachment scene: unable to restore one or more D3D render states");

    }
    g_attachmentScenePhase = "idle";
}

int OrcSafeGetPedRef(CPed* ped) {
    auto* pool = CPools::ms_pPedPool;
    if (!ped || g_orcRuntimeShuttingDown || !pool)
        return kOrcInvalidPedRef;
    __try {
        if (!pool->m_pObjects || !pool->m_byteMap)
            return kOrcInvalidPedRef;
        const int index = OrcPedPoolIndex(reinterpret_cast<uintptr_t>(ped),
            reinterpret_cast<uintptr_t>(pool->m_pObjects), pool->GetObjectSize(), pool->m_nSize);
        if (index < 0)
            return kOrcInvalidPedRef;
        const int ref = OrcLivePedRefFromSlot(index, pool->m_byteMap[index].IntValue());
        return OrcGetLivePedAtRef(ref) == ped ? ref : kOrcInvalidPedRef;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return kOrcInvalidPedRef;
    }
}

CPed* OrcSafeGetPed(int pedRef) {
    return OrcGetLivePedAtRef(pedRef);
}

CPed* OrcGetLivePedAtRef(int pedRef) {
    auto* pool = CPools::ms_pPedPool;
    // CPool encodes a free slot in the high bit of the reference's low byte.
    if (g_orcRuntimeShuttingDown || !pool || !OrcPedRefMayBeLive(pedRef))
        return nullptr;
    __try {
        if (!pool->m_pObjects || !pool->m_byteMap)
            return nullptr;
        // The first pool slot may also have generation zero after the counter wraps.
        return pool->GetAtRef(pedRef);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool OrcIsRuntimeShuttingDown() {
    return g_orcRuntimeShuttingDown;
}

static void UpdateGameFrame(bool drawingFallback);
static void UpdateAttachmentScene(bool drawBodyInWorld);

using RenderSceneFn = void(__cdecl*)();
static RenderSceneFn g_originalRenderScene = nullptr;
static bool g_worldAttachmentHookInstalled = false;
static bool g_drawingInitialized = false;

static void __cdecl RenderSceneDetour() {
    g_originalRenderScene();
    if (!g_drawingInitialized || g_orcRuntimeShuttingDown || CMirrors::bRenderingReflection)
        return;

    RwCamera* camera = RwCameraGetCurrentCamera();
    if (!camera || camera != Scene.m_pCamera || !RwCameraGetZRaster(camera))
        return;

    // World and peds have written depth. Post-processing and the HUD can change that buffer.
    UpdateGameFrame(true);
    UpdateAttachmentScene(true);
}

static void InstallWorldAttachmentHook() {
    if (g_worldAttachmentHookInstalled)
        return;

    // Both GTA and SA:MP call this US 1.0 entry. Leave an unknown detour alone.
    constexpr uintptr_t address = 0x53DF40;
    constexpr BYTE expected[] = {0xD9, 0x05, 0x2C, 0x13, 0xC8, 0x00};
    void* target = reinterpret_cast<void*>(address);
    if (GetModuleHandleW(nullptr) != reinterpret_cast<HMODULE>(0x400000) ||
        !ShutdownGuardEntryMatches(target, expected, sizeof(expected))) {
        OrcLogError("world attachments: RenderScene entry differs from GTA SA 1.0 US; body weapons disabled");
        return;
    }

    MH_STATUS status = MH_CreateHook(target, &RenderSceneDetour,
        reinterpret_cast<void**>(&g_originalRenderScene));
    if (status == MH_OK) {
        status = MH_EnableHook(target);
        if (status != MH_OK) {
            MH_RemoveHook(target);
            g_originalRenderScene = nullptr;
        }
    }
    g_worldAttachmentHookInstalled = status == MH_OK;
    if (g_worldAttachmentHookInstalled)
        OrcLogInfo("world attachments: RenderScene hook installed at 0x%08X", static_cast<unsigned>(address));
    else
        OrcLogError("world attachments: RenderScene hook failed (%s); body weapons disabled", MH_StatusToString(status));
}

static void OnInitRw() {
    if (g_orcRuntimeShuttingDown) return;
    // SilentPatch 1.1.34 binds the menu flag through the instruction operand at 0x53E9AD.
    // Stabilize that binding before a generated inline CALL can be misread as a pointer.
    (void)OrcSilentPatchCompatPoll();
    // DllMain других ASI уже завершились: цепляемся после их ранних hooks, а не даём им затереть наш entry.
    EnsureRenderWareShutdownGuardsInstalled();
    OrcWeaponEnsureHeldHooksInstalled();
    OrcWeaponEnsureFireFxHooksInstalled();
    InstallWorldAttachmentHook();
}
static void OnDrawingEvent();
static void OnPedRenderBefore(CPed* ped);
static void OnPedRenderAfter(CPed*);
static void OnD3dLost() {
    if (g_orcRuntimeShuttingDown) return;
    OrcRestoreWeaponTextureOverrides();
    OrcTextureRemapRestoreAll();
    overlay::OnResetBefore();
}
static void OnD3dReset() {
    if (g_orcRuntimeShuttingDown) return;
    OrcRestoreWeaponTextureOverrides();
    OrcTextureRemapRestoreAll();
    overlay::OnResetAfter();
}
static void OnShutdownRw();

static bool g_attachmentSceneRendererHealthy = true;
static bool g_localPlayerLookupDisabledAfterSeh = false;
static bool g_runtimeAttachmentReleaseDisabledAfterSeh = false;
static DWORD g_remotePedCollectionRetryAfterMs = 0u;
static unsigned g_remotePedCollectionFailureCount = 0u;
static DWORD g_remotePedCollectionLastErrorLogMs = 0u;
static DWORD g_heldMaintenanceRetryAfterMs = 0u;
static unsigned g_heldMaintenanceFailureCount = 0u;
static DWORD g_heldMaintenanceLastErrorLogMs = 0u;
static DWORD g_skinNativeUpdateRetryAfterMs = 0u;
static unsigned g_skinNativeUpdateFailureCount = 0u;
static DWORD g_skinNativeUpdateLastErrorLogMs = 0u;
static DWORD g_weaponBodyCacheSyncLastErrorLogMs = 0u;
static DWORD g_attachmentSceneRetryAfterMs = 0u;
static unsigned g_attachmentSceneFailureCount = 0u;
static DWORD g_attachmentSceneLastErrorLogMs = 0u;

static DWORD OrcRuntimeRetryDelayMs(unsigned failureCount) {
    const unsigned shift = (std::min)(failureCount > 0u ? failureCount - 1u : 0u, 4u);
    return (std::min)(250u << shift, 4000u);
}

static bool OrcRuntimeRetryWindowOpen(DWORD retryAfterMs, DWORD nowMs) {
    return retryAfterMs == 0u || static_cast<LONG>(nowMs - retryAfterMs) >= 0;
}

static bool OrcRuntimeFailureNeedsLog(DWORD nowMs, DWORD& lastLogMs) {
    if (lastLogMs != 0u && static_cast<DWORD>(nowMs - lastLogMs) < 10000u)
        return false;
    lastLogMs = nowMs;
    return true;
}

static int OrcLogRuntimePathSeh(
    const char* path,
    const char* phase,
    const char* action,
    EXCEPTION_POINTERS* exceptionInfo) {
    const DWORD code = exceptionInfo && exceptionInfo->ExceptionRecord
        ? exceptionInfo->ExceptionRecord->ExceptionCode
        : 0u;
    void* address = exceptionInfo && exceptionInfo->ExceptionRecord
        ? exceptionInfo->ExceptionRecord->ExceptionAddress
        : nullptr;
    HMODULE module = nullptr;
    if (address) {
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(address),
            &module);
    }
    const uintptr_t rva = module && address
        ? reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(module)
        : 0u;
    char modulePath[MAX_PATH] = {};
    if (!module || GetModuleFileNameA(module, modulePath, MAX_PATH) == 0)
        _snprintf_s(modulePath, _TRUNCATE, "%s", "<unknown>");
    OrcLogError(
        "runtime path SEH: path=%s phase=%s action=%s ex=0x%08X address=%p module=%s base=%p rva=0x%08X",
        path ? path : "unknown",
        phase ? phase : "unknown",
        action ? action : "unknown",
        code,
        address,
        modulePath,
        module,
        static_cast<unsigned>(rva));
    return EXCEPTION_EXECUTE_HANDLER;
}

static int OrcDisableRuntimePathAfterSeh(bool& disabled,
    const char* path,
    const char* phase,
    EXCEPTION_POINTERS* exceptionInfo) {
    disabled = true;
    return OrcLogRuntimePathSeh(path, phase, "disabledForSession", exceptionInfo);
}

static int OrcRemotePedCollectionSehFilter(EXCEPTION_POINTERS* exceptionInfo) {
    ++g_remotePedCollectionFailureCount;
    const DWORD nowMs = GetTickCount();
    g_remotePedCollectionRetryAfterMs = nowMs + OrcRuntimeRetryDelayMs(g_remotePedCollectionFailureCount);
    if (OrcRuntimeFailureNeedsLog(nowMs, g_remotePedCollectionLastErrorLogMs)) {
        return OrcLogRuntimePathSeh("remotePedCollection",
            "poolScan",
            "retryWithBackoff",
            exceptionInfo);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

static int OrcWeaponBodyCacheSyncSehFilter(EXCEPTION_POINTERS* exceptionInfo) {
    const DWORD nowMs = GetTickCount();
    if (OrcRuntimeFailureNeedsLog(nowMs, g_weaponBodyCacheSyncLastErrorLogMs)) {
        return OrcLogRuntimePathSeh("weaponBodyCacheSync",
            g_weaponBodyCacheSyncPhase,
            "retryNextFrame",
            exceptionInfo);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

static int OrcHeldMaintenanceSehFilter(EXCEPTION_POINTERS* exceptionInfo) {
    ++g_heldMaintenanceFailureCount;
    const DWORD nowMs = GetTickCount();
    g_heldMaintenanceRetryAfterMs = nowMs + OrcRuntimeRetryDelayMs(g_heldMaintenanceFailureCount);
    if (OrcRuntimeFailureNeedsLog(nowMs, g_heldMaintenanceLastErrorLogMs)) {
        return OrcLogRuntimePathSeh("heldMaintenance",
            "pruneInstances",
            "retryWithBackoff",
            exceptionInfo);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

static int OrcSkinNativeUpdateSehFilter(EXCEPTION_POINTERS* exceptionInfo) {
    ++g_skinNativeUpdateFailureCount;
    const DWORD nowMs = GetTickCount();
    g_skinNativeUpdateRetryAfterMs = nowMs + OrcRuntimeRetryDelayMs(g_skinNativeUpdateFailureCount);
    if (OrcRuntimeFailureNeedsLog(nowMs, g_skinNativeUpdateLastErrorLogMs)) {
        return OrcLogRuntimePathSeh("skinNativeUpdate",
            "updatePeds",
            "retryWithBackoff",
            exceptionInfo);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

static int OrcAttachmentSceneRenderSehFilter(EXCEPTION_POINTERS* exceptionInfo) {
    g_attachmentSceneRendererHealthy = false;
    ++g_attachmentSceneFailureCount;
    const DWORD nowMs = GetTickCount();
    g_attachmentSceneRetryAfterMs = nowMs + OrcRuntimeRetryDelayMs(g_attachmentSceneFailureCount);
    if (OrcRuntimeFailureNeedsLog(nowMs, g_attachmentSceneLastErrorLogMs)) {
        return OrcLogRuntimePathSeh("attachmentSceneRender",
            g_attachmentScenePhase,
            "retryWithBackoff",
            exceptionInfo);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

static int OrcLocalPlayerLookupSehFilter(EXCEPTION_POINTERS* exceptionInfo) {
    return OrcDisableRuntimePathAfterSeh(g_localPlayerLookupDisabledAfterSeh,
        "localPlayerLookup",
        "FindPlayerPed",
        exceptionInfo);
}

static int OrcRuntimeAttachmentReleaseSehFilter(EXCEPTION_POINTERS* exceptionInfo) {
    return OrcDisableRuntimePathAfterSeh(g_runtimeAttachmentReleaseDisabledAfterSeh,
        "runtimeAttachmentRelease",
        "destroyInstances",
        exceptionInfo);
}

static CPlayerPed* FindAttachmentPlayer() {
    if (!g_enabled || g_localPlayerLookupDisabledAfterSeh)
        return nullptr;
    __try {
        return FindPlayerPed(0);
    } __except (OrcLocalPlayerLookupSehFilter(GetExceptionInformation())) {
        return nullptr;
    }
}

static void MaintainAttachmentRuntime() {
    static bool instancesReleased = false;
    CPlayerPed* player = FindAttachmentPlayer();
    if (!player) {
        // If lookup itself failed, leave possibly related instances to the shutdown path.
        if ((!g_enabled || !g_localPlayerLookupDisabledAfterSeh) &&
            !instancesReleased && !g_runtimeAttachmentReleaseDisabledAfterSeh) {
            __try {
                ReleaseRuntimeAttachmentInstances();
                instancesReleased = true;
            } __except (OrcRuntimeAttachmentReleaseSehFilter(GetExceptionInformation())) {}
        }
        return;
    }
    instancesReleased = false;
    const DWORD nowMs = GetTickCount();
    if (OrcRuntimeRetryWindowOpen(g_heldMaintenanceRetryAfterMs, nowMs)) {
        __try {
            MaintainHeldWeaponInstances();
            g_heldMaintenanceRetryAfterMs = 0u;
            g_heldMaintenanceFailureCount = 0u;
        } __except (OrcHeldMaintenanceSehFilter(GetExceptionInformation())) {}
    }
    if (OrcRuntimeRetryWindowOpen(g_skinNativeUpdateRetryAfterMs, nowMs)) {
        // Native model changes can replace the ped's clump. Run them after stock held rendering.
        __try {
            OrcSkinNativeUpdateForPeds(player);
            g_skinNativeUpdateRetryAfterMs = 0u;
            g_skinNativeUpdateFailureCount = 0u;
        } __except (OrcSkinNativeUpdateSehFilter(GetExceptionInformation())) {}
    }
}

static void UpdateAttachmentScene(bool drawBodyInWorld) {
    CPlayerPed* player = FindAttachmentPlayer();
    if (!player)
        return;

    static std::vector<CPed*> nearbyPeds;
    const DWORD nowMs = GetTickCount();
    if (OrcRuntimeRetryWindowOpen(g_remotePedCollectionRetryAfterMs, nowMs)) {
        __try {
            CollectNearbyPeds(player, nearbyPeds);
            g_remotePedCollectionRetryAfterMs = 0u;
            g_remotePedCollectionFailureCount = 0u;
        } __except (OrcRemotePedCollectionSehFilter(GetExceptionInformation())) {
            nearbyPeds.clear();
        }
    } else {
        nearbyPeds.clear();
    }

    if (drawBodyInWorld) {
        __try {
            SyncWeaponBodyCaches(player, nearbyPeds, g_attachmentSceneRendererHealthy);
        } __except (OrcWeaponBodyCacheSyncSehFilter(GetExceptionInformation())) {}
    }

    const bool renderBodyWeapons = drawBodyInWorld && OrcWeaponHasCachedBodyWeapons();
    const bool renderObjects = OrcRuntimeRetryWindowOpen(g_attachmentSceneRetryAfterMs, nowMs);
    if (OrcShouldEnterAttachmentScene(renderBodyWeapons, renderObjects)) {
        __try {
            RenderAttachmentScene(player, nearbyPeds, renderBodyWeapons, renderObjects);
            if (renderObjects) {
                g_attachmentSceneRendererHealthy = true;
                g_attachmentSceneRetryAfterMs = 0u;
                g_attachmentSceneFailureCount = 0u;
            }
        } __except (OrcAttachmentSceneRenderSehFilter(GetExceptionInformation())) {}
    }
}

static void OnDrawingEvent() {
    if (g_orcRuntimeShuttingDown)
        return;

    if (!g_drawingInitialized) {
        g_drawingInitialized = true;
        __try {
            SetupDefaults();
            SaveDefaultConfig();
            LoadConfig();
            OrcLogInfo("session start: skin path native SetModelIndex");
            OrcLogInfo("paths logfile=%s inifile=%s", OrcLogGetPath(), g_iniPath);
            DiscoverCustomObjectsAndEnsureIni();
            LoadStandardObjectsFromIni();
            DiscoverCustomSkins();
            LoadStandardSkinsFromIni();
            DiscoverWeaponReplacements(false);
            DiscoverWeaponTextures();
            overlay::SetDrawCallback(&OrcUiDraw);
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            OrcLogError("OnDrawingEvent first-frame init: SEH ex=0x%08X, plugin disabled",
                GetExceptionCode());
            g_enabled = false;
            overlay::SetOpen(false);
        }
    }
    // SA:MP can replace Idle's Process call after plugin-sdk installs its event.
    UpdateGameFrame(true);
    OrcWeaponSkinPresetDrainCompletedLoads();
    OrcWeaponsUiPrewarmOnIdle();
    samp_bridge::Poll(&ToggleOverlayFromSamp);
    RefreshActivationRouting();
    overlay::Init();  // no-op after first time
    ApplyPendingLocalPlayerModel();
    // После смены модели педа (Invalidate) — финальный DFF/имя для `ResolveWeaponsPresetIniForPed`.
    OrcWeaponSkinRuntimeCachesPrewarmOnIdle();

    MaintainAttachmentRuntime();
    if (!g_worldAttachmentHookInstalled)
        UpdateAttachmentScene(false);
    overlay::DrawFrame();
    FlushPendingMainIniSave();
}

static void OnPedRenderBefore(CPed* ped) {
    if (g_orcRuntimeShuttingDown)
        return;

    OrcTextureRemapApplyBefore(ped);
    OrcPrepareHeldWeaponBeforeRender(ped);
}

static void OnPedRenderAfter(CPed*) {
    if (g_orcRuntimeShuttingDown)
        return;

    OrcTextureRemapRestoreAfter();
}

static void UpdateGameFrame(bool drawingFallback) {
    if (g_orcRuntimeShuttingDown)
        return;

    static bool updated = false;
    static unsigned int lastFrame = 0;
    const unsigned int frame = CTimer::m_FrameCounter;
    if (updated && lastFrame == frame)
        return;
    updated = true;
    lastFrame = frame;
    if (drawingFallback) {
        static bool logged = false;
        if (!logged) {
            OrcLogInfo("runtime frame update: drawing fallback active");
            logged = true;
        }
    }

    static bool pollSilentPatchCompat = true;
    if (pollSilentPatchCompat)
        pollSilentPatchCompat = OrcSilentPatchCompatPoll();
    OrcHeldPoseBeginSimFrame();
    OrcHeldWeaponTraceGameProcessTick();
    OrcWeaponAudioOnGameProcess();
    OrcTextureRemapOnGameProcess();
    OrcSkinsPruneRandomSelections();
    OrcSkinsPruneUnusedAssets();
    // An unsafe local ped can defer restoration beyond the one-time release.
    if (!g_enabled)
        OrcSkinNativeUpdateForPeds(nullptr);
}

static void OnShutdownRw() {
    if (g_orcRuntimeShuttingDown) return;
    g_orcRuntimeShuttingDown = true;
    FlushPendingMainIniSaveForce();
    OrcWeaponSkinPresetAsyncShutdown();
    OrcLogInfo("shutdownRw: releasing hooks and instances");
    overlay::Shutdown();
    samp_bridge::Shutdown();
    // Verified destructor hooks now return their original object during late cleanup.
    OrcRestoreWeaponTextureOverrides();
    for (int i = 0; i < OrcWeaponSlotMax; i++) g_rendered[i] = {};
    OrcWeaponClearOtherPedsRendered();
    OrcDestroyAllHeldWeaponReplacementInstances();
    OrcWeaponAssetsShutdown();
    OrcTextureRemapClearRuntimeState();
    OrcSkinsShutdown();
    OrcObjectsShutdown();
    OrcWeaponAudioShutdown();
}

// ----------------------------------------------------------------------------
// Plugin entry
// ----------------------------------------------------------------------------
static bool g_supportedGame = false;
static bool IsSupportedGtaExecutable() {
    __try {
        return GetModuleHandleW(nullptr) == reinterpret_cast<HMODULE>(0x400000) && plugin::IsGameVersion10us();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

class OrcOutFit {
public:
    OrcOutFit() {
        g_supportedGame = IsSupportedGtaExecutable();
        if (!g_supportedGame) {
            OutputDebugStringA("[OrcOutFit] Unsupported GTA executable; hooks not installed.\n");
            return;
        }
        // LoadConfig откладываем до первого кадра: к этому моменту DllMain уже
        // проставит g_iniPath через LogInit().
        Events::initRwEvent.after += &OnInitRw;
        Events::gameProcessEvent += [] { UpdateGameFrame(false); };
        Events::drawingEvent += &OnDrawingEvent;
        Events::initGameEvent += &OrcTextureRemapRefreshAdditionalTxds;
        Events::reInitGameEvent += &OrcWeaponAudioStopPlayback;
        Events::reInitGameEvent += &OrcTextureRemapRefreshAdditionalTxds;
        Events::pedSetModelEvent += &OrcTextureRemapOnPedSetModel;
        Events::pedSetModelEvent += &OrcSkinNativeOnPedSetModel;
        Events::pedRenderEvent.before += &OnPedRenderBefore;
        Events::pedRenderEvent.after += &OnPedRenderAfter;
        Events::d3dLostEvent += &OnD3dLost;
        Events::d3dResetEvent += &OnD3dReset;
        // Shutdown guards keep the RenderWare callback ABI intact after resource pools close.
        Events::shutdownRwEvent += &OnShutdownRw;
    }
} g_plugin;

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        if (!g_supportedGame)
            return TRUE;
        g_module = module;
        DisableThreadLibraryCalls(module);
        if (!LogInit()) {
            g_enabled = false;
            g_orcRuntimeShuttingDown = true;
            OutputDebugStringA("[OrcOutFit] Plugin path unavailable or too long; hooks not installed.\n");
            return TRUE;
        }
        OrcLogInfo("DllMain PROCESS_ATTACH build=%s %s weaponRuntime=%s ini=%s", __DATE__, __TIME__,
            OrcWeaponRuntimeCompileStamp(), g_iniPath);
        // Hook before first drawing frame: `LoadWeaponObject` runs during boot weapon IDE loading.
        OrcWeaponsEnsureWeaponDatHookInstalled();
        EnsurePedDatHookInstalled();
        OrcWeaponHudEnsureDrawWeaponIconHookInstalled();
        OrcTextureRemapInstallHooks();
        OrcSkinNativeInstallHooks();
    }
    return TRUE;
}
