#pragma once

#include <string>

class CPed;

enum class OrcPedAssetKind : unsigned {
    Skin,
    HeldWeapon,
    BodyWeapon,
    Object,
};

struct OrcPedAssetV1 {
    unsigned kind;
    char dff[260];
    char txd[260];
};

static_assert(sizeof(OrcPedAssetV1) == 524);

// Call from the game's drawing thread with a live CPed. The mask uses 1u << kind.
// A skin query is immediate. An attachment query enables capture for the next frame
// for this ped; subsequent queries report the attachments drawn in the current frame.
// Returns the number of matching assets and writes at most capacity records.
// Names are null-terminated UTF-8 basenames, including the extensions.
extern "C" unsigned __cdecl OrcOutFit_QueryPedAssetsV1(
    const void* ped, OrcPedAssetV1* output, unsigned capacity, unsigned kindMask);

bool OrcWantsRenderedPedAsset(const CPed* ped, OrcPedAssetKind kind);
void OrcRecordRenderedPedAsset(
    CPed* ped, OrcPedAssetKind kind, const char* dffPath, const char* txdPath);
void OrcRecordRenderedWeaponAsset(CPed* ped, OrcPedAssetKind kind, const std::string& key);
