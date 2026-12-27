#pragma once

#include "RenderWare.h"

void OrcDestroyRwObjectInstance(RwObject*& obj);

RpAtomic* OrcInitAtomicCB(RpAtomic* a, void* data);
RpAtomic* OrcInitAttachmentAtomicCB(RpAtomic* a, void* data);
RpAtomic* OrcPrepAtomicCB(RpAtomic* a, void* data);

// Temporarily neutralize shared stock geometry/materials and restore them after drawing.
enum class OrcStockAttachmentAppearance { ObjectOpaque, BodyWeaponPreserveAlpha };
bool OrcDrawStockAttachment(RwObject* object,
    OrcStockAttachmentAppearance appearance = OrcStockAttachmentAppearance::ObjectOpaque);
