#pragma once
#include "ofMain.h"
#include "jp_perf.h"
#include "jp_storage.h"
#include <array>

namespace jp_perf {
// One query at a time; update and UI are disjoint. Read only available results,
// at least two frames later. Exhaustion drops a measurement, never waits.
class GpuQueries {
public:
    struct Slot { GLuint id = 0; bool pending = false; uint64_t frame = 0; std::string name; };
    void initialize() {
        if (initialized_ || !enabled()) return;
        initialized_ = true;
#if !defined(TARGET_OPENGLES) && !defined(TARGET_OSX)
        available_ = GLEW_VERSION_3_3 || GLEW_ARB_timer_query;
        if (available_) for (auto &slot : slots_) glGenQueries(1, &slot.id);
#endif
    }
    void poll() {
        initialize(); ++frame_;
#if !defined(TARGET_OPENGLES) && !defined(TARGET_OSX)
        if (!available_) return;
        for (auto &slot : slots_) if (slot.pending && frame_ >= slot.frame + 2) {
            GLint ready = GL_FALSE;
            glGetQueryObjectiv(slot.id, GL_QUERY_RESULT_AVAILABLE, &ready);
            if (!ready) continue;
            GLuint64 ns = 0; glGetQueryObjectui64v(slot.id, GL_QUERY_RESULT, &ns);
            record(slot.name, double(ns) / 1000000.); slot.pending = false;
        }
#endif
    }
    int begin(const char *name) {
        initialize();
#if !defined(TARGET_OPENGLES) && !defined(TARGET_OSX)
        if (!available_ || active_ >= 0) return -1;
        for (size_t i=0; i<slots_.size(); ++i) if (!slots_[i].pending) {
            slots_[i].name = name; slots_[i].frame = frame_;
            glBeginQuery(GL_TIME_ELAPSED, slots_[i].id); active_ = int(i); return active_;
        }
        ++dropped_;
#endif
        return -1;
    }
    void end(int index) {
#if !defined(TARGET_OPENGLES) && !defined(TARGET_OSX)
        if (index >= 0 && active_ == index) {
            glEndQuery(GL_TIME_ELAPSED); slots_[index].pending = true; active_ = -1;
        }
#endif
    }
    void clear() {
#if !defined(TARGET_OPENGLES) && !defined(TARGET_OSX)
        if (active_ >= 0) end(active_);
        for (auto &slot : slots_) if (slot.id) { glDeleteQueries(1, &slot.id); slot.id = 0; slot.pending = false; }
#endif
    }
    bool available() const { return available_; }
    uint64_t dropped() const { return dropped_; }
private:
    std::array<Slot, 16> slots_{};
    bool initialized_ = false, available_ = false;
    int active_ = -1; uint64_t frame_ = 0, dropped_ = 0;
};
inline GpuQueries &gpu() { static GpuQueries value; return value; }
class GpuScope {
public:
    explicit GpuScope(const char *name) : slot_(enabled() ? gpu().begin(name) : -1) {}
    ~GpuScope() { if (slot_ >= 0) gpu().end(slot_); }
private: int slot_;
};
inline bool writeReport(const std::string &path, ofJson metadata = ofJson::object()) {
    if (!enabled() || path.empty()) return false;
    ofJson report; report["schema"] = 1; report["metadata"] = std::move(metadata);
    report["gpu_timing"] = gpu().available() ? "asynchronous GL_TIME_ELAPSED" : "unavailable: CPU only";
    report["gpu_samples_dropped"] = gpu().dropped();
    report["percentile_window"] = "last 32768 samples per metric; counts/mean/max cover entire measurement";
    for (const auto &entry : snapshot()) {
        const auto s = entry.second.summary(); auto &metric = report["metrics"][entry.first];
        metric = {{"count",s.count},{"retained",s.retained},{"mean_ms",s.mean},{"max_ms",s.maximum},
            {"p50_ms",s.p50},{"p95_ms",s.p95},{"p99_ms",s.p99},{"over_33ms",s.over33},{"over_100ms",s.over100}};
        auto samples = ofJson::array();
        for (const auto &sample : entry.second.samples()) samples.push_back({sample.timeMs,sample.frame,sample.valueMs});
        metric["samples_time_frame_ms"] = std::move(samples);
    }
    try { jp::atomicWrite(path, report.dump()); return true; }
    catch (const std::exception &e) { ofLogError("profile") << e.what(); return false; }
}
} // namespace jp_perf
