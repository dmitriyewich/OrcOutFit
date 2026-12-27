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
        if (path.empty()) return false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_ || (activeEpoch_ == epoch_ && activePath_ == path) ||
                std::find(pending_.begin(), pending_.end(), path) != pending_.end() ||
                std::any_of(ready_.begin(), ready_.end(), [&](const Result& r) { return r.path == path; }))
                return false;
            if (pending_.size() >= kMaxPending) return false;
            if (!thread_.joinable()) thread_ = std::thread([this] { Run(); });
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

    void Shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
            ++epoch_;
            pending_.clear();
            ready_.clear();
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }

private:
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
    std::thread thread_;
};
