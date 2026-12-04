#pragma once

#include "jp_box_preset.h"
#include <chrono>
#include <deque>

// All calls, including destruction, belong to the render thread. Retired nodes
// cannot render, capture or follow borrowed graph links. In particular a group
// is flattened here: deferring its recursive clear() would just move the stall
// to a later frame rather than bound it.
namespace jp_box_retirement {
class Queue {
public:
    Queue() = default;
    Queue(const Queue &) = delete;
    Queue &operator=(const Queue &) = delete;
    ~Queue() { flush(); }

    void retire(JPbox *box) {
        if (!box) return;
        if (auto *group = dynamic_cast<JPbox_preset *>(box)) {
            std::vector<JPbox *> children;
            children.swap(group->boxes);
            for (auto *child : children) retire(child);
        }
        box->setCaptureActive(false);
        box->setRenderThisFrame(false);
        box->fbohandlergroup.clear();
        nodes.push_back(box);
    }

    void drain(double budgetMs = 2.0) {
        const auto start = std::chrono::steady_clock::now();
        while (!nodes.empty()) {
            auto *box = nodes.front(); nodes.pop_front();
            box->clear(); delete box;
            if (std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - start).count() >= budgetMs) break;
        }
    }
    void flush() { while (!nodes.empty()) drain(1000.0); }
    bool empty() const { return nodes.empty(); }
    std::size_t size() const { return nodes.size(); }

private:
    std::deque<JPbox *> nodes;
};
}
