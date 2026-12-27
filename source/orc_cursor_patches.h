#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// GTA SA 1.0 US. Suppress centering at the Idle call site only. Leave the
// shared 0x6194A0 jump intact for GTA menus and other cursor users.
class OrcCursorPatches {
public:
    using Bytes = std::array<std::uint8_t, 5>;
    struct Site {
        std::uintptr_t address;
        std::size_t size;
        Bytes original;
        Bytes locked;
    };
    static constexpr std::array<Site, 4> Sites{{
        {0x541DF5, 5, {0xE8, 0x46, 0xF3, 0xFE, 0xFF}, {0x90, 0x0F, 0x1F, 0x40, 0x00}},
        {0x53F417, 5, {0xE8, 0xB4, 0x7A, 0x20, 0x00}, {0x90, 0x0F, 0x1F, 0x40, 0x00}},
        {0x53F41F, 4, {0x85, 0xC0, 0x0F, 0x8C},       {0x31, 0xC0, 0x0F, 0x84}},
        {0x53E9F1, 5, {0xE8, 0xAA, 0xAA, 0x0D, 0x00}, {0x90, 0x0F, 0x1F, 0x40, 0x00}},
    }};
    enum class AcquireResult { Acquired, Unavailable, WriteFailed };
    struct ReleaseResult {
        bool changedByOther = false;
        bool pending = false;
    };

    template<typename Read, typename Replace, typename ValidMouseCall>
    AcquireResult Acquire(Read read, Replace replace, ValidMouseCall validMouseCall) {
        if (HasWrites())
            return AcquireResult::Unavailable;

        for (std::size_t i = 0; i < Sites.size(); ++i) {
            const Site& site = Sites[i];
            const auto bytes = ReadSite(read, site);
            // Windowed Mode and SilentPatch may already suppress this call.
            if (site.address == 0x53E9F1 && bytes.valid && bytes.values == kDisabledCall) {
                states_[i].original = kDisabledCall;
                continue;
            }
            if (!bytes.valid || (bytes.values != site.original
                && (site.address != 0x53F417 || !validMouseCall(site.address, bytes.values)))) {
                return AcquireResult::Unavailable;
            }
            states_[i].original = bytes.values;
        }
        for (std::size_t i = 0; i < Sites.size(); ++i) {
            const Site& site = Sites[i];
            State& state = states_[i];
            if (state.original == kDisabledCall)
                continue;
            const auto written = replace(site.address, state.original, site.locked, site.size);
            state.current = state.original;
            for (std::size_t j = 0; j < written && j < site.size; ++j)
                state.current[j] = site.locked[j];
            state.owned = state.current != state.original;
            if (written != site.size)
                return AcquireResult::WriteFailed;
        }
        return AcquireResult::Acquired;
    }

    template<typename Read, typename Replace>
    ReleaseResult Release(Read read, Replace replace) {
        ReleaseResult result;
        for (std::size_t i = Sites.size(); i-- > 0;) {
            State& state = states_[i];
            if (!state.owned)
                continue;
            const Site& site = Sites[i];
            const auto bytes = ReadSite(read, site);
            if (!bytes.valid) {
                result.pending = true;
                continue;
            }
            if (bytes.values != state.current) {
                result.changedByOther |= bytes.values != state.original;
                state.owned = false;
                continue;
            }
            const auto written = replace(site.address, state.current, state.original, site.size);
            for (std::size_t j = 0; j < written && j < site.size; ++j)
                state.current[j] = state.original[j];
            state.owned = state.current != state.original;
            result.pending |= state.owned;
        }
        return result;
    }

    bool HasWrites() const {
        for (const auto& state : states_) {
            if (state.owned)
                return true;
        }
        return false;
    }

private:
    static constexpr Bytes kDisabledCall{0x90, 0x90, 0x90, 0x90, 0x90};

    struct State {
        Bytes original{};
        Bytes current{};
        bool owned = false;
    };
    struct SiteBytes {
        Bytes values{};
        bool valid = false;
    };

    template<typename Read>
    static SiteBytes ReadSite(Read read, const Site& site) {
        SiteBytes bytes;
        bytes.valid = read(site.address, bytes.values, site.size);
        return bytes;
    }

    std::array<State, Sites.size()> states_{};
};
