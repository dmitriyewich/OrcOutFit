#include "orc_skin_native.h"

#include "plugin.h"
#include "common.h"
#include "CPed.h"
#include "CPlayerPed.h"
#include "CAnimBlendClumpData.h"
#include "RpHAnimBlendInterpFrame.h"
#include "CStreaming.h"
#include "CModelInfo.h"
#include "CBaseModelInfo.h"
#include "CClumpModelInfo.h"
#include "CTxdStore.h"
#include "CVisibilityPlugins.h"
#include "ePedState.h"
#include "eModelID.h"
#include "eModelInfoType.h"
#include "RenderWare.h"

#include <windows.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "orc_app.h"
#include "orc_log.h"
#include "orc_texture_remap.h"
#include "samp_bridge.h"
#include "external/MinHook/include/MinHook.h"

namespace {

enum class NativeSkinTargetKind : unsigned char {
    Custom,
    Standard,
};

struct PedNativeSkinState {
    CPed* ped = nullptr;
    int pedRef = kOrcInvalidPedRef;
    int baseModelId = -1;
    NativeSkinTargetKind targetKind = NativeSkinTargetKind::Custom;
    int standardModelId = -1;
    std::string skinName;
    std::string dffPath;
    std::string txdPath;
    std::string remapKey;
    std::string remapFallbackKey;
    int txdSlot = -1;
    int baseTxdSlot = -1;
    RpClump* appliedClump = nullptr;
    bool failed = false;
    bool baseTxdRefAdded = false;
    bool targetTxdRefAdded = false;
    bool managedLocally = false;
    unsigned int assetsRevision = 0;
    DWORD retryAfterMs = 0;
};

struct NativeSkinTarget {
    NativeSkinTargetKind kind = NativeSkinTargetKind::Custom;
    int standardModelId = -1;
    std::string_view name;
    std::string_view dffPath;
    std::string_view txdPath;
    std::string_view remapKey;
    std::string_view remapFallbackKey;
    int txdSlot = -1;
    RwObject* rwObject = nullptr;
};

using NativeSkinStateMap = std::unordered_map<int, PedNativeSkinState>;

static NativeSkinStateMap g_nativeSkinStates;

struct PendingNickBinding {
    int ref;
    int modelId;
    RpClump* clump;
};
static std::vector<PendingNickBinding> g_pendingNickBindings;
static bool g_nativeSetModelHookInstalled = false;
static bool g_insideNativeSetModelHook = false;
static unsigned int g_nativeAssetsRevision = 0;
static DWORD g_nativePruneAfterMs = 0;
static constexpr DWORD kNativeSkinPruneMs = 500;
static constexpr DWORD kNativeSkinFailureRetryMs = 3000;
static constexpr uintptr_t kAddr_CPed_SetModelIndex = 0x5E4880;
static constexpr uintptr_t kAddr_RenderPed = 0x7335B0;
static constexpr uintptr_t kAddr_GetFirstTexture = 0x734940;
static constexpr uintptr_t kAddr_RwTexDictionaryFindHashNamedTexture = 0x734E50;

using CPedSetModelIndexFn = void(__thiscall*)(CPed*, unsigned int);
using GetFirstTextureFn = RwTexture*(__cdecl*)(RwTexDictionary*);
using FindHashNamedTextureFn = RwTexture*(__cdecl*)(RwTexDictionary*, unsigned int);
static CPedSetModelIndexFn g_CPedSetModelIndex_Orig = nullptr;
static GetFirstTextureFn g_GetFirstTexture_Orig = nullptr;
static FindHashNamedTextureFn g_RwTexDictionaryFindHashNamedTexture_Orig = nullptr;

static void ReleaseNativeBaseTxdRef(PedNativeSkinState& state);
static void ReleaseNativeTargetTxdRef(PedNativeSkinState& state);

static RwTexture* __cdecl GetFirstTexture_Detour(RwTexDictionary* txd) {
    if (!txd) {
        OrcLogInfoThrottled(509, 3000u, "native skin guard: GetFirstTexture null TXD");
        return nullptr;
    }
    return g_GetFirstTexture_Orig ? g_GetFirstTexture_Orig(txd) : nullptr;
}

static RwTexture* __cdecl RwTexDictionaryFindHashNamedTexture_Detour(RwTexDictionary* txd, unsigned int hash) {
    if (!txd) {
        OrcLogInfoThrottled(510, 3000u, "native skin guard: FindHashNamedTexture null TXD hash=0x%08X", hash);
        return nullptr;
    }
    return g_RwTexDictionaryFindHashNamedTexture_Orig ? g_RwTexDictionaryFindHashNamedTexture_Orig(txd, hash) : nullptr;
}

static void InstallNativeTextureDictionaryGuards() {
    MH_STATUS st = MH_CreateHook(reinterpret_cast<void*>(kAddr_GetFirstTexture),
        reinterpret_cast<void*>(&GetFirstTexture_Detour),
        reinterpret_cast<void**>(&g_GetFirstTexture_Orig));
    if (st == MH_OK || (st == MH_ERROR_ALREADY_CREATED && g_GetFirstTexture_Orig)) {
        st = MH_EnableHook(reinterpret_cast<void*>(kAddr_GetFirstTexture));
        if (st != MH_OK && st != MH_ERROR_ENABLED)
            OrcLogError("native skin guard: MH_EnableHook GetFirstTexture -> %s", MH_StatusToString(st));
    } else {
        OrcLogError("native skin guard: MH_CreateHook GetFirstTexture -> %s", MH_StatusToString(st));
    }

    st = MH_CreateHook(reinterpret_cast<void*>(kAddr_RwTexDictionaryFindHashNamedTexture),
        reinterpret_cast<void*>(&RwTexDictionaryFindHashNamedTexture_Detour),
        reinterpret_cast<void**>(&g_RwTexDictionaryFindHashNamedTexture_Orig));
    if (st == MH_OK || (st == MH_ERROR_ALREADY_CREATED && g_RwTexDictionaryFindHashNamedTexture_Orig)) {
        st = MH_EnableHook(reinterpret_cast<void*>(kAddr_RwTexDictionaryFindHashNamedTexture));
        if (st != MH_OK && st != MH_ERROR_ENABLED)
            OrcLogError("native skin guard: MH_EnableHook FindHashNamedTexture -> %s", MH_StatusToString(st));
    } else {
        OrcLogError("native skin guard: MH_CreateHook FindHashNamedTexture -> %s", MH_StatusToString(st));
    }
}

static int NativePedRef(CPed* ped) {
    if (!ped)
        return -1;
    const int ref = OrcSafeGetPedRef(ped);
    return OrcGetLivePedAtRef(ref) == ped ? ref : -1;
}

static bool NativeStateTargetMatches(const PedNativeSkinState& state, const NativeSkinTarget& target, int baseModelId) {
    return state.baseModelId == baseModelId &&
        state.targetKind == target.kind &&
        state.standardModelId == target.standardModelId &&
        state.skinName == target.name;
}

static const char* NativeTargetKindName(NativeSkinTargetKind kind) {
    return kind == NativeSkinTargetKind::Standard ? "standard" : "custom";
}

static bool NativeStateTracksClump(const PedNativeSkinState& state, const CPed* ped) {
    return ped &&
        state.ped == ped &&
        state.appliedClump &&
        ped->m_pRwClump == state.appliedClump &&
        ped->m_nModelIndex == state.baseModelId;
}

static bool NativeStateOwnsCurrentClump(const PedNativeSkinState& state, const CPed* ped) {
    return !state.failed && NativeStateTracksClump(state, ped);
}

static bool IsOriginalCjSelection(const OrcResolvedPedSkin& resolved, int baseModelId) {
    // CClothes rebuilds the template for model 0 and calls SetModelIndex.
    // Selecting stock CJ on the same base must leave that path to GTA.
    return baseModelId == MODEL_PLAYER && !resolved.custom && resolved.standard &&
        resolved.standard->modelId == MODEL_PLAYER;
}

static bool IsLocallyManagedSkin(const OrcResolvedPedSkin& resolved) {
    return resolved.isLocalPed && !resolved.fromRandomPool;
}

static bool TickElapsed(DWORD tick) {
    return tick == 0 || static_cast<LONG>(GetTickCount() - tick) >= 0;
}

static bool IsVehicleOrTransitionState(ePedState state) {
    switch (state) {
    case PEDSTATE_ENTER_TRAIN:
    case PEDSTATE_EXIT_TRAIN:
    case PEDSTATE_DRIVING:
    case PEDSTATE_PASSENGER:
    case PEDSTATE_TAXI_PASSENGER:
    case PEDSTATE_OPEN_DOOR:
    case PEDSTATE_CARJACK:
    case PEDSTATE_DRAGGED_FROM_CAR:
    case PEDSTATE_ENTER_CAR:
    case PEDSTATE_STEAL_CAR:
    case PEDSTATE_EXIT_CAR:
        return true;
    default:
        return false;
    }
}

static bool IsDeathState(ePedState state) {
    return state == PEDSTATE_DIE || state == PEDSTATE_DEAD || state == PEDSTATE_DIE_BY_STEALTH;
}

static bool IsBaseModelChangeUnsafe(CPed* ped) {
    if (!ped)
        return true;
    bool unsafe = true;
    __try {
        // GTA retains m_pVehicle after the player has finished getting out.
        unsafe = ped->bInVehicle ||
            ped->m_pAttachedTo != nullptr ||
            IsVehicleOrTransitionState(ped->m_ePedState) ||
            IsDeathState(ped->m_ePedState);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        unsafe = true;
    }
    return unsafe;
}

static void PruneNativeStates() {
    for (auto it = g_nativeSkinStates.begin(); it != g_nativeSkinStates.end();) {
        auto& state = it->second;
        if (OrcGetLivePedAtRef(state.pedRef) != state.ped ||
            (state.appliedClump && !NativeStateTracksClump(state, state.ped))) {
            ReleaseNativeBaseTxdRef(state);
            ReleaseNativeTargetTxdRef(state);
            it = g_nativeSkinStates.erase(it);
        } else {
            ++it;
        }
    }
}

static RpAtomic* NativePedAtomicCB(RpAtomic* atomic, void*) {
    if (!atomic)
        return atomic;
    // Preserve the DFF material modulation flag, as CPedModelInfo::SetClump does.
    CVisibilityPlugins::SetAtomicRenderCallback(atomic, reinterpret_cast<RpAtomic*(__cdecl*)(RpAtomic*)>(kAddr_RenderPed));
    return atomic;
}

static void PreparePedClump(RpClump* clump, CClumpModelInfo* modelInfo) {
    if (!clump || !modelInfo)
        return;
    CVisibilityPlugins::SetClumpModelInfo(clump, modelInfo);
    RpClumpForAllAtomics(clump, NativePedAtomicCB, nullptr);
}

// Limit the shared template override to one game call. A fresh ped needs the
// normal constructor path exactly once. A live one only needs a clone.
static RpClump* CreatePedInstance(CBaseModelInfo* baseMi, RwObject* replacement, CPed* spawn, int modelId) {
    auto* original = baseMi->m_pRwObject;
    RpClump* instance = nullptr;
    if (replacement)
        baseMi->m_pRwObject = replacement;
    __try {
        __try {
            if (spawn) {
                g_CPedSetModelIndex_Orig(spawn, modelId);
                instance = spawn->m_pRwClump;
            } else {
                instance = reinterpret_cast<RpClump*>(baseMi->CreateInstance());
            }
        } __finally {
            if (replacement)
                baseMi->m_pRwObject = original;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("native skin: create instance SEH ex=0x%08X base=%d spawn=%p",
            GetExceptionCode(), modelId, spawn);
    }
    return instance;
}

struct ScopedBaseModelRef {
    CBaseModelInfo* modelInfo;

    explicit ScopedBaseModelRef(CBaseModelInfo* mi) : modelInfo(mi) {
        if (modelInfo)
            modelInfo->AddRef();
    }

    ~ScopedBaseModelRef() {
        if (modelInfo)
            modelInfo->RemoveRef();
    }
};

static bool EnsurePedModelLoaded(int modelId) {
    if (!CStreaming::HasModelLoaded(modelId)) {
        CStreaming::RequestModel(modelId, DEFAULT);
        CStreaming::LoadAllRequestedModels(false);
    }
    return CStreaming::HasModelLoaded(modelId);
}

// CPed::SetModelIndex (0x5E4880) adds idle and reinitializes AI and stats.
// A live ped already owns the model reference and streaming link. Only swap
// its RenderWare instance, retaining all objects referenced by tasks and IK.
static constexpr int kPedBoneCount = 32;

static void DestroyPedInstance(RpClump* clump) {
    // Match the skinned clump cleanup in CEntity::DeleteRwObject (0x534030).
    RpClumpForAllAtomics(clump, AtomicRemoveAnimFromSkinCB, nullptr);
    RpClumpDestroy(clump);
}

static bool OwnsPedFrames(const RpHAnimHierarchy* h) {
    return h && h->numNodes == kPedBoneCount && h->pNodeInfo && h->pMatrixArray &&
        h->pMatrixArrayUnaligned && !(h->flags & rpHANIMHIERARCHYSUBHIERARCHY) &&
        h->currentAnim && !h->currentAnim->isSubInterpolator &&
        h->currentAnim->numNodes == kPedBoneCount &&
        h->currentAnim->currentInterpKeyFrameSize == sizeof(RpHAnimBlendInterpFrame);
}

static RpSkin* FirstAtomicSkin(RpClump* clump) {
    auto* first = GetFirstAtomic(clump);
    return first && first->geometry ? RpSkinGeometryGetSkin(first->geometry) : nullptr;
}

static bool HasPedBindMatrices(RpSkin* skin) {
    return skin && RpSkinGetNumBones(skin) == kPedBoneCount && RpSkinGetSkinToBoneMatrices(skin);
}

static bool TransferPedPose(RpClump* previous, RpClump* next) {
    auto* data = RpClumpGetAnimBlendClumpData(previous);
    if (!data || !data->m_pFrames || data->m_nNumFrames != kPedBoneCount ||
        RpClumpGetAnimBlendClumpData(next) || !RpClumpGetFrame(previous) || !RpClumpGetFrame(next))
        return false;

    // SkinGetBonePositionsToTable uses the Skin bone count, independently of
    // HAnim. A restored base model can come from an unvalidated modded DFF.
    if (!HasPedBindMatrices(FirstAtomicSkin(next)))
        return false;

    auto* oldRig = GetAnimHierarchyFromSkinClump(previous);
    auto* newRig = GetAnimHierarchyFromSkinClump(next);
    if (!OwnsPedFrames(oldRig) || !OwnsPedFrames(newRig) ||
        oldRig->currentAnim == newRig->currentAnim || oldRig->pMatrixArray == newRig->pMatrixArray)
        return false;

    for (int i = 0; i < kPedBoneCount; ++i) {
        const auto& frame = data->m_pFrames[i];
        if (oldRig->pNodeInfo[i].nodeID != newRig->pNodeInfo[i].nodeID ||
            frame.m_nNodeId != static_cast<unsigned>(newRig->pNodeInfo[i].nodeID) ||
            frame.m_pIFrame != rtANIMGETINTERPFRAME(oldRig->currentAnim, i))
            return false;
    }

    // Same bind calculation as RpAnimBlendClumpInit, using the new Skin and
    // hierarchy. Don't run an animation tick, even dt=0 can fire callbacks.
    RwV3d offsets[kPedBoneCount]{};
    SkinGetBonePositionsToTable(next, offsets);
    RwFrameTransform(RpClumpGetFrame(next), RwFrameGetMatrix(RpClumpGetFrame(previous)), rwCOMBINEREPLACE);
    CVisibilityPlugins::SetClumpAlpha(next, CVisibilityPlugins::GetClumpAlpha(previous));

    // The IK solver caches IFrame pointers (0x617CA0). Keep the backing
    // interpolator and matrix storage, not just the association list.
    std::swap(RpClumpGetAnimBlendClumpData(previous), RpClumpGetAnimBlendClumpData(next));
    std::swap(oldRig->currentAnim, newRig->currentAnim);
    std::swap(oldRig->pMatrixArray, newRig->pMatrixArray);
    std::swap(oldRig->pMatrixArrayUnaligned, newRig->pMatrixArrayUnaligned);
    for (int i = 1; i < kPedBoneCount; ++i) {
        auto& frame = data->m_pFrames[i];
        auto& bind = static_cast<RwV3d&>(frame.m_vecOffset);
        auto& pos = reinterpret_cast<RpHAnimBlendInterpFrame*>(frame.m_pIFrame)->translation;
        // Don't overwrite translations driven by the current animation.
        if (pos.x == bind.x && pos.y == bind.y && pos.z == bind.z)
            pos = offsets[i];
        bind = offsets[i];
    }
    RpHAnimHierarchyUpdateMatrices(newRig);
    return true;
}

static bool ReplacePedClump(CPed* ped, int modelId, CBaseModelInfo* baseMi, RwObject* replacement) {
    auto* previous = ped->m_pRwClump;
    if (!previous || ped->m_pRwObject->type != rpCLUMP || !baseMi || !baseMi->m_pRwObject ||
        baseMi->m_pRwObject->type != rpCLUMP)
        return false;

    const bool changeId = ped->m_nModelIndex != modelId;
    if (changeId && !OrcIsValidStandardSkinModel(ped->m_nModelIndex))
        return false;

    auto* next = CreatePedInstance(baseMi, replacement, nullptr, modelId);
    if (!next)
        return false;
    if (replacement)
        PreparePedClump(next, static_cast<CClumpModelInfo*>(baseMi));
    if (!TransferPedPose(previous, next)) {
        DestroyPedInstance(next);
        return false;
    }

    OrcTextureRemapOnPedSetModel(ped, modelId);
    ped->m_pRwClump = next;
    CBaseModelInfo* previousMi = nullptr;
    if (changeId) {
        // Only a real model request (including the standard-skin button)
        // changes the base ID. GTA does not put peds in the streaming list.
        previousMi = CModelInfo::GetModelInfo(ped->m_nModelIndex);
        baseMi->AddRef();
        ped->SetModelIndexNoCreate(modelId);
        auto* pedMi = static_cast<CPedModelInfo*>(baseMi);
        if (!pedMi->m_pHitColModel)
            plugin::CallMethod<0x4C6D90, CPedModelInfo*, RpClump*>(pedMi, next);
    }
    DestroyPedInstance(previous);
    if (previousMi)
        previousMi->RemoveRef();
    return true;
}

static TxdDef* GetTxdDefByIndex(int txdIndex) {
    if (txdIndex < 0 || !CTxdStore::ms_pTxdPool || !CTxdStore::ms_pTxdPool->m_pObjects
        || !CTxdStore::ms_pTxdPool->m_byteMap)
        return nullptr;
    if (txdIndex >= CTxdStore::ms_pTxdPool->m_nSize)
        return nullptr;
    return CTxdStore::ms_pTxdPool->GetAt(txdIndex);
}

static RwTexDictionary* GetTxdDictionaryByIndex(int txdIndex) {
    TxdDef* txd = GetTxdDefByIndex(txdIndex);
    return txd ? txd->m_pRwDictionary : nullptr;
}

static void ReleaseNativeBaseTxdRef(PedNativeSkinState& state) {
    if (!state.baseTxdRefAdded)
        return;

    const int txdSlot = state.baseTxdSlot;
    state.baseTxdRefAdded = false;
    state.baseTxdSlot = -1;

    if (!GetTxdDefByIndex(txdSlot))
        return;

    __try {
        CTxdStore::RemoveRef(txdSlot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("native skin: base TXD ref release SEH ex=0x%08X txd=%d", GetExceptionCode(), txdSlot);
    }
}

static void ReleaseNativeTargetTxdRef(PedNativeSkinState& state) {
    if (!state.targetTxdRefAdded)
        return;

    const int txdSlot = state.txdSlot;
    state.targetTxdRefAdded = false;
    if (state.targetKind == NativeSkinTargetKind::Custom) {
        OrcReleasePrivateTxdSlot(txdSlot);
        return;
    }
    if (!GetTxdDefByIndex(txdSlot))
        return;

    __try {
        CTxdStore::RemoveRef(txdSlot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("native skin: target TXD ref release SEH ex=0x%08X txd=%d", GetExceptionCode(), txdSlot);
    }
}

static NativeSkinStateMap::iterator EraseNativeState(NativeSkinStateMap::iterator it) {
    if (it == g_nativeSkinStates.end())
        return it;
    ReleaseNativeBaseTxdRef(it->second);
    ReleaseNativeTargetTxdRef(it->second);
    return g_nativeSkinStates.erase(it);
}

static void EraseNativeStateByKey(int key) {
    auto it = g_nativeSkinStates.find(key);
    if (it != g_nativeSkinStates.end())
        EraseNativeState(it);
}

static void ReplaceNativeState(int key, PedNativeSkinState&& state) {
    auto existing = g_nativeSkinStates.find(key);
    if (existing != g_nativeSkinStates.end()) {
        ReleaseNativeBaseTxdRef(existing->second);
        ReleaseNativeTargetTxdRef(existing->second);
    }
    g_nativeSkinStates.insert_or_assign(key, std::move(state));
}

static bool AcquireNativeTargetTxdRef(PedNativeSkinState& state, const NativeSkinTarget& target) {
    const int txdSlot = target.txdSlot;
    if (txdSlot < 0 || !GetTxdDictionaryByIndex(txdSlot)) {
        OrcLogError("native skin: target TXD dictionary unavailable kind=%s skin=%s txd=%d",
            NativeTargetKindName(target.kind), target.name.data(), txdSlot);
        return false;
    }

    __try {
        CTxdStore::AddRef(txdSlot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("native skin: target TXD AddRef SEH ex=0x%08X kind=%s skin=%s txd=%d",
            GetExceptionCode(), NativeTargetKindName(target.kind), target.name.data(), txdSlot);
        return false;
    }

    state.txdSlot = txdSlot;
    state.targetTxdRefAdded = true;
    return true;
}

static bool AcquireNativeBaseTxdRef(PedNativeSkinState& state, CBaseModelInfo* baseMi, int baseModelId) {
    if (!baseMi)
        return false;

    const int txdSlot = baseMi->m_nTxdIndex;
    if (txdSlot < 0) {
        OrcLogError("native skin: base model has no TXD base=%d skin=%s", baseModelId, state.skinName.c_str());
        return false;
    }

    const bool hadDict = GetTxdDictionaryByIndex(txdSlot) != nullptr;
    if (!hadDict) {
        __try {
            CStreaming::RequestTxdModel(txdSlot, DEFAULT);
            CStreaming::LoadAllRequestedModels(false);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            OrcLogError("native skin: base TXD load SEH ex=0x%08X base=%d txd=%d skin=%s",
                GetExceptionCode(),
                baseModelId,
                txdSlot,
                state.skinName.c_str());
            return false;
        }
    }

    if (!GetTxdDictionaryByIndex(txdSlot)) {
        OrcLogError("native skin: base TXD dictionary unavailable base=%d txd=%d skin=%s",
            baseModelId,
            txdSlot,
            state.skinName.c_str());
        return false;
    }

    __try {
        CTxdStore::AddRef(txdSlot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("native skin: base TXD AddRef SEH ex=0x%08X base=%d txd=%d skin=%s",
            GetExceptionCode(),
            baseModelId,
            txdSlot,
            state.skinName.c_str());
        return false;
    }

    state.baseTxdSlot = txdSlot;
    state.baseTxdRefAdded = true;

    if (!hadDict) {
        OrcLogInfo("native skin: reloaded base TXD for anims base=%d txd=%d skin=%s",
            baseModelId,
            txdSlot,
            state.skinName.c_str());
    }
    return true;
}

static void FillNativeStateFromTarget(PedNativeSkinState& state,
    CPed* ped,
    int ref,
    int baseModelId,
    const NativeSkinTarget& target,
    bool managedLocally) {
    state.ped = ped;
    state.pedRef = ref;
    state.baseModelId = baseModelId;
    state.targetKind = target.kind;
    state.standardModelId = target.standardModelId;
    state.skinName = target.name;
    state.dffPath = target.dffPath;
    state.txdPath = target.txdPath;
    state.remapKey = target.remapKey.empty() ? target.name : target.remapKey;
    state.remapFallbackKey = target.remapFallbackKey;
    state.txdSlot = target.txdSlot;
    state.managedLocally = managedLocally;
    state.assetsRevision = g_nativeAssetsRevision;
}

static NativeSkinTarget DescribeNativeTarget(const OrcResolvedPedSkin& resolved) {
    NativeSkinTarget target;
    if (const auto* skin = resolved.custom) {
        target.name = skin->name;
        target.dffPath = skin->dffPath;
        target.txdPath = skin->txdPath;
        target.remapKey = skin->remapKey;
        target.remapFallbackKey = skin->remapFallbackKey;
    } else if (const auto* skin = resolved.standard) {
        target.kind = NativeSkinTargetKind::Standard;
        target.standardModelId = skin->modelId;
        target.name = skin->dffName;
        target.remapKey = skin->dffName;
    }
    return target;
}

static const char* LoadNativeTarget(const OrcResolvedPedSkin& resolved, NativeSkinTarget& target, bool& retryable) {
    if (resolved.custom) {
        CustomSkinCfg& skin = *resolved.custom;
        if (!OrcEnsureCustomSkinLoaded(skin)) {
            retryable = !skin.loadFailed;
            return retryable ? "custom DFF/TXD temporarily unavailable" : "custom DFF/TXD load failed";
        }
        target.txdSlot = skin.txdSlot;
        target.rwObject = skin.rwObject;
        return nullptr;
    }

    const int targetModel = target.standardModelId;
    if (!OrcIsValidStandardSkinModel(targetModel))
        return "invalid standard ped model";
    if (!EnsurePedModelLoaded(targetModel)) {
        retryable = true;
        return "standard ped model not loaded";
    }

    CBaseModelInfo* targetMi = CModelInfo::GetModelInfo(targetModel);
    if (!targetMi || !targetMi->m_pRwObject || targetMi->m_pRwObject->type != rpCLUMP)
        return "standard ped clump unavailable";
    target.txdSlot = targetMi->m_nTxdIndex;
    target.rwObject = targetMi->m_pRwObject;
    return OrcSkinNativeValidateTemplate(reinterpret_cast<RpClump*>(target.rwObject));
}

static void MarkNativeFailure(CPed* ped,
    int key,
    int baseModelId,
    const NativeSkinTarget& target,
    const char* reason,
    bool managedLocally,
    bool retryable = false) {
    auto current = g_nativeSkinStates.find(key);
    if (current != g_nativeSkinStates.end() && NativeStateTracksClump(current->second, ped)) {
        // The instance still uses both TXDs. Never replace its ownership
        // record with a failed request, including a failed base model load.
        auto& state = current->second;
        if (!state.retryAfterMs)
            OrcLogError("native skin: keeping %s ped=%p requested=%s reason=%s",
                state.skinName.c_str(), ped, target.name.data(), reason);
        state.retryAfterMs = GetTickCount() + kNativeSkinFailureRetryMs;
        return;
    }
    if (managedLocally) {
        PedNativeSkinState state;
        FillNativeStateFromTarget(state, ped, key, baseModelId, target, true);
        state.failed = true;
        if (retryable)
            state.retryAfterMs = GetTickCount() + kNativeSkinFailureRetryMs;
        ReplaceNativeState(key, std::move(state));
    } else {
        EraseNativeStateByKey(key);
    }

    OrcLogError("native skin: fallback=vanilla ped=%p base=%d kind=%s skin=%s reason=%s",
        ped,
        baseModelId,
        NativeTargetKindName(target.kind),
        target.name.data(),
        reason ? reason : "?");
}

static bool RestoreNativeState(int ref, PedNativeSkinState& state) {
    CPed* ped = OrcGetLivePedAtRef(ref);
    if (!NativeStateTracksClump(state, ped)) {
        EraseNativeStateByKey(ref);
        return true;
    }
    if (state.failed || !TickElapsed(state.retryAfterMs) || IsBaseModelChangeUnsafe(ped))
        return false;

    CBaseModelInfo* baseMi = CModelInfo::GetModelInfo(state.baseModelId);
    if (!baseMi || !EnsurePedModelLoaded(state.baseModelId) ||
        !ReplacePedClump(ped, state.baseModelId, baseMi, nullptr)) {
        if (!state.retryAfterMs)
            OrcLogError("native skin restore: kept current clump ped=%p base=%d skin=%s",
                ped, state.baseModelId, state.skinName.c_str());
        state.retryAfterMs = GetTickCount() + kNativeSkinFailureRetryMs;
        return false;
    }
    OrcLogInfo("native skin restore: ped=%p base=%d skin=%s", ped, state.baseModelId, state.skinName.c_str());
    EraseNativeStateByKey(ref);
    return true;
}

static void DiscardIncompleteSpawn(CPed* ped) {
    // SetModelIndex can assign the clump before AnimBlend initialization fails.
    // Release it while both TXDs are still pinned, then let the hook retry stock.
    __try {
        if (ped->m_pRwClump)
            ped->DeleteRwObject();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogError("native skin: spawn cleanup SEH ex=0x%08X ped=%p", GetExceptionCode(), ped);
    }
}

static bool ApplyNativeSkin(CPed* ped, int ref, int baseModelId, CBaseModelInfo* baseMi,
    const OrcResolvedPedSkin& resolved, NativeSkinTarget& target, bool late) {
    const bool managedLocally = IsLocallyManagedSkin(resolved);
    PedNativeSkinState pending;
    FillNativeStateFromTarget(pending, ped, ref, baseModelId, target, managedLocally);

    const bool hasBaseTxd = AcquireNativeBaseTxdRef(pending, baseMi, baseModelId);
    const ScopedBaseModelRef pinBase(hasBaseTxd ? baseMi : nullptr);
    bool retryable = !hasBaseTxd;
    const char* failure = hasBaseTxd ? LoadNativeTarget(resolved, target, retryable) : "base TXD dictionary unavailable";
    if (!failure && !AcquireNativeTargetTxdRef(pending, target)) {
        failure = "target TXD dictionary unavailable";
        retryable = true;
    }

    if (!failure && !late && !ped->m_pRwClump) {
        auto* instance = CreatePedInstance(baseMi, target.rwObject, ped, baseModelId);
        if (instance && ped->m_pRwObject->type == rpCLUMP && ped->m_nModelIndex == baseModelId) {
            PreparePedClump(instance, static_cast<CClumpModelInfo*>(baseMi));
        } else {
            DiscardIncompleteSpawn(ped);
            if (ped->m_pRwClump) {
                // Cleanup failed too. Keep the texture references until the clump goes away.
                OrcLogError("native skin: incomplete spawn retained clump ped=%p base=%d", ped, baseModelId);
                pending.baseModelId = ped->m_nModelIndex;
                pending.appliedClump = ped->m_pRwClump;
                pending.failed = true;
                ReplaceNativeState(ref, std::move(pending));
                return false;
            }
            failure = "game could not create the ped instance";
            retryable = true;
        }
    } else if (!failure && !ReplacePedClump(ped, baseModelId, baseMi, target.rwObject)) {
        failure = "incompatible live skeleton or clone unavailable";
        retryable = true;
    }
    if (failure) {
        ReleaseNativeBaseTxdRef(pending);
        ReleaseNativeTargetTxdRef(pending);
        MarkNativeFailure(ped, ref, baseModelId, target, failure, managedLocally, retryable);
        return false;
    }

    auto* clump = ped->m_pRwClump;
    pending.appliedClump = clump;
    ReplaceNativeState(ref, std::move(pending));
    OrcLogInfo("native skin %s: ped=%p base=%d kind=%s skin=%s txd=%d clump=%p samp=%s",
        late ? "apply" : "hook apply", ped, baseModelId, NativeTargetKindName(target.kind),
        target.name.data(), target.txdSlot, clump, samp_bridge::GetVersionName());
    return true;
}

static void UpdateNativePed(CPed* ped, CPlayerPed* localPlayer) {
    const int ref = NativePedRef(ped);
    if (ref < 0)
        return;

    auto current = g_nativeSkinStates.find(ref);
    if (!ped->m_pRwClump || IsBaseModelChangeUnsafe(ped))
        return;

    if (!g_skinModeEnabled &&
        (current == g_nativeSkinStates.end() || !current->second.managedLocally))
        return;

    const OrcResolvedPedSkin resolved = OrcResolveSkinForPed(ped, localPlayer);
    const int baseModelId = ped->m_nModelIndex;
    if (IsOriginalCjSelection(resolved, baseModelId)) {
        if (current != g_nativeSkinStates.end() && RestoreNativeState(ref, current->second))
            OrcReleasePedRandomSkinChoice(ped);
        return;
    }
    if ((!resolved.custom && !resolved.standard) || !IsLocallyManagedSkin(resolved)) {
        if (current != g_nativeSkinStates.end() && current->second.managedLocally)
            RestoreNativeState(ref, current->second);
        return;
    }

    NativeSkinTarget target = DescribeNativeTarget(resolved);
    const bool matches = current != g_nativeSkinStates.end() &&
        current->second.assetsRevision == g_nativeAssetsRevision &&
        NativeStateTargetMatches(current->second, target, baseModelId);
    if (matches) {
        auto& state = current->second;
        if (NativeStateOwnsCurrentClump(state, ped)) {
            state.retryAfterMs = 0;
            return;
        }
        if (state.failed && state.retryAfterMs == 0)
            return;
    }
    if (current != g_nativeSkinStates.end() && !TickElapsed(current->second.retryAfterMs))
        return;
    if (!OrcIsValidStandardSkinModel(baseModelId)) {
        MarkNativeFailure(ped, ref, baseModelId, target, "invalid base ped model", true);
        return;
    }
    if (!EnsurePedModelLoaded(baseModelId)) {
        MarkNativeFailure(ped, ref, baseModelId, target, "base ped model unavailable", true, true);
        return;
    }

    CBaseModelInfo* baseMi = CModelInfo::GetModelInfo(baseModelId);
    ApplyNativeSkin(ped, ref, baseModelId, baseMi, resolved, target, true);
}

static void RunNativeSetModelHook(CPed* ped, unsigned int modelId) {
    const int ref = NativePedRef(ped);
    const int id = static_cast<int>(modelId);
    if (ref < 0 || !OrcIsValidStandardSkinModel(id)) {
        g_CPedSetModelIndex_Orig(ped, modelId);
        return;
    }

    const auto resolved = OrcResolveSkinForPedModel(ped, FindPlayerPed(0), id);
    const bool originalCj = IsOriginalCjSelection(resolved, id);
    const bool selected = !originalCj && (resolved.custom || resolved.standard);
    auto* baseMi = static_cast<CPedModelInfo*>(CModelInfo::GetModelInfo(id));
    auto current = g_nativeSkinStates.find(ref);
    if (!ped->m_pRwClump && current != g_nativeSkinStates.end()) {
        EraseNativeState(current);
        current = g_nativeSkinStates.end();
    }
    const bool owned = current != g_nativeSkinStates.end() && NativeStateOwnsCurrentClump(current->second, ped);

    if (selected && baseMi->m_pRwObject) {
        auto target = DescribeNativeTarget(resolved);
        if (owned && current->second.assetsRevision == g_nativeAssetsRevision &&
            NativeStateTargetMatches(current->second, target, id))
            return;

        // The first instance may build the shared hit collision model.
        // Let GTA construct it from the stock skin, never from a replacement.
        if (!ped->m_pRwClump && !baseMi->m_pHitColModel)
            g_CPedSetModelIndex_Orig(ped, modelId);
        ApplyNativeSkin(ped, ref, id, baseMi, resolved, target, false);
        if (!ped->m_pRwClump)
            g_CPedSetModelIndex_Orig(ped, modelId);
    } else if (!ped->m_pRwClump || (!owned && !resolved.fromRandomPool && !resolved.retryNickLookup)) {
        g_CPedSetModelIndex_Orig(ped, modelId);
        if (!g_nativeSkinStates.empty())
            EraseNativeStateByKey(ref);
    } else if (owned && ped->m_nModelIndex == id) {
        RestoreNativeState(ref, current->second);
    }
    if (ped->m_nModelIndex != id && ReplacePedClump(ped, id, baseMi, nullptr))
        EraseNativeStateByKey(ref);
    if (originalCj && g_nativeSkinStates.find(ref) == g_nativeSkinStates.end())
        OrcReleasePedRandomSkinChoice(ped);

    if (resolved.retryNickLookup && ped->m_pRwClump) {
        const PendingNickBinding item{ref, id, ped->m_pRwClump};
        // Some client constructors assign the same ped more than once.
        if (!g_pendingNickBindings.empty() && g_pendingNickBindings.back().ref == ref)
            g_pendingNickBindings.back() = item;
        else
            g_pendingNickBindings.push_back(item);
    }
}

// SA:MP publishes its remote wrapper after the GTA ped constructor returns.
// Resolve just those misses once, without re-drawing from the random pool.
static void ProcessPendingNickBindings(CPlayerPed* localPlayer) {
    const std::size_t count = g_pendingNickBindings.size();
    for (std::size_t i = 0; i < count; ++i) {
        const auto item = g_pendingNickBindings[i];
        CPed* ped = OrcGetLivePedAtRef(item.ref);
        if (!ped || ped == localPlayer || ped->m_nModelIndex != item.modelId || ped->m_pRwClump != item.clump)
            continue;
        if (IsBaseModelChangeUnsafe(ped)) {
            // Keep the unresolved binding until a pose swap can be done safely.
            g_pendingNickBindings.push_back(item);
            continue;
        }
        const auto resolved = OrcResolveSkinForPed(ped, localPlayer);
        if (!resolved.custom && !resolved.standard)
            continue;
        if (IsOriginalCjSelection(resolved, item.modelId)) {
            auto current = g_nativeSkinStates.find(item.ref);
            if (current == g_nativeSkinStates.end() || RestoreNativeState(item.ref, current->second))
                OrcReleasePedRandomSkinChoice(ped);
            continue;
        }
        auto target = DescribeNativeTarget(resolved);
        if (ApplyNativeSkin(ped, item.ref, item.modelId, CModelInfo::GetModelInfo(item.modelId), resolved, target, true))
            OrcReleasePedRandomSkinChoice(ped);
    }
    g_pendingNickBindings.erase(g_pendingNickBindings.begin(), g_pendingNickBindings.begin() + count);
}

static void __fastcall CPedSetModelIndex_Detour(CPed* ped, void*, unsigned int modelId) {
    if (g_insideNativeSetModelHook || OrcIsRuntimeShuttingDown() || !ped) {
        g_CPedSetModelIndex_Orig(ped, modelId);
        return;
    }
    if (!g_enabled || (!g_skinModeEnabled && !g_skinRandomFromPools)) {
        g_CPedSetModelIndex_Orig(ped, modelId);
        if (!g_nativeSkinStates.empty())
            EraseNativeStateByKey(NativePedRef(ped));
        return;
    }

    g_insideNativeSetModelHook = true;
    __try {
        RunNativeSetModelHook(ped, modelId);
    } __finally {
        g_insideNativeSetModelHook = false;
    }
}

} // namespace

bool OrcSkinNativeIsPedModelChangeUnsafe(CPed* ped) {
    return IsBaseModelChangeUnsafe(ped);
}

bool OrcSkinNativeChangeBaseModel(CPlayerPed* ped, int modelId) {
    if (!ped || !OrcIsValidStandardSkinModel(modelId) || IsBaseModelChangeUnsafe(ped))
        return false;
    if (!ped->m_pRwClump) {
        ped->SetModelIndex(modelId);
        return ped->m_pRwClump && ped->m_nModelIndex == modelId;
    }
    const int ref = NativePedRef(ped);
    if (ref < 0)
        return false;
    auto* baseMi = CModelInfo::GetModelInfo(modelId);
    bool originalCj = false;
    if (g_enabled && (g_skinModeEnabled || g_skinRandomFromPools)) {
        const auto resolved = OrcResolveSkinForPedModel(ped, ped, modelId);
        originalCj = IsOriginalCjSelection(resolved, modelId);
        if (!originalCj && (resolved.custom || resolved.standard)) {
            auto target = DescribeNativeTarget(resolved);
            if (ApplyNativeSkin(ped, ref, modelId, baseMi, resolved, target, true))
                return true;
        }
    }
    if (!ReplacePedClump(ped, modelId, baseMi, nullptr))
        return false;
    EraseNativeStateByKey(ref);
    if (originalCj)
        OrcReleasePedRandomSkinChoice(ped);
    return true;
}

const char* OrcSkinNativeValidateTemplate(RpClump* clump, bool custom) {
    if (!clump)
        return "missing ped clump";

    RpSkin* skin = FirstAtomicSkin(clump);
    if (!skin)
        return "missing Skin on first ped atomic";

    // CreateInstance binds HAnim only to the first atomic of the clone.
    int skinnedAtomics = 0;
    RpClumpForAllAtomics(clump, [](RpAtomic* atomic, void* data) -> RpAtomic* {
        auto& count = *static_cast<int*>(data);
        if (atomic->geometry && RpSkinGeometryGetSkin(atomic->geometry) && ++count > 1)
            return nullptr;
        return atomic;
    }, &skinnedAtomics);
    if (skinnedAtomics > 1)
        return "multiple skinned atomics in ped clump";

    // Raw DFFs store HAnim on frames before CreateInstance binds it to the clone.
    auto* hierarchy = GetAnimHierarchyFromClump(clump);
    if (!hierarchy || !hierarchy->pNodeInfo || !hierarchy->currentAnim || !hierarchy->pMatrixArray)
        return "missing HAnim hierarchy or matrices in ped frames";

    // GTA walks the static ped animation group by slot without a bounds
    // check (0x4D2B90). Extra nodes can read past its 32 blend nodes.
    constexpr int tags[kPedBoneCount] = {
        0, 1, 2, 3, 4, 5, 8, 6, 7, 31, 32, 33, 34, 35, 36, 21,
        22, 23, 24, 25, 26, 302, 301, 201, 41, 42, 43, 44, 51, 52, 53, 54
    };
    if (!HasPedBindMatrices(skin) || hierarchy->numNodes != kPedBoneCount ||
        hierarchy->currentAnim->numNodes != kPedBoneCount)
        return "expected 32 GTA ped animation bones and bind matrices";

    auto* nodes = hierarchy->pNodeInfo;
    // Some exporters reverse the labels of the two spine or breast slots
    // while leaving the GTA tree, skin indices and bind matrices intact.
    if (custom) {
        const auto fixReversedTags = [&](int i, int firstFlags, int secondFlags) {
            if (nodes[i].nodeID == tags[i + 1] && nodes[i + 1].nodeID == tags[i] &&
                nodes[i].nodeIndex == i && nodes[i + 1].nodeIndex == i + 1 &&
                nodes[i].flags == firstFlags && nodes[i + 1].flags == secondFlags)
                std::swap(nodes[i].nodeID, nodes[i + 1].nodeID);
        };
        fixReversedTags(2, rpHANIMPUSHPARENTMATRIX, rpHANIMPUSHPARENTMATRIX);
        fixReversedTags(21, rpHANIMPUSHPARENTMATRIX | rpHANIMPOPPARENTMATRIX, rpHANIMPOPPARENTMATRIX);
    }
    for (int i = 0; i < kPedBoneCount; ++i) {
        if (nodes[i].nodeID != tags[i])
            return "incompatible GTA ped animation bone order";
    }
    return nullptr;
}

void OrcSkinNativeInstallHooks() {
    if (g_nativeSetModelHookInstalled)
        return;

    MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
        OrcLogError("native skin hook: MH_Initialize -> %s", MH_StatusToString(st));
        return;
    }

    InstallNativeTextureDictionaryGuards();

    st = MH_CreateHook(reinterpret_cast<void*>(kAddr_CPed_SetModelIndex),
        reinterpret_cast<void*>(&CPedSetModelIndex_Detour),
        reinterpret_cast<void**>(&g_CPedSetModelIndex_Orig));
    if (st != MH_OK && (st != MH_ERROR_ALREADY_CREATED || !g_CPedSetModelIndex_Orig)) {
        OrcLogError("native skin hook: MH_CreateHook CPed::SetModelIndex -> %s", MH_StatusToString(st));
        return;
    }

    st = MH_EnableHook(reinterpret_cast<void*>(kAddr_CPed_SetModelIndex));
    if (st != MH_OK && st != MH_ERROR_ENABLED) {
        OrcLogError("native skin hook: MH_EnableHook CPed::SetModelIndex -> %s", MH_StatusToString(st));
        return;
    }

    g_nativeSetModelHookInstalled = true;
    OrcLogInfo("native skin hook installed (CPed::SetModelIndex 0x%08X)", (unsigned)kAddr_CPed_SetModelIndex);
}

void OrcSkinNativeUpdateForPeds(CPlayerPed* localPlayer) {
    if (OrcIsRuntimeShuttingDown())
        return;

    const bool nativeEnabled = g_enabled && (g_skinModeEnabled || g_skinRandomFromPools);
    if (TickElapsed(g_nativePruneAfterMs)) {
        if (nativeEnabled)
            PruneNativeStates();
        else
            OrcSkinNativeClearRuntimeState();
        g_nativePruneAfterMs = GetTickCount() + kNativeSkinPruneMs;
    }

    if (!g_pendingNickBindings.empty()) {
        if (!nativeEnabled || !g_skinModeEnabled || !g_skinNickMode)
            g_pendingNickBindings.clear();
        else if (localPlayer)
            ProcessPendingNickBindings(localPlayer);
    }
    if (nativeEnabled && localPlayer && (g_skinModeEnabled || !g_nativeSkinStates.empty())) {
        UpdateNativePed(localPlayer, localPlayer);
    }
}

void OrcSkinNativeOnPedSetModel(CPed* ped, int) {
    if (!ped || g_insideNativeSetModelHook || OrcIsRuntimeShuttingDown())
        return;
    const int ref = NativePedRef(ped);
    auto current = g_nativeSkinStates.find(ref);
    if (current != g_nativeSkinStates.end() && !NativeStateTracksClump(current->second, ped))
        EraseNativeState(current);
}

void OrcSkinNativeClearRuntimeState() {
    if (OrcIsRuntimeShuttingDown()) {
        OrcSkinNativeShutdown();
        return;
    }

    for (auto it = g_nativeSkinStates.begin(); it != g_nativeSkinStates.end();) {
        auto current = it++;
        auto& state = current->second;
        CPed* ped = OrcGetLivePedAtRef(state.pedRef);
        if (!NativeStateTracksClump(state, ped)) {
            EraseNativeState(current);
        } else if (state.managedLocally) {
            RestoreNativeState(state.pedRef, state);
        }
    }
}

void OrcSkinNativeOnSkinAssetsReleased() {
    if (OrcIsRuntimeShuttingDown()) {
        OrcSkinNativeShutdown();
        return;
    }
    ++g_nativeAssetsRevision;
    for (auto it = g_nativeSkinStates.begin(); it != g_nativeSkinStates.end();) {
        auto& state = it->second;
        CPed* ped = OrcGetLivePedAtRef(state.pedRef);
        if (!NativeStateTracksClump(state, ped)) {
            it = EraseNativeState(it);
        } else {
            ++it;
        }
    }
}

void OrcSkinNativeShutdown() {
    for (auto& kv : g_nativeSkinStates) {
        ReleaseNativeBaseTxdRef(kv.second);
        ReleaseNativeTargetTxdRef(kv.second);
    }
    g_nativeSkinStates.clear();
    g_pendingNickBindings.clear();
    g_insideNativeSetModelHook = false;
    g_nativePruneAfterMs = 0;
}

bool OrcSkinNativeGetActiveInfo(CPed* ped, OrcNativeSkinActiveInfo& out) {
    out = OrcNativeSkinActiveInfo{};
    if (g_nativeSkinStates.empty())
        return false;
    const int key = NativePedRef(ped);
    if (key < 0)
        return false;
    auto it = g_nativeSkinStates.find(key);
    if (it == g_nativeSkinStates.end())
        return false;
    const PedNativeSkinState& state = it->second;
    if (!NativeStateOwnsCurrentClump(state, ped))
        return false;
    out.baseModelId = state.baseModelId;
    out.txdSlot = state.txdSlot;
    out.clump = state.appliedClump;
    out.dffName = state.remapKey.empty() ? state.skinName.c_str() : state.remapKey.c_str();
    out.dffPath = state.dffPath.empty() ? nullptr : state.dffPath.c_str();
    out.txdPath = state.txdPath.empty() ? nullptr : state.txdPath.c_str();
    out.fallbackDffName = state.remapFallbackKey.empty() ? nullptr : state.remapFallbackKey.c_str();
    return true;
}
