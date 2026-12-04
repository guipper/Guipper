#include "../src/JPutils/jp_shader_watch.h"
#include <cassert>
#include <atomic>
#include <future>
#include <iostream>

using namespace std::chrono_literals;
using jp_shader_watch::Service;
using jp_shader_watch::Stamp;
using jp_shader_watch::Snapshot;

template<typename Predicate> bool until(Predicate predicate) {
    const auto limit=std::chrono::steady_clock::now()+2s;
    while(std::chrono::steady_clock::now()<limit) {
        if(predicate())return true;
        std::this_thread::sleep_for(1ms);
    }
    return false;
}

int main() {
    std::atomic<int> reads{0};
    std::atomic<int> tick{1};
    Service service(5s,[&](const std::string&) {
        ++reads;
        return Stamp{tick.load()>=0,std::filesystem::file_time_type{}+std::chrono::seconds(std::abs(tick.load()))};
    });
    auto generation=service.subscribe({{"box-a","same.frag"},{"box-b","same.frag"}});
    assert(until([&]{return service.snapshot(generation).consumers.size()==2;}));
    auto first=service.snapshot(generation);
    assert(service.subscribe({{"box-b","same.frag"},{"box-a","same.frag"}})==generation);
    assert(service.snapshot(generation).sequence==first.sequence);
    // Exactly one stat per shared path in the first published observation.
    assert(reads.load()==1);
    assert(first.consumers.at("box-a").stamp.modified==first.consumers.at("box-b").stamp.modified);
    tick=2;
    service.notifySaved();
    assert(until([&]{auto s=service.snapshot(generation);return !s.consumers.empty() && s.consumers.at("box-a").stamp.modified==std::filesystem::file_time_type{}+2s;}));
    tick=-2; // missing file is represented, never thrown into render
    service.notifySaved();
    assert(until([&]{auto s=service.snapshot(generation);return !s.consumers.empty() && !s.consumers.at("box-a").stamp.exists;}));
    tick=3;
    service.notifySaved();
    assert(until([&]{auto s=service.snapshot(generation);return !s.consumers.empty() && s.consumers.at("box-a").stamp.exists;}));
    auto next=service.subscribe({{"replacement-box","same.frag"}});
    assert(next!=generation && service.snapshot(generation).consumers.empty());
    assert(until([&]{return service.snapshot(next).consumers.count("replacement-box")==1;}));
    assert(service.snapshot(next).consumers.count("box-a")==0);
    service.subscribe({});
    service.stop(); service.stop(); // shutdown wakes a sleeping worker; idempotent

    // A late filesystem response from a removed session is never published.
    std::promise<void> entered, release;
    auto gate=release.get_future().share();
    std::atomic<int> calls{0};
    Service late(20ms,[&](const std::string&) {
        if(++calls==1){entered.set_value();gate.wait();}
        return Stamp{true,std::filesystem::file_time_type{}};
    });
    generation=late.subscribe({{"old-instance","file.frag"}});
    assert(entered.get_future().wait_for(2s)==std::future_status::ready);
    next=late.subscribe({{"new-instance","file.frag"}});
    release.set_value();
    assert(until([&]{return late.snapshot(next).consumers.count("new-instance")==1;}));
    assert(late.snapshot(generation).consumers.empty());
    assert(late.snapshot(next).consumers.count("old-instance")==0);

    // Waking while a scan is in flight also invalidates that observation.
    std::promise<void> saveEntered,saveRelease;
    auto saveGate=saveRelease.get_future().share();
    calls=0;tick=1;
    Service saved(20ms,[&](const std::string&){
        int captured=tick.load();
        if(++calls==1){saveEntered.set_value();saveGate.wait();}
        return Stamp{true,std::filesystem::file_time_type{}+std::chrono::seconds(captured)};
    });
    generation=saved.subscribe({{"box","file.frag"}});
    assert(saveEntered.get_future().wait_for(2s)==std::future_status::ready);
    tick=2;saved.notifySaved();saveRelease.set_value();
    assert(until([&]{auto s=saved.snapshot(generation);return s.sequence>0;}));
    assert(saved.snapshot(generation).consumers.at("box").stamp.modified==std::filesystem::file_time_type{}+2s);
    std::cout << "shader_watch_tests passed\n";
}
