#include "orc_ped_assets.h"

#include "CPed.h"
#include "CTimer.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <new>

#include "orc_app.h"
#include "orc_skin_native.h"

namespace {

constexpr unsigned KindBit(OrcPedAssetKind kind) {
    return 1u << static_cast<unsigned>(kind);
}

constexpr unsigned kSkinBit = KindBit(OrcPedAssetKind::Skin);
constexpr unsigned kAttachmentBits = KindBit(OrcPedAssetKind::HeldWeapon) |
    KindBit(OrcPedAssetKind::BodyWeapon) | KindBit(OrcPedAssetKind::Object);

struct AttachmentCapture {
    const CPed* ped = nullptr;
    int pedRef = kOrcInvalidPedRef;
    unsigned wantedKinds = 0;
    unsigned requestedFrame = 0;
    unsigned drawnFrame = 0;
    unsigned count = 0;
    unsigned capacity = 0;
    std::unique_ptr<OrcPedAssetV1[]> assets;

    OrcPedAssetV1* Append() {
        if (count == capacity) {
            constexpr auto maxCapacity = std::numeric_limits<std::size_t>::max() / sizeof(OrcPedAssetV1);
            if (capacity > maxCapacity / 2)
                return nullptr;
            const unsigned nextCapacity = capacity ? capacity * 2 : 8;
            std::unique_ptr<OrcPedAssetV1[]> next(new (std::nothrow) OrcPedAssetV1[nextCapacity]);
            if (!next)
                return nullptr;
            if (count)
                std::copy_n(assets.get(), count, next.get());
            assets.swap(next);
            capacity = nextCapacity;
        }
        return &assets[count++];
    }
};

AttachmentCapture g_capture;

// The asset loaders use FindFirstFileA and the matching ANSI filenames.
void CopyAssetName(char (&out)[260], const char* path) {
    if (!path || !*path)
        return;
    const char* name = path;
    const char* end = path;
    for (; *end && static_cast<unsigned char>(*end) < 0x80; ++end) {
        if (*end == '/' || *end == '\\')
            name = end + 1;
    }
    if (!*end) {
        const auto length = static_cast<std::size_t>(end - name);
        if (length < sizeof(out))
            std::memcpy(out, name, length + 1);
        return;
    }

    wchar_t unicode[MAX_PATH];
    if (!MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, path, -1, unicode, MAX_PATH))
        return;
    const wchar_t* basename = unicode;
    for (const wchar_t* current = unicode; *current; ++current) {
        if (*current == L'/' || *current == L'\\')
            basename = current + 1;
    }
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, basename, -1, out, sizeof(out), nullptr, nullptr))
        out[0] = 0;
}

OrcPedAssetV1 MakeAsset(OrcPedAssetKind kind, const char* dffPath, const char* txdPath) {
    OrcPedAssetV1 asset{};
    asset.kind = static_cast<unsigned>(kind);
    CopyAssetName(asset.dff, dffPath);
    CopyAssetName(asset.txd, txdPath);
    return asset;
}

} // namespace

bool OrcWantsRenderedPedAsset(const CPed* ped, OrcPedAssetKind kind) {
    return ped == g_capture.ped && (g_capture.wantedKinds & KindBit(kind)) &&
        CTimer::m_FrameCounter - g_capture.requestedFrame <= 1;
}

void OrcRecordRenderedPedAsset(CPed* ped, OrcPedAssetKind kind, const char* dffPath, const char* txdPath) {
    if (!OrcWantsRenderedPedAsset(ped, kind) || OrcSafeGetPedRef(ped) != g_capture.pedRef)
        return;
    const auto frame = CTimer::m_FrameCounter;
    if (g_capture.drawnFrame != frame) {
        g_capture.drawnFrame = frame;
        g_capture.count = 0;
    }

    const auto asset = MakeAsset(kind, dffPath, txdPath);
    if (!asset.dff[0] && !asset.txd[0])
        return;
    for (unsigned i = 0; i < g_capture.count; ++i) {
        const auto& previous = g_capture.assets[i];
        if (previous.kind == asset.kind && std::strcmp(previous.dff, asset.dff) == 0 &&
            std::strcmp(previous.txd, asset.txd) == 0)
            return;
    }
    if (auto* destination = g_capture.Append())
        *destination = asset;
}

extern "C" unsigned __cdecl OrcOutFit_QueryPedAssetsV1(
    const void* entity, OrcPedAssetV1* output, unsigned capacity, unsigned kindMask) {
    if (!entity || OrcIsRuntimeShuttingDown())
        return 0;
    auto* ped = const_cast<CPed*>(static_cast<const CPed*>(entity));
    unsigned count = 0;
    const auto append = [&](const OrcPedAssetV1& asset) {
        if (output && count < capacity)
            output[count] = asset;
        ++count;
    };

    if (kindMask & kSkinBit) {
        OrcNativeSkinActiveInfo skin;
        if (OrcSkinNativeGetActiveInfo(ped, skin) && skin.dffPath) {
            const auto asset = MakeAsset(OrcPedAssetKind::Skin, skin.dffPath, skin.txdPath);
            if (asset.dff[0] || asset.txd[0])
                append(asset);
        }
    }

    const unsigned wantedKinds = kindMask & kAttachmentBits;
    if (!wantedKinds)
        return count;

    const int ref = OrcSafeGetPedRef(ped);
    if (OrcGetLivePedAtRef(ref) != ped)
        return count;

    const auto frame = CTimer::m_FrameCounter;
    if (g_capture.ped != ped || g_capture.pedRef != ref)
        g_capture.count = 0;
    g_capture.ped = ped;
    g_capture.pedRef = ref;
    g_capture.requestedFrame = frame;
    g_capture.wantedKinds = wantedKinds;
    if (g_capture.drawnFrame != frame)
        return count;

    for (auto kind : {OrcPedAssetKind::HeldWeapon, OrcPedAssetKind::BodyWeapon, OrcPedAssetKind::Object}) {
        if (!(wantedKinds & KindBit(kind)))
            continue;
        for (unsigned i = 0; i < g_capture.count; ++i) {
            const auto& asset = g_capture.assets[i];
            if (asset.kind == static_cast<unsigned>(kind))
                append(asset);
        }
    }
    return count;
}
