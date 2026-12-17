#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

// GTA SA 1.0 US SP cursor lock. The first three sites distinguish our writes
// from native SA:MP and ModernCore. Both may rewrite just the thunk's opcode.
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
        {0x6194A0, 5, {0xE9, 0x4B, 0xBF, 0x12, 0x00}, {0xC3, 0x4B, 0xBF, 0x12, 0x00}},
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
            if (!bytes.valid || (bytes.values != site.original
                && (site.address != 0x53F417 || !validMouseCall(site.address, bytes.values)))) {
                return AcquireResult::Unavailable;
            }
            states_[i].original = bytes.values;
        }
        for (std::size_t i = 0; i < Sites.size(); ++i) {
            const Site& site = Sites[i];
            State& state = states_[i];
            const auto written = replace(site.address, state.original, site.locked, site.size);
            state.current = state.original;
            for (std::size_t j = 0; j < written; ++j)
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
            const bool sharedRet = i == Sites.size() - 1;
            const auto bytes = ReadSite(read, site);
            if (!bytes.valid) {
                result.pending = true;
                if (sharedRet)
                    return result;
                continue;
            }
            if (bytes.values != state.current) {
                result.changedByOther |= bytes.values != state.original;
                state.owned = false;
                continue;
            }
            // The shared RET has no unique encoding. The three live lock sites
            // must corroborate our write before we can restore this opcode.
            if (sharedRet) {
                const auto signature = ReadLockSignature(read);
                if (signature == LockSignature::Unreadable) {
                    result.pending = true;
                    return result;
                }
                if (signature == LockSignature::Changed) {
                    result.changedByOther = true;
                    state.owned = false;
                    continue;
                }
            }
            const auto written = replace(site.address, state.current, state.original, site.size);
            for (std::size_t j = 0; j < written; ++j)
                state.current[j] = state.original[j];
            state.owned = state.current != state.original;
            result.pending |= state.owned;
            if (sharedRet && state.owned)
                return result;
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
    enum class LockSignature { Matches, Changed, Unreadable };

    template<typename Read>
    LockSignature ReadLockSignature(Read read) const {
        for (std::size_t i = 0; i + 1 < Sites.size(); ++i) {
            const auto bytes = ReadSite(read, Sites[i]);
            if (!bytes.valid)
                return LockSignature::Unreadable;
            if (!states_[i].owned || bytes.values != Sites[i].locked)
                return LockSignature::Changed;
        }
        return LockSignature::Matches;
    }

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
