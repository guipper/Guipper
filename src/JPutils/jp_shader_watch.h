#pragma once

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "jp_perf.h"

// No graphics objects or application pointers cross this boundary. The render
// thread subscribes with a lifetime ID; the worker only observes files. One
// filesystem query serves every box using the same path.
namespace jp_shader_watch {
struct Subscription {
    std::string id;
    std::string path;
    bool operator==(const Subscription& other) const { return id == other.id && path == other.path; }
};
struct Stamp {
    bool exists = false;
    std::filesystem::file_time_type modified{};
};
struct Observation {
    std::string path;
    Stamp stamp;
};
struct Snapshot {
    uint64_t generation = 0;
    uint64_t sequence = 0;
    std::map<std::string, Observation> consumers;
};

inline Stamp readStamp(const std::string& path) {
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(path, error);
    return {!error, modified};
}

class Service {
public:
    using Reader = std::function<Stamp(const std::string&)>;
    explicit Service(std::chrono::milliseconds interval = std::chrono::milliseconds(250),
                     Reader reader = readStamp)
        : interval_(interval), reader_(std::move(reader)), worker_([this] { run(); }) {}
    ~Service() { stop(); }
    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;

    uint64_t subscribe(std::vector<Subscription> subscriptions) {
        std::sort(subscriptions.begin(), subscriptions.end(), [](const Subscription& a, const Subscription& b) {
            return a.id < b.id || (a.id == b.id && a.path < b.path);
        });
        subscriptions.erase(std::unique(subscriptions.begin(), subscriptions.end()), subscriptions.end());
        std::lock_guard<std::mutex> lock(mutex_);
        if (subscriptions != subscriptions_) {
            subscriptions_ = std::move(subscriptions);
            ++generation_;
            latest_ = {};
            ++wake_;
            changed_.notify_one();
        }
        return generation_;
    }
    Snapshot snapshot(uint64_t generation) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return generation == generation_ && latest_.generation == generation ? latest_ : Snapshot{};
    }
    // Saving in the built-in editor wakes the observer immediately. Do not
    // publish a made-up timestamp, or an old scan after the save could win.
    void notifySaved() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++wake_;
        latest_ = {};
        changed_.notify_one();
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
            changed_.notify_one();
        }
        if (worker_.joinable()) worker_.join();
    }
private:
    void run() {
        std::unique_lock<std::mutex> lock(mutex_);
        uint64_t seenWake = 0;
        while (!stopped_) {
            if (subscriptions_.empty()) {
                changed_.wait(lock, [&] { return stopped_ || !subscriptions_.empty(); });
                if (stopped_) break;
            } else if (seenWake == wake_) {
                changed_.wait_for(lock, interval_, [&] { return stopped_ || seenWake != wake_; });
                if (stopped_) break;
                if (subscriptions_.empty()) continue;
            }
            const auto subscriptions = subscriptions_;
            const auto generation = generation_;
            const auto wake = wake_;
            seenWake = wake;
            lock.unlock();
            const auto scanStart = jp_perf::enabled() ? jp_perf::Clock::now() : jp_perf::Clock::time_point{};
            std::map<std::string, Stamp> stamps;
            Snapshot candidate;
            candidate.generation = generation;
            for (const auto& consumer : subscriptions) {
                auto found = stamps.find(consumer.path);
                if (found == stamps.end()) {
                    Stamp value;
                    try { value = reader_(consumer.path); } catch (...) { /* unavailable file */ }
                    found = stamps.emplace(consumer.path, value).first;
                }
                candidate.consumers.emplace(consumer.id, Observation{consumer.path, found->second});
            }
            if (jp_perf::enabled()) jp_perf::record("shader.watch.scan", jp_perf::milliseconds(scanStart));
            lock.lock();
            if (!stopped_ && generation == generation_ && wake == wake_) {
                candidate.sequence = ++sequence_;
                latest_ = std::move(candidate);
            }
        }
    }
    std::chrono::milliseconds interval_;
    Reader reader_;
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<Subscription> subscriptions_;
    Snapshot latest_;
    uint64_t generation_ = 0;
    uint64_t sequence_ = 0;
    uint64_t wake_ = 0;
    bool stopped_ = false;
    std::thread worker_;
};

inline Service& shared() { static Service service; return service; }
inline void notifySaved() { shared().notifySaved(); }
inline void shutdown() { shared().stop(); }
} // namespace jp_shader_watch
