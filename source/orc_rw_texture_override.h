#pragma once

#include <windows.h>
#include "RenderWare.h"
#include "orc_material_texture_override.h"

// Each call is individually guarded so a failed native setter does not prevent
// release of the other acquired references. The shader/draw scopes are on the
// game thread; no shared renderer state is modified on a worker.
struct OrcRwTextureOverrideOps {
    using Material = RpMaterial;
    using Texture = RwTexture;

    static Texture* Current(Material* m) {
        __try { return m->texture; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    }
    static bool PinMaterial(Material* m) {
        __try {
            if (m->refCount <= 0 || m->refCount == 0x7fff) return false;
            RpMaterialAddRef(m);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    static bool PinTexture(Texture* t) {
        __try {
            if (t->refCount <= 0 || t->refCount >= 0x7ffffffe) return false;
            RwTextureAddRef(t);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    static bool Set(Material* m, Texture* t) {
        __try { return RpMaterialSetTexture(m, t) == m; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    static void UnpinTexture(Texture* t) {
        __try { RwTextureDestroy(t); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    static void UnpinMaterial(Material* m) {
        __try { RpMaterialDestroy(m); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
};
using OrcRwTextureOverride = OrcMaterialTextureOverride<OrcRwTextureOverrideOps>;
