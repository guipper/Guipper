#pragma once

// Deterministic graphics regression shared by the baseline and optimized
// binaries. No test clock or frame counter is added to production code: fixture
// shaders use only pixels, input textures, and their previous output.
#include "../ofApp.h"
#include "../JPbox/jp_box_shader.h"
#include "../JPbox/jp_box_preset.h"
#include <filesystem>
#include <fstream>

namespace jp_perf_graph_visual_test {
template<class Graph>
auto preparing(Graph& graph, int) -> decltype(graph.isCuePreparing()) { return graph.isCuePreparing(); }
template<class Graph> bool preparing(Graph&, long) { return false; }

inline bool run(ofApp& app) {
    if (!std::getenv("GUIPPER_USER_ROOT")) {
        ofLogError("perf-graph-visual") << "An isolated GUIPPER_USER_ROOT is required";
        return false;
    }
    bool passed = true;
    ofJson report;
    report["failures"] = ofJson::array();
    report["images"] = ofJson::array();
    report["feedback_red"] = ofJson::array();
    auto check = [&](bool ok, const std::string& message) {
        if (!ok) { passed = false; report["failures"].push_back(message); ofLogError("perf-graph-visual") << message; }
        return ok;
    };
    const int oldWidth = jp_constants::renderWidth, oldHeight = jp_constants::renderHeight;
    constexpr int width = 96, height = 64;
    jp_constants::renderWidth = width; jp_constants::renderHeight = height;
    app.clearFieldFocus(); app.pantallaActiva = app.NODOS;
    app.boxes.clear();
    const auto folder = std::filesystem::path(ofToDataPath("perf-graph-visual", true));
    std::filesystem::create_directories(folder);
    auto write = [&](const std::string& name, const std::string& bytes) {
        const auto path = folder/name;
        std::ofstream stream(path, std::ios::binary); stream << bytes; stream.close();
        check(bool(stream), "write fixture " + name); return path.string();
    };
    const auto pattern = write("pattern.frag", R"GLSL(#version 150
uniform vec2 resolution;
out vec4 fragColor;
void main() {
    vec2 p = gl_FragCoord.xy / resolution;
    float a = p.x < 0.25 ? 0.0 : (p.x < 0.75 ? 128.0/255.0 : 1.0);
    fragColor = vec4(p.x < 0.5 ? 64.0/255.0 : 192.0/255.0,
        p.y < 0.5 ? 32.0/255.0 : 224.0/255.0,
        mod(floor(p.x*8.0)+floor(p.y*8.0),2.0) < 1.0 ? 96.0/255.0 : 160.0/255.0, a);
}
)GLSL");
    const auto invert = write("invert.frag", R"GLSL(#version 150
uniform vec2 resolution;
uniform sampler2D textura;
out vec4 fragColor;
void main() { vec4 c=texture(textura,gl_FragCoord.xy/resolution); fragColor=vec4(1.0-c.r,c.gba); }
)GLSL");
    const auto branch = write("branch.frag", R"GLSL(#version 150
uniform vec2 resolution;
uniform sampler2D textura1;
uniform sampler2D textura2;
out vec4 fragColor;
void main() { vec2 p=gl_FragCoord.xy/resolution; fragColor=p.y<0.5?texture(textura1,p):texture(textura2,p); }
)GLSL");
    const auto feedback = write("feedback.frag", R"GLSL(#version 150
uniform vec2 resolution;
uniform sampler2D feedback;
out vec4 fragColor;
void main() {
    vec2 p=gl_FragCoord.xy/resolution;
    fragColor=vec4(texture(feedback,p).r+4.0/255.0,64.0/255.0,192.0/255.0,1.0);
}
)GLSL");
    auto shader = [&](const std::string& path, const std::string& name) {
        auto* box = new JPbox_shader(); box->setup(path, name);
        box->showCode = false; box->setonoff(true); box->setBypass(false);
        check(box->shader.isLoaded(), "compile " + name);
        return box;
    };
    auto link = [&](JPbox* target, const std::string& sampler, JPbox* source) {
        const int index = target->fbohandlergroup.findIndexByName(sampler);
        if (check(index >= 0, "inlet " + sampler))
            target->fbohandlergroup.setFboPointer(&source->fbo, &source->name, index);
    };
    // Two nested groups contribute two inversions, so their final output is
    // exactly the pattern. Their XML fixtures also allow the old CUE builder
    // to load the same graph while the new builder copies its memory state.
    auto nestedPattern = [&]() -> JPbox* {
        auto* leaf = shader(pattern, "pattern-leaf");
        auto* inverse = shader(invert, "inner-inverse"); link(inverse, "textura", leaf);
        std::vector<JPbox*> children{inverse, leaf};
        ofXml state; state.appendChild("activerender").set(0);
        auto* inner = new JPbox_preset();
        inner->setupPrepared((folder/"inner.xml").string(), "inner-group", state, children);
        inner->setonoff(true); inner->activeRender = 0;
        check(inner->snapshotXml().save(inner->dir), "write inner group");
        auto* outerInverse = shader(invert, "outer-inverse"); link(outerInverse, "textura", inner);
        children = {outerInverse, inner};
        auto* outer = new JPbox_preset();
        outer->setupPrepared((folder/"outer.xml").string(), "outer-group", state, children);
        outer->setonoff(true); outer->activeRender = 0;
        check(outer->snapshotXml().save(outer->dir), "write outer group");
        return outer;
    };
    auto pixels = [](JPbox* node) { ofPixels value; if (node) node->fbo.readToPixels(value); return value; };
    auto save = [&](const std::string& name, const ofPixels& image) {
        if (!check(image.isAllocated() && image.getNumChannels() == 4, "RGBA output " + name)) return;
        check(ofSaveImage(image, (folder/(name+".png")).string()), "PNG " + name);
        std::ofstream raw(folder/(name+".rgba"), std::ios::binary);
        raw.write(reinterpret_cast<const char*>(image.getData()), std::streamsize(image.size()));
        raw.close(); check(bool(raw), "RGBA " + name);
        report["images"].push_back(name);
    };
    auto same = [&](const ofPixels& a, const ofPixels& b, const std::string& label) {
        if (!check(a.size() == b.size() && a.size() != 0, label + " dimensions")) return false;
        int maximum = 0;
        for (size_t i = 0; i < a.size(); ++i) maximum = std::max(maximum, std::abs(int(a[i])-int(b[i])));
        return check(maximum <= 1, label + " maximum channel difference " + std::to_string(maximum));
    };
    for (int count : {50, 100}) {
        app.boxes.clear();
        for (int i = 0; i < count-1; ++i)
            app.boxes.boxes.push_back(shader(i%3==0 ? branch : invert, "node-"+std::to_string(i)));
        app.boxes.boxes.push_back(nestedPattern());
        for (int i = 0; i < count-1; ++i) {
            if (i%3==0) {
                link(app.boxes.boxes[i], "textura1", app.boxes.boxes[i+1]);
                link(app.boxes.boxes[i], "textura2", app.boxes.boxes.back());
            } else link(app.boxes.boxes[i], "textura", app.boxes.boxes[i+1]);
        }
        app.activerender = 0;
        app.boxes.update(); app.boxes.update();
        auto expected = pixels(app.boxes.boxes.back());
        // First check the primitive independently: alpha must include clear,
        // semitransparent and opaque regions, with both color/orientation axes.
        if (check(expected.isAllocated(), "nested pattern allocated")) {
            check(expected.getColor(width/8,height/4).a==0, "transparent pattern band");
            check(std::abs(int(expected.getColor(width/2,height/4).a)-128)<=1, "half-alpha band");
            check(expected.getColor(width*7/8,height/4).a==255, "opaque pattern band");
            check(expected.getColor(width/8,height/4).r < expected.getColor(width*7/8,height/4).r,
                "pattern horizontal orientation");
            check(expected.getColor(width/2,height/4).g < expected.getColor(width/2,height*3/4).g,
                "pattern vertical orientation");
        }
        const auto primitive = expected;
        for (int i = count-2; i >= 0; --i)
            for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
                auto value = expected.getColor(x,y);
                if (i%3==0) { if (y >= height/2) value=primitive.getColor(x,y); }
                else value.r = 255-value.r;
                expected.setColor(x,y,value);
            }
        const auto prefix = "graph-"+std::to_string(count);
        auto before = pixels(app.boxes.boxes.front());
        same(before, expected, prefix+" CPU reference"); save(prefix+"-before",before);
        check(app.boxes.setCueBoxByIndex(0), prefix+" CUE starts");
        int steps=0;
        while (preparing(app.boxes,0) && steps++ < 10000) {
            app.boxes.update();
            same(pixels(app.boxes.boxes.front()), expected, prefix+" live while preparing");
        }
        check(!preparing(app.boxes,0) && app.boxes.getCuePreviewBox(),prefix+" CUE ready");
        for (int step=0;step<4;++step)app.boxes.update();
        auto during=pixels(app.boxes.boxes.front());
        same(during,expected,prefix+" CUE live isolation");save(prefix+"-cue",during);
        app.boxes.clearCue(); app.boxes.update();
        auto after=pixels(app.boxes.boxes.front());
        same(after,expected,prefix+" cancel isolation");save(prefix+"-cancel",after);
    }
    app.boxes.clear();
    auto* liveFeedback=shader(feedback,"live-feedback");
    app.boxes.boxes.push_back(liveFeedback); app.activerender=0;
    for (int frame=0;frame<32;++frame) {
        if(frame==8)check(app.boxes.setCueBoxByIndex(0),"feedback CUE starts");
        if(frame==24)app.boxes.clearCue();
        app.boxes.update();
        const auto image=pixels(liveFeedback);
        if(!check(image.isAllocated(),"feedback image allocated"))break;
        const auto center=image.getColor(width/2,height/2);
        report["feedback_red"].push_back(int(center.r));
        check(std::abs(int(center.r)-4*(frame+1))<=1,
            "feedback advances once at step "+std::to_string(frame)+" actual="+std::to_string(center.r));
        if(frame==7 || frame==8 || frame==23 || frame==24 || frame==31)
            save("feedback-"+std::to_string(frame),image);
    }
    app.boxes.clear();
    jp_constants::renderWidth=oldWidth; jp_constants::renderHeight=oldHeight;
    report["passed"]=passed; report["width"]=width; report["height"]=height;
    std::ofstream out(folder/"report.json");out<<report.dump(2)<<"\n";
    ofLogNotice("perf-graph-visual") << "passed=" << passed;
    return passed;
}
} // namespace jp_perf_graph_visual_test
