#include "../src/JPutils/jp_import_catalog.h"
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>

namespace fs=std::filesystem;
using namespace jp_import;
static void put(const fs::path& p,const std::string& text) {
    fs::create_directories(p.parent_path());std::ofstream out(p);out<<text;
}
static const Entry* find(const Result& r,const std::string& path) {
    for(const auto& f:r.folders)for(const auto& e:f.shaders)if(e.path==path)return &e;
    return nullptr;
}
int main() {
    assert(integerDecimal(0)=="0");
    assert(integerDecimal(-123)=="-123");
    assert(integerDecimal(std::numeric_limits<int64_t>::min())=="-9223372036854775808");
    assert(integerDecimal(std::numeric_limits<uint64_t>::max())=="18446744073709551615");
#if defined(__SIZEOF_INT128__)
    const __int128 wide=(static_cast<__int128>(1)<<100)+123;
    assert(integerDecimal(wide)=="1267650600228229401496703205499");
    assert(integerDecimal(-wide)=="-1267650600228229401496703205499");
    const __int128 halfMinimum=-(static_cast<__int128>(1)<<126);
    assert(integerDecimal(halfMinimum+halfMinimum)=="-170141183460469231731687303715884105728");
#endif
    const auto root=fs::temp_directory_path()/("guipper-import-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Request request;request.data=root/"profile";request.bundle=root/"bundle";request.config=root/"config";
    const std::string path="shaders/generative/a.frag";
    put(request.data/path,"void main() {}");put(request.bundle/path,"void main() {}");
    put(request.data/"shaders/generative/_helper.frag","void helper() {}");
    put(request.data/"shaders/generative/no-main.frag","float x;");
    put(request.data/"savefiles/a.xml","<box><directory>a</directory></box><box><directory>b</directory></box>");
    put(request.bundle/"savefiles/a.xml","<box><directory>bundle-shadowed</directory></box>");
    put(request.bundle/"groups/g.xml","<box><directory>g</directory></box>");
    put(request.data/"savefiles/recovered.xml","<box/>");
    put(request.data/"savefiles/bad.xml","<box");
    put(request.config/"shader_favorites.xml","<favorite>shaders/generative/a.frag</favorite><folder><id>x</id><name>Local</name></folder><assign><path>shaders/generative/a.frag</path><target>custom:x</target></assign>");
    Cache cache;auto first=scan(request,cache);
    assert(first.success&&first.filesRead>0&&first.xmlParsed>0);
    assert(find(first,path)&&find(first,path)->standalone&&!find(first,path)->personal);
    assert(!find(first,"shaders/generative/_helper.frag")&&!find(first,"shaders/generative/no-main.frag"));
    assert(find(first,"savefiles/a.xml")&&find(first,"savefiles/a.xml")->metadata.groupPath=="savefiles/a.xml");
    assert(find(first,"groups/g.xml")&&find(first,"groups/g.xml")->metadata.groupPath==(request.bundle/"groups/g.xml").generic_string());
    assert(!find(first,"savefiles/recovered.xml")&&!find(first,"savefiles/bad.xml"));
    assert(first.favorites==std::vector<std::string>{path});
    assert(first.customFolders.size()==1&&first.assignments[path]==std::vector<std::string>{"custom:x"});
    auto cached=scan(request,cache);
    assert(cached.fingerprint==first.fingerprint&&cached.filesRead==0&&cached.xmlParsed==0);
    put(request.data/path,"void main() { float changed=1.; }");
    auto changed=scan(request,cache);assert(changed.fingerprint!=first.fingerprint&&changed.filesRead==1);
    assert(find(changed,path)->personal&&changed.xmlParsed==0);
    fs::remove(request.data/path);
    auto removed=scan(request,cache);assert(!find(removed,path));
    put(request.data/path,"void main() {}");
    Json entry={{"path",path},{"category","generative"},{"name",{{"en","A"},{"es","Uno"}}},{"description",{{"en","Test"},{"es","Prueba"}}},
        {"tags",Json::array()},{"inputs",Json::array()},{"user_visible",false},{"needs_parameters",false},{"group_path",""}};
    put(root/"catalog.json",Json({{"format",1},{"entries",Json::array({entry})}}).dump());
    request.explicitUser=true;request.userList=(root/"catalog.json").string();
    auto user=scan(request,cache);assert(user.success&&user.userLibrary&&!find(user,path));
    request.curated=true;request.curatedList=request.userList;
    auto curated=scan(request,cache);assert(curated.success&&curated.curated&&find(curated,path));
    assert(find(curated,"shaders/generative/_helper.frag")&&!find(curated,"shaders/generative/_helper.frag")->standalone);
    put(request.config/"curated-names.json",Json({{path,{{"en","Renamed"}}}}).dump());
    auto named=scan(request,cache);assert(find(named,path)->displayName(false)=="Renamed");
    put(root/"catalog.json","invalid");auto invalid=scan(request,cache);assert(!invalid.success&&!invalid.error.empty());
    // The worker is bounded and only publishes the newest generation.
    Worker worker;worker.setWriter([](const fs::path& p,const std::string& bytes){put(p,bytes);});
    request.curated=request.explicitUser=false;
    worker.request(request);
    auto empty=request;empty.data=root/"missing";empty.bundle=root/"also-missing";
    const auto last=worker.request(empty);
    std::optional<Result> result;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(!(result=worker.take())&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(1));
    assert(result&&result->generation==last&&result->folders.empty());
    worker.request(request);worker.cancel();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));assert(!worker.take());
    worker.enqueueWrite(root/"writes/prefs.json","first");worker.enqueueWrite(root/"writes/prefs.json","latest");worker.finish();
    std::ifstream saved(root/"writes/prefs.json");std::string value;saved>>value;assert(value=="latest");
    fs::remove_all(root);std::cout<<"import_catalog_tests: passed\n";
}
