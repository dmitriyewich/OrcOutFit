#include "orc_attach.h"

#include "CVisibilityPlugins.h"
#include <windows.h>

#include <cstring>
#include <algorithm>
#include <vector>
#include "orc_log.h"

void OrcDestroyRwObjectInstance(RwObject*& obj) {
    if (!obj) return;
    if (obj->type == rpCLUMP) {
        RpClumpDestroy(reinterpret_cast<RpClump*>(obj));
    } else if (obj->type == rpATOMIC) {
        auto* a = reinterpret_cast<RpAtomic*>(obj);
        RwFrame* f = RpAtomicGetFrame(a);
        RpAtomicDestroy(a);
        if (f) RwFrameDestroy(f);
    }
    obj = nullptr;
}

static RpMaterial* OrcWhiteMatCB(RpMaterial* m, void*) {
    if (!m) return m;
    m->color = { 255, 255, 255, 255 };
    return m;
}

RpAtomic* OrcPrepAtomicCB(RpAtomic* a, void*) {
    if (!a) return a;
    if (a->geometry) {
        a->geometry->flags |= rpGEOMETRYMODULATEMATERIALCOLOR;
    }
    return a;
}

RpAtomic* OrcInitAtomicCB(RpAtomic* a, void*) {
    if (!a) return a;
    CVisibilityPlugins::SetAtomicRenderCallback(a, nullptr);
    return a;
}

// Generic object attachments neutralize material colour. Stock body weapons use an equivalent transactional
// contract in `orc_weapon_render.cpp`; replacements preserve their own materials.
RpAtomic* OrcInitAttachmentAtomicCB(RpAtomic* a, void*) {
    OrcInitAtomicCB(a, nullptr);
    if (a && a->geometry) {
        a->geometry->flags |= rpGEOMETRYMODULATEMATERIALCOLOR;
        RpGeometryForAllMaterials(a->geometry, OrcWhiteMatCB, nullptr);
    }
    return a;
}

namespace {
struct AttachmentMaterialSnapshot { RpMaterial* material; RwRGBA color; };
struct AttachmentGeometrySnapshot { RpGeometry* geometry; RwUInt32 flags; };
struct AttachmentDrawState {
    std::vector<AttachmentMaterialSnapshot> materials;
    std::vector<AttachmentGeometrySnapshot> geometries;
};

RpMaterial* PrepareStockAttachmentMaterial(RpMaterial* material, void* data) {
    if (!material) return material;
    auto& state = *static_cast<AttachmentDrawState*>(data);
    if (std::none_of(state.materials.begin(), state.materials.end(),
        [material](const auto& saved) { return saved.material == material; })) {
        state.materials.push_back({material, material->color});
        material->color = {255,255,255,255};
    }
    return material;
}

RpAtomic* PrepareStockAttachmentAtomic(RpAtomic* atomic, void* data) {
    if (!atomic || !atomic->geometry) return atomic;
    auto& state = *static_cast<AttachmentDrawState*>(data);
    auto* geometry = atomic->geometry;
    if (std::none_of(state.geometries.begin(), state.geometries.end(),
        [geometry](const auto& saved) { return saved.geometry == geometry; })) {
        state.geometries.push_back({geometry, geometry->flags});
        geometry->flags |= rpGEOMETRYMODULATEMATERIALCOLOR;
        RpGeometryForAllMaterials(geometry, PrepareStockAttachmentMaterial, data);
    }
    return atomic;
}

void RestoreStockAttachment(AttachmentDrawState& state) {
    // A renderer fault must not leave the original world model whitened.
    for (const auto& saved : state.materials) {
        __try { saved.material->color = saved.color; }
        __except (EXCEPTION_EXECUTE_HANDLER) { OrcLogInfoThrottled(960, 2000, "object material restore SEH"); }
    }
    for (const auto& saved : state.geometries) {
        __try { saved.geometry->flags = saved.flags; }
        __except (EXCEPTION_EXECUTE_HANDLER) { OrcLogInfoThrottled(961, 2000, "object geometry restore SEH"); }
    }
}

bool DrawStockAttachmentScoped(RwObject* object, AttachmentDrawState& state) {
    bool rendered = false;
    __try {
        __try {
            if (object->type == rpCLUMP) {
                auto* clump = reinterpret_cast<RpClump*>(object);
                RpClumpForAllAtomics(clump, PrepareStockAttachmentAtomic, &state);
                rendered = RpClumpRender(clump) != nullptr;
            } else if (object->type == rpATOMIC) {
                auto* atomic = reinterpret_cast<RpAtomic*>(object);
                PrepareStockAttachmentAtomic(atomic, &state);
                rendered = atomic->renderCallBack && atomic->renderCallBack(atomic) != nullptr;
            }
        } __finally { RestoreStockAttachment(state); }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        OrcLogInfoThrottled(962, 2000, "stock attachment render SEH ex=0x%08X", GetExceptionCode());
    }
    return rendered;
}
} // namespace

bool OrcDrawStockAttachment(RwObject* object) {
    if (!object) return false;
    AttachmentDrawState state;
    return DrawStockAttachmentScoped(object, state);
}
