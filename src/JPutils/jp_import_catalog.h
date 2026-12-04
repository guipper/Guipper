#pragma once

#include "jp_shader_catalog.h"
#include "jp_perf.h"
#include <pugixml.hpp>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>

// IMPORT's worker owns only filesystem data. No ofApp, GL object, or live graph
// is reachable from it. Requests capture resolved roots on the main thread.
namespace jp_import {
namespace fs = std::filesystem;
using Json = nlohmann::json;
struct Entry {
    std::string name, path;
    bool favorite=false, catalogued=false, official=false, personal=false;
    bool standalone=true, assignedCopy=false;
    jp_shader_catalog::Entry metadata;
    std::string displayName(bool es) const { return catalogued ? metadata.name.get(es) : name; }
};
struct Folder {
    std::string name, path;
    bool expanded=false;
    std::string category;
    bool isFavorites=false, isCustomFolder=false;
    std::string customFolderId;
    std::vector<Entry> shaders;
};
struct Request {
    fs::path data, bundle, config;
    std::string curatedList, userList;
    bool curated=false, explicitUser=false;
    std::function<std::string(std::string)> normalizePath;
};
struct Result {
    uint64_t generation=0, fingerprint=0;
    std::vector<Folder> folders;
    bool curated=false, userLibrary=false, success=true;
    std::string reviewFile, error;
    Json names=Json::object();
    std::vector<std::string> favorites;
    std::vector<std::pair<std::string,std::string>> customFolders;
    std::map<std::string,std::vector<std::string>> assignments;
    size_t filesRead=0, xmlParsed=0;
};
inline std::string lower(std::string v) {
    for (auto& c:v) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return v;
}
inline void hashCombine(uint64_t& h, const std::string& v) {
    // Deterministic FNV-1a, used only to avoid rebuilding an unchanged view.
    for(unsigned char c:v) {h^=c;h*=1099511628211ull;}
    h^=0xff;h*=1099511628211ull;
}
template<typename Integer>
std::string integerDecimal(Integer value) {
    // libc++ uses a 128-bit file-clock representation on macOS. to_string
    // has no overload for it; narrowing it would lose change information.
    // Work on signed remainders so the minimum signed value is safe too.
    static_assert(std::numeric_limits<Integer>::is_integer,"integer clock representation required");
    bool negative=false;
    if constexpr(std::numeric_limits<Integer>::is_signed)negative=value<Integer(0);
    std::string result;
    do {
        int digit=static_cast<int>(value%Integer(10));
        if(digit<0)digit=-digit;
        result.push_back(static_cast<char>('0'+digit));
        value/=Integer(10);
    } while(value!=Integer(0));
    if(negative)result.push_back('-');
    std::reverse(result.begin(),result.end());
    return result;
}
class Cache {
    struct File {
        fs::file_time_type modified{};
        uintmax_t size=0;
        uint64_t epoch=0;
        bool valid=false, preset=false, xmlChecked=false;
        std::string bytes;
    };
    std::map<std::string,File> files;
    uint64_t epoch=0;
public:
    uint64_t fingerprint=1469598103934665603ull;
    size_t reads=0, parses=0;
    void begin() {++epoch;reads=parses=0;fingerprint=1469598103934665603ull;}
    const std::string* read(const fs::path& path) {
        const auto key=path.lexically_normal().generic_string();
        hashCombine(fingerprint,key);
        auto& file=files[key];file.epoch=epoch;
        std::error_code error;
        const auto modified=fs::last_write_time(path,error);
        if(error) {file.valid=false;file.bytes.clear();hashCombine(fingerprint,"absent");return nullptr;}
        const auto size=fs::file_size(path,error);
        if(error) {file.valid=false;file.bytes.clear();hashCombine(fingerprint,"unreadable");return nullptr;}
        hashCombine(fingerprint,integerDecimal(modified.time_since_epoch().count()));
        hashCombine(fingerprint,std::to_string(size));
        if(!file.valid || file.modified!=modified || file.size!=size) {
            std::ifstream stream(path,std::ios::binary);
            if(!stream) {file.valid=false;return nullptr;}
            std::ostringstream bytes;bytes<<stream.rdbuf();
            if(stream.bad()) {file.valid=false;return nullptr;}
            file.bytes=bytes.str();file.modified=modified;file.size=size;
            file.valid=true;file.xmlChecked=false;++reads;
        }
        return &file.bytes;
    }
    bool isPreset(const fs::path& path) {
        const auto* bytes=read(path);if(!bytes)return false;
        auto& file=files.at(path.lexically_normal().generic_string());
        if(!file.xmlChecked) {
            pugi::xml_document xml;
            file.preset=xml.load_buffer(bytes->data(),bytes->size()) && xml.child("box");
            file.xmlChecked=true;++parses;
        }
        return file.preset;
    }
    void end() {for(auto i=files.begin();i!=files.end();)if(i->second.epoch!=epoch)i=files.erase(i);else ++i;}
};
inline std::vector<fs::path> list(const fs::path& root, const char* extension, bool recursive, bool helpers=false) {
    std::vector<fs::path> paths;std::error_code error;
    auto take=[&](const fs::directory_entry& e) {
        if(!e.is_regular_file(error)) {error.clear();return;}
        const auto name=e.path().filename().string();
        if(name.empty() || name[0]=='.' || lower(e.path().extension().string())!=extension)return;
        if(!helpers&&std::string(extension)==".frag" && name[0]=='_')return;
        paths.push_back(e.path());
    };
    if(recursive)for(fs::recursive_directory_iterator i(root,error),end;i!=end&&!error;i.increment(error))take(*i);
    else for(fs::directory_iterator i(root,error),end;i!=end&&!error;i.increment(error))take(*i);
    std::sort(paths.begin(),paths.end());return paths;
}
inline Result scan(const Request& request, Cache& cache, const std::function<bool()>& cancelled={}) {
    jp_perf::Scope scope("import.scan");
    Result result;result.curated=request.curated;cache.begin();
    hashCombine(cache.fingerprint,request.curated?"curated":"normal");
    hashCombine(cache.fingerprint,request.data.generic_string());
    hashCombine(cache.fingerprint,request.bundle.generic_string());
    hashCombine(cache.fingerprint,request.config.generic_string());
    const auto stop=[&] {return cancelled && cancelled();};
    auto finish=[&] {result.fingerprint=cache.fingerprint;result.filesRead=cache.reads;result.xmlParsed=cache.parses;cache.end();return std::move(result);};
    const auto bundledSelection=request.bundle/"shader-selection.json";
    std::error_code error;
    result.userLibrary=!request.curated && (request.explicitUser || fs::is_regular_file(bundledSelection,error));
    const fs::path catalogFile=request.curated ? fs::path(request.curatedList) : result.userLibrary ?
        (request.explicitUser ? fs::path(request.userList) : bundledSelection) : request.bundle/"shader-library.json";
    if(request.curated || result.userLibrary)result.reviewFile=catalogFile.string();
    std::map<std::string,jp_shader_catalog::Entry> catalog;
    try {
        // Check before reading; a corrupt local catalog should not allocate its
        // entire size on the worker merely to reject it afterwards.
        const auto catalogSize=fs::file_size(catalogFile,error);
        if(!error&&catalogSize>1024*1024)throw std::runtime_error("Shader catalog is too large");
        error.clear();
        const auto* bytes=cache.read(catalogFile);
        if(bytes) {
            if(bytes->size()>1024*1024)throw std::runtime_error("Shader catalog is too large");
            const auto json=Json::parse(*bytes);
            const auto entries=(request.curated||result.userLibrary) ? jp_shader_catalog::parseCurated(json) : jp_shader_catalog::parse(json);
            for(const auto& entry:entries)if(!result.userLibrary || entry.userVisible)catalog.emplace(entry.path,entry);
        } else if(request.curated||result.userLibrary)throw std::runtime_error("Shader selection list not found");
    } catch(const std::exception& e) {
        catalog.clear();result.error=e.what();
        if(request.curated||result.userLibrary){result.success=false;return finish();}
    }
    if(stop())return finish();
    if(request.curated) {
        try {
            if(const auto* bytes=cache.read(request.config/"curated-names.json")) {
                result.names=Json::parse(*bytes);
                if(!result.names.is_object())throw std::runtime_error("Invalid name preferences");
            }
        } catch(const std::exception& e) {result.names=Json::object();result.error=e.what();}
        for(const auto& file:list(request.data/"shaders",".frag",true,true)) {
            if(stop())return finish();
            const auto path="shaders/"+file.lexically_relative(request.data/"shaders").generic_string();
            if(catalog.count(path))continue;
            jp_shader_catalog::Entry entry;entry.path=path;entry.userVisible=false;
            entry.name={file.stem().string(),file.stem().string()};
            entry.description={"Pending review.","Pendiente de revisión."};
            entry.category=path.rfind("shaders/generative/",0)==0?"generative":path.rfind("shaders/imageprocessing/",0)==0?"effects":
                path.rfind("shaders/blending/",0)==0?"mixers":path.rfind("shaders/contrib/",0)==0?"contrib":path.rfind("shaders/combo/",0)==0?"combo":"internal";
            const auto* bytes=cache.read(file);
            if(!bytes||bytes->find("void main")==std::string::npos)entry.category="internal";
            catalog.emplace(path,std::move(entry));
        }
        for(auto& item:catalog) {
            const auto found=result.names.find(item.first);if(found==result.names.end()||!found->is_object())continue;
            if(found->contains("en")&&(*found)["en"].is_string())item.second.name.en=(*found)["en"].get<std::string>();
            if(found->contains("es")&&(*found)["es"].is_string())item.second.name.es=(*found)["es"].get<std::string>();
        }
    }
    std::set<std::string> listed;
    auto append=[&](Folder& folder,const std::string& path,const fs::path& absolute) {
        if(listed.count(path)||((request.curated||result.userLibrary)&&!catalog.count(path)))return;
        const auto* bytes=cache.read(absolute);
        const bool standalone=bytes&&bytes->find("void main")!=std::string::npos;
        const auto metadata=catalog.find(path);
        if(!standalone&&!request.curated&&(metadata==catalog.end()||metadata->second.groupPath.empty()))return;
        Entry entry;entry.name=fs::path(path).stem().string();entry.path=path;entry.standalone=standalone;
        const auto* bundled=cache.read(request.bundle/path);
        entry.personal=!bytes||!bundled||*bytes!=*bundled;
        if(metadata!=catalog.end()) {entry.catalogued=true;entry.metadata=metadata->second;entry.official=!request.curated&&!result.userLibrary&&!entry.personal;}
        listed.insert(path);folder.shaders.push_back(std::move(entry));
    };
    for(const std::string category:{"generative","effects","mixers","contrib","combo","internal"}) {
        Folder folder;folder.name=jp_shader_catalog::categoryName(category,false);folder.path="catalog:"+category;folder.category=category;folder.expanded=true;
        for(const auto& pair:catalog) {
            if(stop())return finish();
            if(pair.second.category==category)append(folder,pair.first,request.data/pair.first);
        }
        if(!folder.shaders.empty())result.folders.push_back(std::move(folder));
    }
    if(!request.curated&&!result.userLibrary) {
        for(const std::string name:{"", "blending","contrib","generative","imageprocessing","Getting Started","jpshadereditor"}) {
            Folder folder;folder.name=name.empty()?"root":name;folder.path=name.empty()?"shaders":"shaders/"+name;folder.expanded=name.empty();
            for(const auto& path:list(request.data/folder.path,".frag",false)) {
                if(stop())return finish();
                append(folder,folder.path+"/"+path.filename().generic_string(),path);
            }
            if(!folder.shaders.empty())result.folders.push_back(std::move(folder));
        }
        Folder folder;folder.name=folder.path=folder.category="presets";
        std::set<std::string> seen;
        for(const std::string prefix:{"savefiles","groups"})for(const auto& base:{request.data,request.bundle}) {
            if(base.empty())continue;
            const auto root=base/prefix;
            for(const auto& path:list(root,".xml",true)) {
                if(stop())return finish();
                const auto relative=prefix+"/"+path.lexically_relative(root).generic_string();
                if(relative=="savefiles/recovered.xml"||!seen.insert(relative).second||!cache.isPreset(path))continue;
                Entry entry;entry.name=path.stem().string();entry.path=relative;entry.personal=entry.catalogued=true;
                entry.metadata.path=relative;entry.metadata.category="presets";
                entry.metadata.groupPath=fs::is_regular_file(request.data/relative,error)?relative:path.generic_string();error.clear();
                entry.metadata.name={entry.name,entry.name};
                const bool group=prefix=="groups";
                entry.metadata.description={(group?"Saved group preset (":"Saved preset (")+relative+")",(group?"Preset de grupo guardado (":"Preset guardado (")+relative+")"};
                folder.shaders.push_back(std::move(entry));
            }
        }
        if(!folder.shaders.empty())result.folders.push_back(std::move(folder));
    }
    if(const auto* bytes=cache.read(request.config/"shader_favorites.xml")) {
        pugi::xml_document xml;
        if(xml.load_buffer(bytes->data(),bytes->size())) {
            auto normalized=[&](std::string p) {
                if(request.normalizePath)return request.normalizePath(std::move(p));
                std::replace(p.begin(),p.end(),'\\','/');return p;
            };
            for(const auto& n:xml.children("favorite"))if(*n.child_value())result.favorites.push_back(normalized(n.child_value()));
            for(const auto& n:xml.children("folder")) {
                std::string id=n.child("id")?n.child_value("id"):n.attribute("id").value();
                std::string name=n.child("name")?n.child_value("name"):n.attribute("name").value();
                if(!id.empty()&&!name.empty())result.customFolders.emplace_back(id,name);
            }
            for(const auto& n:xml.children("assign")) {
                auto path=normalized(n.child("path")?n.child_value("path"):n.attribute("path").value());
                std::string target=n.child("target")?n.child_value("target"):n.attribute("target").value();
                auto& values=result.assignments[path];
                if(!path.empty()&&!target.empty()&&std::find(values.begin(),values.end(),target)==values.end())values.push_back(target);
            }
        }
    }
    return finish();
}

// One scan in flight and one latest pending request, regardless of how quickly
// the panel is toggled. A superseded completion never replaces a newer view.
class Worker {
    std::mutex mutex;
    std::condition_variable wake;
    std::thread thread;
    std::atomic<uint64_t> latest{0};
    std::atomic<bool> stopping{false};
    std::optional<std::pair<uint64_t,Request>> pending;
    std::optional<Result> ready;
    std::map<fs::path,std::string> writes;
    std::vector<std::string> errors;
    std::function<void(const fs::path&,const std::string&)> write;
    Cache cache;
    void start() {if(!thread.joinable())thread=std::thread([this]{run();});}
    void run() {
        for(;;) {
            std::optional<std::pair<uint64_t,Request>> task;
            std::map<fs::path,std::string> batch;
            {std::unique_lock<std::mutex> lock(mutex);wake.wait(lock,[this]{return stopping||pending||!writes.empty();});
                batch.swap(writes);
                if(!stopping){task=std::move(pending);pending.reset();}
            }
            for(const auto& item:batch)try{
                jp_perf::Scope scope("import.preferences");
                if(write)write(item.first,item.second);
            }catch(const std::exception& e){std::lock_guard<std::mutex> lock(mutex);if(errors.size()<16)errors.push_back(e.what());}
            if(stopping)break;
            if(!task)continue;
            Result result;
            try {result=scan(task->second,cache,[this,&task]{return stopping||latest!=task->first;});}
            catch(const std::exception& e){result.success=false;result.error=e.what();}
            result.generation=task->first;
            {std::lock_guard<std::mutex> lock(mutex);if(!stopping&&latest==task->first)ready=std::move(result);}
        }
    }
public:
    Worker()=default;
    Worker(const Worker&)=delete;
    Worker& operator=(const Worker&)=delete;
    ~Worker(){finish();}
    void setWriter(std::function<void(const fs::path&,const std::string&)> fn){write=std::move(fn);}
    uint64_t request(Request value) {
        const auto generation=++latest;
        {std::lock_guard<std::mutex> lock(mutex);pending=std::make_pair(generation,std::move(value));ready.reset();}
        start();wake.notify_one();return generation;
    }
    std::optional<Result> take() {
        std::unique_lock<std::mutex> lock(mutex,std::try_to_lock);
        if(!lock||!ready)return {};
        auto value=std::move(ready);ready.reset();return value;
    }
    void cancel(){++latest;std::lock_guard<std::mutex> lock(mutex);pending.reset();ready.reset();}
    void enqueueWrite(fs::path path,std::string value) {
        {std::lock_guard<std::mutex> lock(mutex);writes[std::move(path)]=std::move(value);}
        start();wake.notify_one();
    }
    std::vector<std::string> takeErrors() {
        std::unique_lock<std::mutex> lock(mutex,std::try_to_lock);if(!lock)return {};
        std::vector<std::string> result;result.swap(errors);return result;
    }
    void finish(){stopping=true;++latest;wake.notify_all();if(thread.joinable())thread.join();}
};
} // namespace jp_import
