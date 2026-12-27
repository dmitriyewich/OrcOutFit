#pragma once

// GTA pool references encode the slot above an 8-bit generation/free flag.
// Zero is a live first-slot reference after the generation counter wraps.
inline constexpr int kOrcInvalidPedRef = -1;
constexpr bool OrcPedRefMayBeLive(int ref) noexcept { return ref >= 0 && (ref & 0x80) == 0; }
