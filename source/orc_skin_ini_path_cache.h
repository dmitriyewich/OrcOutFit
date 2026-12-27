#pragma once
#include <cstdint>
#include <string>
#include <utility>

// A negative result is temporary: external editors can add a preset at any
// time. Positive paths stay cached; the existing mtime poll detects deletion.
struct OrcWeaponSkinIniPathState {
    std::string path;
    std::uint32_t lastProbeMs = 0;
    bool attempted = false;

    template<class Probe>
    const std::string& Resolve(std::uint32_t now, std::uint32_t interval, Probe&& probe) {
        if (!attempted || (path.empty() && now - lastProbeMs >= interval)) {
            attempted = true;
            lastProbeMs = now;
            path = std::forward<Probe>(probe)();
        }
        return path;
    }
};
