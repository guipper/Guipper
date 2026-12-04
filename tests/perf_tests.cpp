#include "../src/JPutils/jp_perf.h"
#include <cassert>
#include <iostream>
#include <limits>
#include <thread>
int main() {
    jp_perf::Series empty(4); assert(empty.summary().count == 0);
    jp_perf::Series series(4);
    for (int i=1; i<=6; ++i) series.add({double(i),double(i*25),uint64_t(i)});
    const auto s=series.summary();
    assert(s.count==6 && s.retained==4 && s.mean==87.5 && s.maximum==150);
    assert(s.p50==100 && s.p95==150 && s.p99==150 && s.over33==5 && s.over100==2);
    const auto retained=series.samples(); assert(retained.front().frame==3 && retained.back().frame==6);
    series.add({0,std::numeric_limits<double>::quiet_NaN(),0}); series.add({0,-1,0});
    assert(series.summary().count==6);
    // Export snapshots are independent from recording and worker-safe.
    if (jp_perf::enabled()) {
        jp_perf::reset(); std::vector<std::thread> workers;
        for (int i=0;i<4;++i) workers.emplace_back([]{for(int j=0;j<1000;++j)jp_perf::record("worker",1.);});
        for (auto &worker:workers) worker.join();
        const auto snapshot=jp_perf::snapshot(); assert(snapshot.at("worker").summary().count==4000);
        jp_perf::reset(); assert(jp_perf::snapshot().empty()); assert(snapshot.at("worker").summary().count==4000);
    }
    std::cout << "performance samples: PASS\n";
}
