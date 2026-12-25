// JSON 读取与显示小工具：后端字段缺失/为 null 是常态，
// 统一在这里兜底，避免 nlohmann 的 type_error 打断绘制。
#pragma once

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <string>

#include "nlohmann/json.hpp"

namespace voxel::native {

// 原生界面没有控制台，临时诊断统一写到 %TEMP%\voxel-native.log
inline void DebugLog(const char* format, ...) {
    char path[MAX_PATH]{};
    GetTempPathA(MAX_PATH, path);
    strcat_s(path, "voxel-native.log");
    FILE* file = nullptr;
    if (fopen_s(&file, path, "a") != 0 || !file) return;
    va_list args;
    va_start(args, format);
    vfprintf(file, format, args);
    va_end(args);
    fputc('\n', file);
    fclose(file);
}

inline std::string JStr(const nlohmann::json& j, const char* key,
                        const std::string& fallback = std::string()) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    if (it->is_string()) return it->get<std::string>();
    if (it->is_number_integer()) return std::to_string(it->get<long long>());
    if (it->is_number_float()) {
        char buffer[64]{};
        sprintf_s(buffer, "%.0f", it->get<double>());
        return buffer;
    }
    return fallback;
}

inline bool JBool(const nlohmann::json& j, const char* key, bool fallback = false) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || !it->is_boolean()) return fallback;
    return it->get<bool>();
}

inline long long JInt(const nlohmann::json& j, const char* key, long long fallback = 0) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    if (it->is_number_integer()) return it->get<long long>();
    if (it->is_number_float()) return static_cast<long long>(it->get<double>());
    if (it->is_string()) {
        try {
            return std::stoll(it->get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

inline double JNum(const nlohmann::json& j, const char* key, double fallback = 0) {
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    if (it->is_number()) return it->get<double>();
    if (it->is_string()) {
        try {
            return std::stod(it->get<std::string>());
        } catch (...) {
            return fallback;
        }
    }
    return fallback;
}

inline nlohmann::json JObj(const nlohmann::json& j, const char* key) {
    if (!j.is_object()) return nlohmann::json::object();
    auto it = j.find(key);
    if (it == j.end() || !it->is_object()) return nlohmann::json::object();
    return *it;
}

inline nlohmann::json JArr(const nlohmann::json& j, const char* key) {
    if (!j.is_object()) return nlohmann::json::array();
    auto it = j.find(key);
    if (it == j.end() || !it->is_array()) return nlohmann::json::array();
    return *it;
}

inline std::string LoaderLabel(const std::string& loader) {
    if (loader == "fabric") return "Fabric";
    if (loader == "forge") return "Forge";
    if (loader == "neoforge") return "NeoForge";
    if (loader == "quilt") return "Quilt";
    return "原版";
}

inline std::string VersionTypeLabel(const std::string& type) {
    if (type == "snapshot") return "快照";
    if (type == "old_beta") return "旧 Beta";
    if (type == "old_alpha") return "旧 Alpha";
    return "正式版";
}

inline std::string NowClock() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char buffer[16]{};
    strftime(buffer, sizeof(buffer), "%H:%M:%S", &local);
    return buffer;
}

inline std::string PercentText(double percent) {
    char buffer[32]{};
    sprintf_s(buffer, "%.0f%%", percent);
    return buffer;
}

}  // namespace voxel::native
