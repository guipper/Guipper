#pragma once
#include "ofMain.h"
#include "jp_app_paths.h"
namespace jp {
inline std::string preferencePath(const std::string& name) {
    const auto& paths = AppPaths::current();
    return paths.config.empty() ? ofToDataPath(name, true) : paths.preference(name).string();
}
inline bool saveXml(const ofXml& xml, const std::string& path) {
    try {
        if (path.empty()) return false;
        const auto target = ofToDataPath(path, true);
        if (std::filesystem::is_directory(target)) return false;
        const std::string serialized = xml.toString();
        if (xml.getChild("guipper_format") && std::filesystem::is_regular_file(target)) {
            ofXml previous;
            if (previous.load(target) && !previous.getChild("guipper_format")) {
                const auto backup = target + ".pre-v1.bak";
                if (!std::filesystem::exists(backup)) atomicWrite(backup, readBytes(target));
            }
        }
        atomicWrite(target, serialized);
        try {
            const auto& paths = AppPaths::current();
            if (!paths.data.empty() && !paths.bundle.empty() &&
                std::filesystem::is_directory(paths.bundle)) {
                auto normDrive = [](std::string s) {
                    for (char &c : s) { if (c == '\\') c = '/'; }
                    if (s.size() >= 2 && std::isalpha(static_cast<unsigned char>(s[0])) && s[1] == ':')
                        s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
                    return std::filesystem::path(s).lexically_normal();
                };
                const auto normTarget = normDrive(target);
                const auto normData = normDrive(paths.data.string());
                const auto normBundle = normDrive(paths.bundle.string());
                if (normData != normBundle) {
                    const auto relData = normTarget.lexically_relative(normData);
                    if (!relData.empty() && *relData.begin() != ".." && relData != ".") {
                        const auto first = relData.begin()->string();
                        if (first == "savefiles" || first == "groups") {
                            const auto mirror = paths.bundle / relData;
                            atomicWrite(mirror, serialized);
                        }
                    } else {
                        const auto relBundle = normTarget.lexically_relative(normBundle);
                        if (!relBundle.empty() && *relBundle.begin() != ".." && relBundle != ".") {
                            const auto first = relBundle.begin()->string();
                            if (first == "savefiles" || first == "groups") {
                                const auto mirror = paths.data / relBundle;
                                atomicWrite(mirror, serialized);
                            }
                        }
                    }
                }
            }
        } catch (...) {}
        return true;
    }
    catch (const std::exception& error) { ofLogError("storage") << error.what(); return false; }
}
}
