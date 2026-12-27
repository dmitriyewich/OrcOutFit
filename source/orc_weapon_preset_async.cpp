#include "orc_weapon_preset_async.h"

#include "orc_path.h"

#include <windows.h>
#include <process.h>
#include "orc_log.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <utility>

namespace {

struct WeaponSkinPresetWork {
    uint64_t enqueueEpoch;
    std::string skinKey;
    std::string iniPath;
    uint64_t loadedWriteTicks;
};

std::mutex g_mtx;
std::condition_variable g_cv;
std::deque<WeaponSkinPresetWork> g_pending;
std::deque<OrcWeaponSkinPresetLoaded> g_completed;
std::atomic<bool> g_hasCompleted{false};
uint64_t g_invalidateEpoch = 0;
uint64_t g_activeEpoch = 0;
std::string g_activeKey;
bool g_stopWorker = false;
HANDLE g_worker = nullptr;
constexpr size_t kMaxPendingPresets = 64;
constexpr size_t kMaxCompletedPresets = 4;

unsigned __stdcall WorkerLoop(void*) {
    for (;;) {
        WeaponSkinPresetWork work{};
        {
            std::unique_lock<std::mutex> lock(g_mtx);
            g_cv.wait(lock, [] { return g_stopWorker || (!g_pending.empty() && g_completed.size() < kMaxCompletedPresets); });
            if (g_stopWorker)
                return 0;
            work = std::move(g_pending.front());
            g_pending.pop_front();
            g_activeEpoch = work.enqueueEpoch;
            g_activeKey = work.skinKey;
        }

        OrcWeaponSkinPresetLoaded result;
        result.skinKey = std::move(work.skinKey);
        const auto before = OrcProbeFileA(work.iniPath.c_str());
        result.writeTicks = before.writeTicks;
        bool publish = true;
        if (before.presence != OrcFilePresence::Present) {
            if (before.presence == OrcFilePresence::Missing)
                result.status = OrcWeaponSkinPresetLoadStatus::Missing;
        } else if (result.writeTicks == work.loadedWriteTicks && result.writeTicks != 0) {
            publish = false;
        } else if (result.doc.LoadFromFile(work.iniPath.c_str())) {
            // Atomic saves can replace the file while the previous handle is being read.
            const auto after = OrcProbeFileA(work.iniPath.c_str());
            publish = after.presence == OrcFilePresence::Present && result.writeTicks == after.writeTicks;
            result.status = OrcWeaponSkinPresetLoadStatus::Loaded;
        }

        {
            std::lock_guard<std::mutex> lock(g_mtx);
            g_activeKey.clear();
            if (publish && !g_stopWorker && work.enqueueEpoch == g_invalidateEpoch) {
                g_completed.push_back(std::move(result));
                g_hasCompleted.store(true, std::memory_order_release);
            }
        }
    }
}

} // namespace

void OrcWeaponSkinPresetEnqueueLoad(std::string skinKeyLower, std::string iniPath, uint64_t loadedWriteTicks) {
    if (skinKeyLower.empty() || iniPath.empty())
        return;

    {
        std::lock_guard<std::mutex> lock(g_mtx);
        const auto matches = [&](const auto& entry) { return entry.skinKey == skinKeyLower; };
        if (g_stopWorker || (g_activeEpoch == g_invalidateEpoch && g_activeKey == skinKeyLower) ||
            std::any_of(g_pending.begin(), g_pending.end(), matches) ||
            std::any_of(g_completed.begin(), g_completed.end(), matches))
            return;
        if (g_pending.size() >= kMaxPendingPresets) return;
        if (!g_worker) {
            g_worker = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, &WorkerLoop, nullptr, 0, nullptr));
            if (!g_worker) {
                OrcLogInfoThrottled(966, 2000, "weapon skin preset: worker creation failed");
                return;
            }
        }
        g_pending.push_back({g_invalidateEpoch, std::move(skinKeyLower), std::move(iniPath), loadedWriteTicks});
    }
    g_cv.notify_one();
}

bool OrcWeaponSkinPresetTryPopCompleted(OrcWeaponSkinPresetLoaded& out) {
    if (!g_hasCompleted.load(std::memory_order_acquire))
        return false;
    std::lock_guard<std::mutex> lock(g_mtx);
    if (g_completed.empty())
        return false;
    out = std::move(g_completed.front());
    g_completed.pop_front();
    g_hasCompleted.store(!g_completed.empty(), std::memory_order_release);
    g_cv.notify_one();
    return true;
}

void OrcWeaponSkinPresetInvalidateAsyncState() {
    std::lock_guard<std::mutex> lock(g_mtx);
    ++g_invalidateEpoch;
    g_pending.clear();
    g_completed.clear();
    g_hasCompleted.store(false, std::memory_order_release);
    g_cv.notify_one();
}

void OrcWeaponSkinPresetAsyncShutdown() {
    {
        std::lock_guard<std::mutex> lock(g_mtx);
        g_stopWorker = true;
        g_pending.clear();
        g_completed.clear();
        g_hasCompleted.store(false, std::memory_order_release);
    }
    g_cv.notify_all();
    if (g_worker) {
        if (WaitForSingleObject(g_worker, INFINITE) != WAIT_OBJECT_0) {
            OrcLogError("weapon skin preset: worker wait failed; not restarting");
            return;
        }
        CloseHandle(g_worker);
        g_worker = nullptr;
    }
    std::lock_guard<std::mutex> lock(g_mtx);
    g_stopWorker = false;
}
