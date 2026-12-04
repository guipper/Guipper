#pragma once

// Opt-in, bounded CPU/event tracing. No OF/GL dependency: workers may record
// timings, but snapshots/export belong outside the measured render interval.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace jp_perf {
using Clock = std::chrono::steady_clock;
inline bool enabled() {
    static const bool value = std::getenv("GUIPPER_PROFILE") || std::getenv("GUIPPER_PROFILE_REPORT");
    return value;
}
inline double milliseconds(Clock::time_point from) {
    return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
}
struct Sample { double timeMs = 0, valueMs = 0; uint64_t frame = 0; };
struct Summary {
    uint64_t count = 0, over33 = 0, over100 = 0;
    double mean = 0, maximum = 0, p50 = 0, p95 = 0, p99 = 0;
    size_t retained = 0;
};
class Series {
public:
    explicit Series(size_t capacity = 32768) : capacity_(std::max(size_t(1), capacity)) {}
    void add(Sample sample) {
        if (!std::isfinite(sample.valueMs) || sample.valueMs < 0) return;
        ++count_; sum_ += sample.valueMs; maximum_ = std::max(maximum_, sample.valueMs);
        over33_ += sample.valueMs > 33.; over100_ += sample.valueMs > 100.;
        if (samples_.size() < capacity_) samples_.push_back(sample);
        else { samples_[next_] = sample; next_ = (next_ + 1) % capacity_; }
    }
    std::vector<Sample> samples() const {
        if (samples_.size() < capacity_ || next_ == 0) return samples_;
        std::vector<Sample> ordered; ordered.reserve(samples_.size());
        ordered.insert(ordered.end(), samples_.begin() + next_, samples_.end());
        ordered.insert(ordered.end(), samples_.begin(), samples_.begin() + next_);
        return ordered;
    }
    Summary summary() const {
        Summary result; result.count = count_; result.over33 = over33_; result.over100 = over100_;
        result.mean = count_ ? sum_ / count_ : 0.; result.maximum = maximum_; result.retained = samples_.size();
        std::vector<double> values; values.reserve(samples_.size());
        for (const auto &sample : samples_) values.push_back(sample.valueMs);
        std::sort(values.begin(), values.end());
        auto percentile = [&](double q) { return values.empty() ? 0. : values[std::min(values.size()-1, size_t(std::ceil(q*values.size()))-1)]; };
        result.p50 = percentile(.50); result.p95 = percentile(.95); result.p99 = percentile(.99);
        return result;
    }
private:
    size_t capacity_, next_ = 0;
    uint64_t count_ = 0, over33_ = 0, over100_ = 0;
    double sum_ = 0, maximum_ = 0;
    std::vector<Sample> samples_;
};
struct Trace {
    std::mutex mutex;
    Clock::time_point start = Clock::now(), previousFrame{};
    uint64_t frame = 0;
    std::map<std::string, Series> series;
};
inline Trace &trace() { static Trace value; return value; }
inline void record(const std::string &name, double ms) {
    if (!enabled()) return;
    auto &t = trace(); std::lock_guard<std::mutex> lock(t.mutex);
    // Metric names must describe stages, never per-node IDs or file names.
    if (t.series.size() >= 96 && !t.series.count(name)) return;
    t.series[name].add({milliseconds(t.start), ms, t.frame});
}
inline void beginFrame() {
    if (!enabled()) return;
    auto &t = trace(); std::lock_guard<std::mutex> lock(t.mutex);
    const auto now = Clock::now(); ++t.frame;
    if (t.previousFrame != Clock::time_point{})
        t.series["frame.interval"].add({milliseconds(t.start), std::chrono::duration<double,std::milli>(now-t.previousFrame).count(),t.frame});
    t.previousFrame = now;
}
inline void reset() {
    auto &t = trace(); std::lock_guard<std::mutex> lock(t.mutex);
    t.series.clear(); t.start = Clock::now(); t.previousFrame = {}; t.frame = 0;
}
inline std::map<std::string, Series> snapshot() {
    auto &t = trace(); std::lock_guard<std::mutex> lock(t.mutex); return t.series;
}
class Scope {
public:
    explicit Scope(const char *name) : name_(enabled() ? name : nullptr), start_(name_ ? Clock::now() : Clock::time_point{}) {}
    ~Scope() { if (name_) record(name_, milliseconds(start_)); }
    Scope(const Scope &) = delete; Scope &operator=(const Scope &) = delete;
private:
    const char *name_; Clock::time_point start_;
};
} // namespace jp_perf
