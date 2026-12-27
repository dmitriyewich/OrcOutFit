#pragma once
#include <climits>
#include <cstdint>

// GTA pool references encode the slot above an 8-bit generation/free flag.
// Zero is a live first-slot reference after the generation counter wraps.
inline constexpr int kOrcInvalidPedRef = -1;
constexpr bool OrcPedRefMayBeLive(int ref) noexcept { return ref >= 0 && (ref & 0x80) == 0; }


// Validate integer addresses before touching the game's byte map. A stale,
// interior or foreign pointer must never reach CPools::GetPedRef, which
// divides by the slot stride and indexes the map without a bounds check.
constexpr int OrcPedPoolIndex(std::uintptr_t ped, std::uintptr_t base,
    std::uintptr_t stride, int capacity) noexcept {
    if (!ped || !base || !stride || capacity <= 0 || ped < base)
        return kOrcInvalidPedRef;
    const auto offset = ped - base;
    const auto index = offset / stride;
    return offset % stride == 0 && index < static_cast<std::uintptr_t>(capacity)
        ? static_cast<int>(index) : kOrcInvalidPedRef;
}

constexpr int OrcLivePedRefFromSlot(int index, unsigned char flags) noexcept {
    // Match GTA's native (slot << 8) | generation encoding without a
    // potentially overflowing signed shift or a reference to a free slot.
    return index >= 0 && index <= (INT_MAX >> 8) && !(flags & 0x80)
        ? (index << 8) | flags : kOrcInvalidPedRef;
}
