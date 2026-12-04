#pragma once
#include "jp_perf_gl.h"
#include "jp_app_paths.h"
#include "jp_constants.h"
#include <cstdlib>

// Explicit opt-in only, always with an isolated GUIPPER_USER_ROOT. Runs through
// the real update/draw/event loop so callback stalls appear in frame intervals.
// Header-only to keep Makefile/Qbs/Visual Studio builds in agreement.
namespace jp_perf_benchmark {
struct State {
    bool enabled = false, measuring = false, done = false;
    double start = 0, warmup = 30, duration = 300;
    int lastAction = -1;
    std::string scene, actions = "panels";
};
inline State &state() { static State value; return value; }
inline double secondsEnv(const char *name, double fallback) {
    const char *value = std::getenv(name); if (!value) return fallback;
    char *end = nullptr; const double parsed = std::strtod(value, &end);
    return end && !*end && std::isfinite(parsed) && parsed >= 0 ? parsed : fallback;
}
inline void setup(ofApp &app) {
    const char *scene = std::getenv("GUIPPER_PERF_SCENE");
    if (!scene) return;
    if (!std::getenv("GUIPPER_USER_ROOT") ||
        !std::filesystem::path(std::getenv("GUIPPER_USER_ROOT")).is_absolute() ||
        !std::getenv("GUIPPER_PROFILE_REPORT"))
        throw std::runtime_error("Benchmark requires isolated GUIPPER_USER_ROOT and GUIPPER_PROFILE_REPORT");
    auto &s = state(); s.scene = scene; s.enabled = true;
    s.warmup = secondsEnv("GUIPPER_PERF_WARMUP",30); s.duration = secondsEnv("GUIPPER_PERF_SECONDS",300);
    if (const char *actions=std::getenv("GUIPPER_PERF_ACTIONS")) s.actions=actions;
    if (s.actions != "panels" && s.actions != "idle") throw std::runtime_error("Unknown benchmark actions");
    app.boxes.clear();
    jp_constants::setrenderWidth(1920); jp_constants::setrenderHeight(1080);
    ofSetWindowShape(1280,720); ofSetFrameRate(60);
    ofSeedRandom(12345);
    if (s.scene == "synthetic50" || s.scene == "synthetic100") {
        const auto root = jp::AppPaths::current().cache / "performance-fixtures";
        const auto source = root / "source.frag", effect = root / "effect.frag";
        jp::atomicWrite(source, "#version 150\nuniform vec2 resolution;\nuniform float time;\nout vec4 fragColor;\nvoid main(){vec2 uv=gl_FragCoord.xy/resolution;fragColor=vec4(uv,.5+.5*sin(time+uv.x*20.),1.);}\n");
        jp::atomicWrite(effect, "#version 150\nuniform vec2 resolution;\nuniform sampler2D textura1;\nuniform float gain=1.; // min:0 max:1 default:1\nout vec4 fragColor;\nvoid main(){fragColor=texture(textura1,gl_FragCoord.xy/resolution);}\n");
        const int count = s.scene == "synthetic50" ? 50 : 100;
        for (int i=0; i<count; ++i) {
            auto *node=app.boxes.addBox((i ? effect : source).string(),100+(i%10)*150,100+(i/10)*150);
            if (!node) throw std::runtime_error("Cannot construct benchmark graph");
            node->setonoff(true);
            if (i) node->fbohandlergroup.setFboPointer(&app.boxes.boxes[i-1]->fbo,&app.boxes.boxes[i-1]->name,0);
        }
        app.activerender=count-1;
    } else {
        if (!app.loadSession(s.scene)) throw std::runtime_error("Cannot load benchmark composition: "+s.scene);
    }
    if (!app.boxes.boxes.empty()) app.boxes.selectOpenBoxByIndex(std::max(0,std::min(app.activerender,int(app.boxes.boxes.size())-1)));
    app.pantallaActiva=app.NODOS; app.clearFieldFocus();
    s.start=ofGetElapsedTimef();
    ofLogNotice("perf-benchmark") << "scene=" << s.scene << " nodes=" << app.boxes.boxes.size()
        << " warmup=" << s.warmup << " seconds=" << s.duration;
}
inline void action(ofApp &app,int actionIndex) {
    const int stage=actionIndex%4, cycle=actionIndex/4;
    app.clearFieldFocus();
    const bool keyboard=cycle%2==0;
    if (keyboard) { app.keyPressed(stage==0?'4':stage==1?'1':'z'); return; }
    const std::string label=stage==0?"IMPORT":stage==1?"NODES":"CUE";
    for (const auto &item:app.buildScreenBar()) if (item.label==label) {
        app.mousePressed(int(item.rect.getCenter().x),int(item.rect.getCenter().y),OF_MOUSE_BUTTON_LEFT);
        app.mouseReleased(int(item.rect.getCenter().x),int(item.rect.getCenter().y),OF_MOUSE_BUTTON_LEFT);return;
    }
    throw std::runtime_error("Benchmark toolbar action unavailable: "+label);
}
inline void update(ofApp &app) {
    auto &s=state(); if (!s.enabled || s.done) return;
    const double now=ofGetElapsedTimef();
    if (!s.measuring) {
        if(now-s.start<s.warmup)return;
        jp_perf::reset();jp_perf::beginFrame();s.measuring=true;s.start=now;
    }
    const double elapsed=now-s.start;
    if (elapsed>=s.duration) {
        s.done=true;ofLogNotice("perf-benchmark") << "complete scene=" << s.scene << " actions=" << s.lastAction+1;
        ofExit();return;
    }
    // Four actions every ten seconds: 30 open/close cycles per 5-minute run.
    if (s.actions=="panels") {
        const int next=int(elapsed/2.5);
        if (next>s.lastAction) {s.lastAction=next;action(app,next);}
    }
}
} // namespace jp_perf_benchmark
