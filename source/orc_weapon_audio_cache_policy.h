#pragma once
#include <cstddef>
#include <cstdint>

// Leave room for textures and models in the 32-bit GTA process. The budget
// counts decoded PCM bytes uploaded to OpenAL, not total process RSS.
inline constexpr std::size_t kOrcAudioBufferMaxBytes = 64u * 1024u * 1024u;
inline constexpr std::size_t kOrcAudioBufferMaxEntries = 512u;

constexpr bool OrcAudioCacheHasRoom(std::size_t bytes, std::size_t entries, std::size_t incoming) noexcept {
    return entries < kOrcAudioBufferMaxEntries && incoming <= kOrcAudioBufferMaxBytes &&
        bytes <= kOrcAudioBufferMaxBytes - incoming;
}

// Candidate selection is independent of OpenAL, so tests can cover pinned
// handles (including paused loops) and least-recently-used eviction.
template<class Iterator, class IsPinned>
Iterator OrcOldestUnpinnedAudioBuffer(Iterator first, Iterator last, IsPinned isPinned) {
    auto oldest = last;
    for (auto it = first; it != last; ++it) {
        if (isPinned(it->second.id)) continue;
        if (oldest == last || it->second.lastUse < oldest->second.lastUse)
            oldest = it;
    }
    return oldest;
}
