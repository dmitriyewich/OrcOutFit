#pragma once

#include "orc_weapon_audio_decode.h"

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#include <process.h>
#endif

// Decode on a worker; game/OpenAL operations remain on the game thread. Two
// completed results plus one in-flight decode bound transient PCM to 48 MiB.
class OrcAudioDecodeQueue {
public:
    using Decoder = bool (*)(const char*, OrcAudioPcm&, std::string*);
    struct Result {
        std::string path;
        OrcAudioPcm pcm;
        std::string error;
        bool ok = false;
    };

    explicit OrcAudioDecodeQueue(Decoder decoder) : decoder_(decoder) {}
    ~OrcAudioDecodeQueue() { Shutdown(); }
    OrcAudioDecodeQueue(const OrcAudioDecodeQueue&) = delete;
    OrcAudioDecodeQueue& operator=(const OrcAudioDecodeQueue&) = delete;

    bool Enqueue(const std::string& path) {
        if (path.empty() || !decoder_) return false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_ || (activeEpoch_ == epoch_ && activePath_ == path) ||
                std::find(pending_.begin(), pending_.end(), path) != pending_.end() ||
                std::any_of(ready_.begin(), ready_.end(), [&](const Result& r) { return r.path == path; }))
                return false;
            if (pending_.size() >= kMaxPending) return false;
            if (!StartWorkerLocked()) return false;
            pending_.push_back(path);
        }
        cv_.notify_one();
        return true;
    }

    bool TryPop(Result& result) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (ready_.empty()) return false;
            result = std::move(ready_.front());
            ready_.pop_front();
        }
        cv_.notify_one();
        return true;
    }

    void Invalidate() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++epoch_;
            pending_.clear();
            ready_.clear();
        }
        cv_.notify_one();
    }

    bool Shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
            ++epoch_;
            pending_.clear();
            ready_.clear();
        }
        cv_.notify_all();
#ifdef _WIN32
        if (thread_) {
            if (WaitForSingleObject(thread_, INFINITE) != WAIT_OBJECT_0) return false;
            CloseHandle(thread_);
            thread_ = nullptr;
        }
#else
        if (thread_.joinable()) thread_.join();
#endif
        return true;
    }

private:
    bool StartWorkerLocked() {
#ifdef _WIN32
        if (thread_) return true;
        thread_ = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, &OrcAudioDecodeQueue::WorkerEntry, this, 0, nullptr));
        return thread_ != nullptr;
#else
        if (thread_.joinable()) return true;
        try { thread_ = std::thread([this] { Run(); }); }
        catch (...) { return false; }
        return true;
#endif
    }
#ifdef _WIN32
    static unsigned __stdcall WorkerEntry(void* context) {
        static_cast<OrcAudioDecodeQueue*>(context)->Run();
        return 0;
    }
#endif
    void Run() {
        for (;;) {
            Result result;
            std::uint64_t workEpoch;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] {
                    return stopping_ || (!pending_.empty() && ready_.size() < kMaxReady);
                });
                if (stopping_) return;
                result.path = std::move(pending_.front());
                pending_.pop_front();
                workEpoch = epoch_;
                activeEpoch_ = workEpoch;
                activePath_ = result.path;
            }
            result.ok = decoder_(result.path.c_str(), result.pcm, &result.error);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                activePath_.clear();
                if (!stopping_ && workEpoch == epoch_)
                    ready_.push_back(std::move(result));
            }
        }
    }

    static constexpr std::size_t kMaxPending = 64;
    static constexpr std::size_t kMaxReady = 2;
    Decoder decoder_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::string> pending_;
    std::deque<Result> ready_;
    std::string activePath_;
    std::uint64_t epoch_ = 0;
    std::uint64_t activeEpoch_ = 0;
    bool stopping_ = false;
#ifdef _WIN32
    HANDLE thread_ = nullptr;
#else
    std::thread thread_;
#endif
};
