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

// 诊断日志：统一写到 %TEMP%\voxel-native.log，带时间戳与线程号。
// 诊断模式（--debug / VOXEL_DEBUG=1）下还会镜像到控制台（stdout）和调试器输出（OutputDebugString），
// 用 DebugView / VS 输出窗口能直接看到。
inline bool& DebugLogEnabled() {
    static bool enabled = false;
    return enabled;
}
inline void DebugLogSetEnabled(bool enabled) { DebugLogEnabled() = enabled; }
inline bool DebugLogIsEnabled() { return DebugLogEnabled(); }

inline void DebugLog(const char* format, ...) {
    char body[4096]{};
    va_list args;
    va_start(args, format);
    vsnprintf(body, sizeof(body), format, args);
    va_end(args);

    SYSTEMTIME now{};
    GetLocalTime(&now);
    char line[4300]{};
    snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u [%lu] %s", now.wHour, now.wMinute, now.wSecond,
             now.wMilliseconds, static_cast<unsigned long>(GetCurrentThreadId()), body);

    char path[MAX_PATH]{};
    const DWORD tempLen = GetTempPathA(MAX_PATH, path);
    if (tempLen > 0) {
        if (tempLen + 20 < MAX_PATH) {
            strcat_s(path, "voxel-native.log");
        } else {
            path[0] = '\0';
        }
    }
    if (path[0] != '\0') {
        FILE* file = nullptr;
        if (fopen_s(&file, path, "a") == 0 && file) {
            fputs(line, file);
            fputc('\n', file);
            fclose(file);
        }
    }
    if (DebugLogEnabled()) {
        std::fprintf(stdout, "%s\n", line);
        std::fflush(stdout);
        int wideLen = MultiByteToWideChar(CP_UTF8, 0, line, -1, nullptr, 0);
        if (wideLen > 0) {
            std::wstring wide(static_cast<size_t>(wideLen), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, line, -1, wide.data(), wideLen);
            OutputDebugStringW(wide.c_str());
            OutputDebugStringW(L"\n");
        }
    }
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
    if (loader == "liteloader") return "LiteLoader";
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
