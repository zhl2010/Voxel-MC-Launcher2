#include "dirs.h"

#include "fs.h"
#include "util.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cwctype>
#include <mutex>
#include <set>

#ifdef _WIN32
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#else
#include <unistd.h>
#endif

namespace voxel {
namespace {

std::wstring Lower(const std::wstring& text) {
    std::wstring out = text;
    for (auto& ch : out) ch = static_cast<wchar_t>(std::towlower(ch));
    return out;
}

int ParseMajorVersion(const std::wstring& raw) {
    if (raw.empty()) return 0;
    // "1.8.0_511" → 8；"17.0.12" → 17；"26.0.2.1" → 26
    std::wstring text = raw;
    int first = -1;
    int second = -1;
    size_t pos = 0;
    auto nextNumber = [&](int& target) -> bool {
        while (pos < text.size() && !iswdigit(text[pos])) ++pos;
        if (pos >= text.size()) return false;
        std::wstring digits;
        while (pos < text.size() && iswdigit(text[pos])) digits.push_back(text[pos++]);
        target = static_cast<int>(std::wcstol(digits.c_str(), nullptr, 10));
        return true;
    };
    if (!nextNumber(first)) return 0;
    if (first == 1 && nextNumber(second)) return second;
    return first;
}

// 从 <home>/release 读版本号；某些 JRE 没有 release 文件，只能当未知版本。
std::wstring ReadReleaseVersion(const std::wstring& home) {
    const std::string text = fs::ReadText(fs::Join(home, L"release"));
    if (text.empty()) return std::wstring();
    const std::string key = "JAVA_VERSION=";
    size_t pos = text.find(key);
    if (pos == std::string::npos) return std::wstring();
    pos += key.size();
    std::string value;
    if (pos < text.size() && text[pos] == '"') {
        ++pos;
        while (pos < text.size() && text[pos] != '"') value.push_back(text[pos++]);
    } else {
        while (pos < text.size() && text[pos] != '\r' && text[pos] != '\n') value.push_back(text[pos++]);
    }
    return Utf8ToWide(value);
}

void AddJavaHome(std::vector<JavaInfo>& out, std::set<std::wstring>& seen, const std::wstring& home) {
    if (home.empty()) return;
    const std::wstring normalized = Lower(home);
    if (seen.count(normalized)) return;

    JavaInfo info;
    info.home = home;
#ifdef _WIN32
    const std::wstring javaw = fs::Join(fs::Join(home, L"bin"), L"javaw.exe");
    const std::wstring java = fs::Join(fs::Join(home, L"bin"), L"java.exe");
    // 优先 java.exe：CREATE_NO_WINDOW 会隐藏控制台窗口，但 stdout/stderr 仍能被管道捕获，
    // 游戏崩溃时才能在日志里看到真实错误。
    if (fs::Exists(java)) info.path = java;
    else if (fs::Exists(javaw)) info.path = javaw;
    else return;
#else
    const std::wstring java = fs::Join(fs::Join(home, L"bin"), L"java");
    if (!fs::Exists(java)) return;
    info.path = java;
#endif

    info.version = ReadReleaseVersion(home);
    info.major = ParseMajorVersion(info.version);
    seen.insert(normalized);
    out.push_back(info);
}

#ifdef _WIN32

void ScanRegistry(std::vector<JavaInfo>& out, std::set<std::wstring>& seen, HKEY root,
                  const std::wstring& subKey) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subKey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) return;

    wchar_t buffer[512]{};
    for (DWORD index = 0;; ++index) {
        DWORD nameSize = 512;
        const LONG rc = RegEnumKeyExW(key, index, buffer, &nameSize, nullptr, nullptr, nullptr, nullptr);
        if (rc != ERROR_SUCCESS) break;

        HKEY child = nullptr;
        if (RegOpenKeyExW(key, buffer, 0, KEY_READ, &child) == ERROR_SUCCESS) {
            wchar_t home[MAX_PATH * 2]{};
            DWORD size = sizeof(home);
            DWORD type = 0;
            if (RegQueryValueExW(child, L"JavaHome", nullptr, &type,
                                 reinterpret_cast<LPBYTE>(home), &size) == ERROR_SUCCESS &&
                type == REG_SZ) {
                AddJavaHome(out, seen, home);
            }
            RegCloseKey(child);
        }
    }
    RegCloseKey(key);
}

void ScanCommonDirs(std::vector<JavaInfo>& out, std::set<std::wstring>& seen) {
    const wchar_t* roots[] = {
        L"C:\\Program Files\\Java",
        L"C:\\Program Files\\Eclipse Adoptium",
        L"C:\\Program Files\\AdoptOpenJDK",
        L"C:\\Program Files\\Microsoft",
        L"C:\\Program Files\\Zulu",
        L"C:\\Program Files\\Amazon Corretto",
        L"C:\\Program Files\\BellSoft",
        L"C:\\Program Files (x86)\\Java",
    };
    for (const wchar_t* root : roots) {
        for (const std::wstring& child : fs::ListDirs(root)) {
            const std::wstring home = fs::Join(root, child);
            if (fs::Exists(fs::Join(fs::Join(home, L"bin"), L"javaw.exe"))) {
                AddJavaHome(out, seen, home);
                continue;
            }
            for (const std::wstring& grand : fs::ListDirs(home)) {
                AddJavaHome(out, seen, fs::Join(home, grand));
            }
        }
    }
}

#else

std::wstring HomeDir() {
    if (const char* home = std::getenv("HOME"); home && *home) return Utf8ToWide(home);
    return std::wstring();
}

void ScanCommonDirs(std::vector<JavaInfo>& out, std::set<std::wstring>& seen) {
    const wchar_t* roots[] = {
        L"/usr/lib/jvm", L"/usr/java", L"/opt/java", L"/opt/jdk",
        L"/Library/Java/JavaVirtualMachines",
    };
    const std::wstring home = HomeDir();
    const std::wstring userRoots[] = {
        fs::Join(fs::Join(home, L".jdks"), L""),
        fs::Join(fs::Join(fs::Join(home, L".sdkman"), L"candidates"), L"java"),
        fs::Join(fs::Join(home, L".gradle"), L"jdks"),
    };

    for (const wchar_t* root : roots) {
        for (const std::wstring& child : fs::ListDirs(root)) {
            AddJavaHome(out, seen, fs::Join(root, child));
        }
    }
    for (const std::wstring& root : userRoots) {
        if (root.empty()) continue;
        for (const std::wstring& child : fs::ListDirs(root)) {
            AddJavaHome(out, seen, fs::Join(root, child));
        }
    }
}

#endif

// 游戏目录自带的 runtime：runtime/<组件>/<平台>/<版本>
void ScanGameRuntime(std::vector<JavaInfo>& out, std::set<std::wstring>& seen,
                     const std::wstring& gameDir) {
    const std::wstring root = fs::Join(gameDir, L"runtime");
    for (const std::wstring& component : fs::ListDirs(root)) {
        const std::wstring comp = fs::Join(root, component);
        for (const std::wstring& platform : fs::ListDirs(comp)) {
            const std::wstring plat = fs::Join(comp, platform);
            for (const std::wstring& version : fs::ListDirs(plat)) {
                const std::wstring home = fs::Join(plat, version);
#ifdef _WIN32
                if (fs::Exists(fs::Join(fs::Join(home, L"bin"), L"javaw.exe"))) {
                    AddJavaHome(out, seen, home);
                }
#else
                if (fs::Exists(fs::Join(fs::Join(home, L"bin"), L"java"))) {
                    AddJavaHome(out, seen, home);
                }
#endif
                // 多一层 <name> 目录的布局（java-runtime-gamma/gamma/...）
                for (const std::wstring& inner : fs::ListDirs(home)) {
                    AddJavaHome(out, seen, fs::Join(home, inner));
                }
            }
        }
    }
}

detail::FilePickerHook g_picker = nullptr;

}  // namespace

namespace detail {
void SetFilePickerHook(FilePickerHook hook) { g_picker = hook; }
}  // namespace detail

int SystemMemoryMb() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status)) return 8192;
    return static_cast<int>(status.ullTotalPhys / (1024 * 1024));
#else
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long pageSize = sysconf(_SC_PAGE_SIZE);
    if (pages <= 0 || pageSize <= 0) return 8192;
    return static_cast<int>((static_cast<long long>(pages) * pageSize) / (1024 * 1024));
#endif
}

std::vector<JavaInfo> DetectJavaUncached(const std::wstring& gameDir) {
    std::vector<JavaInfo> found;
    std::set<std::wstring> seen;

#ifdef _WIN32
    wchar_t buffer[MAX_PATH * 2]{};
    if (GetEnvironmentVariableW(L"JAVA_HOME", buffer, MAX_PATH * 2) > 0) {
        AddJavaHome(found, seen, buffer);
    }
#else
    if (const char* javaHome = std::getenv("JAVA_HOME"); javaHome && *javaHome) {
        AddJavaHome(found, seen, Utf8ToWide(javaHome));
    }
#endif

    ScanGameRuntime(found, seen, gameDir);

#ifdef _WIN32
    ScanRegistry(found, seen, HKEY_LOCAL_MACHINE, L"SOFTWARE\\JavaSoft\\JDK");
    ScanRegistry(found, seen, HKEY_LOCAL_MACHINE, L"SOFTWARE\\JavaSoft\\JRE");
    ScanRegistry(found, seen, HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\JavaSoft\\JDK");
    ScanRegistry(found, seen, HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\JavaSoft\\JRE");
#endif

    ScanCommonDirs(found, seen);

#ifdef _WIN32
    // PATH 里的 java.exe（Oracle 的 javapath 是个转发器，指向真实 JRE，同样可用）
    if (const wchar_t* pathEnv = _wgetenv(L"PATH")) {
        std::wstring paths = pathEnv;
        size_t start = 0;
        while (start <= paths.size()) {
            const size_t end = paths.find(L';', start);
            const std::wstring part =
                paths.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
            if (!part.empty()) {
                const std::wstring javaw = fs::Join(part, L"javaw.exe");
                if (fs::Exists(javaw)) {
                    const std::wstring home = fs::ParentDir(part);
                    if (Lower(fs::BaseName(home)) == L"javapath") {
                        if (!seen.count(Lower(part))) {
                            JavaInfo info;
                            info.home = home;
                            info.path = javaw;
                            info.version = L"(PATH 转发)";
                            info.major = 0;
                            seen.insert(Lower(part));
                            found.push_back(info);
                        }
                    } else {
                        AddJavaHome(found, seen, home);
                    }
                }
            }
            if (end == std::wstring::npos) break;
            start = end + 1;
        }
    }
#else
    if (const char* pathEnv = std::getenv("PATH")) {
        std::wstring paths = Utf8ToWide(pathEnv);
        size_t start = 0;
        while (start <= paths.size()) {
            const size_t end = paths.find(L':', start);
            const std::wstring part =
                paths.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
            if (!part.empty()) {
                const std::wstring java = fs::Join(part, L"java");
                if (fs::Exists(java)) {
                    // /usr/bin/java 通常是 alternatives 符号链接，解析到真实 JDK
                    std::error_code ec;
                    const auto canonical = std::filesystem::canonical(fs::ToPath(java), ec);
                    const std::wstring real = ec ? java : fs::FromPath(canonical);
                    AddJavaHome(found, seen, fs::ParentDir(fs::ParentDir(real)));
                }
            }
            if (end == std::wstring::npos) break;
            start = end + 1;
        }
    }
#endif

    std::sort(found.begin(), found.end(), [](const JavaInfo& a, const JavaInfo& b) {
        if (a.major != b.major) return a.major < b.major;
        return Lower(a.home) < Lower(b.home);
    });
    return found;
}

// Java 探测要扫描注册表、多个安装目录与 PATH；应用启动信息(UI 线程)和真正启动游戏(worker)
// 会在短时间内各调用一次。缓存 30 秒避免重复全盘扫描，手动指定 Java 路径的流程完全绕过缓存。
std::vector<JavaInfo> DetectJava(const std::wstring& gameDir) {
    static std::mutex cacheMutex;
    static std::wstring cachedDir;
    static std::chrono::steady_clock::time_point cachedAt{};
    static std::vector<JavaInfo> cached;
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        if (cachedDir == gameDir && !cached.empty() &&
            now - cachedAt < std::chrono::seconds(30)) {
            return cached;
        }
    }
    std::vector<JavaInfo> found = DetectJavaUncached(gameDir);
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        cachedDir = gameDir;
        cachedAt = now;
        cached = found;
    }
    return found;
}

JavaInfo SelectJava(const nlohmann::json& settings, const std::wstring& gameDir, int requiredMajor,
                    std::wstring* error) {
    const bool manual = settings.value("javaMode", std::string("auto")) == "manual";
    const std::string configured = settings.value("javaPath", std::string());

    if (manual && !configured.empty()) {
        const std::wstring path = Utf8ToWide(configured);
        if (fs::Exists(path)) {
            JavaInfo info;
            info.path = path;
            info.home = fs::ParentDir(fs::ParentDir(path));
            info.version = ReadReleaseVersion(info.home);
            info.major = ParseMajorVersion(info.version);
            if (requiredMajor > 0 && info.major > 0 && info.major < requiredMajor) {
                if (error) {
                    *error = L"指定的 Java " + info.version + L" 版本过低，该版本需要 Java " +
                             std::to_wstring(requiredMajor) + L" 或更高";
                }
                return JavaInfo{};
            }
            return info;
        }
        if (error) *error = L"指定的 Java 路径不存在：" + path;
        return JavaInfo{};
    }

    const std::vector<JavaInfo> candidates = DetectJava(gameDir);
    const JavaInfo* best = nullptr;
    const JavaInfo* unknown = nullptr;
    for (const auto& candidate : candidates) {
        if (candidate.major == 0) {
            if (!unknown) unknown = &candidate;
            continue;
        }
        if (requiredMajor > 0 && candidate.major < requiredMajor) continue;
        // 优先"够用的最低版本"
        if (!best || candidate.major < best->major) best = &candidate;
    }
    if (!best) best = unknown;
    if (!best) {
        if (error) {
#ifdef _WIN32
            const wchar_t* name = L"java(w).exe";
#else
            const wchar_t* name = L"bin/java";
#endif
            const std::wstring target(name);
            *error = requiredMajor > 0
                         ? std::wstring(L"未找到 Java ") + std::to_wstring(requiredMajor) +
                               L" 或更高版本，请在设置中手动指定 " + target
                         : std::wstring(L"未找到可用的 Java，请在设置中手动指定 ") + target;
        }
        return JavaInfo{};
    }
    return *best;
}

// ---------------------------------------------------------------- 文件对话框

#ifdef _WIN32

std::wstring PickFolder(HWND owner, const std::wstring& initial) {
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) {
        return std::wstring();
    }

    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);

    if (!initial.empty() && fs::IsDirectory(initial)) {
        Microsoft::WRL::ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr,
                                                  IID_PPV_ARGS(&folder)))) {
            dialog->SetFolder(folder.Get());
        }
    }

    if (dialog->Show(owner) != S_OK) return std::wstring();

    Microsoft::WRL::ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) return std::wstring();
    LPWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path) return std::wstring();
    std::wstring result = path;
    CoTaskMemFree(path);
    return result;
}

namespace {
std::wstring PickFile(HWND owner, const wchar_t* title, const wchar_t* filter,
                      const std::wstring& initialDir) {
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) {
        return std::wstring();
    }

    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
    dialog->SetTitle(title);

    const COMDLG_FILTERSPEC spec{title, filter};
    dialog->SetFileTypes(1, &spec);

    if (!initialDir.empty() && fs::IsDirectory(initialDir)) {
        Microsoft::WRL::ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHCreateItemFromParsingName(initialDir.c_str(), nullptr,
                                                  IID_PPV_ARGS(&folder)))) {
            dialog->SetFolder(folder.Get());
        }
    }

    if (dialog->Show(owner) != S_OK) return std::wstring();

    Microsoft::WRL::ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(&item))) return std::wstring();
    LPWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path) return std::wstring();
    std::wstring result = path;
    CoTaskMemFree(path);
    return result;
}
}  // namespace

std::wstring PickJavaFile(HWND owner) {
    return PickFile(owner, L"选择 Java 可执行文件", L"Java 可执行文件 (*.exe)\0*.exe\0",
                    L"C:\\Program Files\\Java");
}

std::wstring PickPngFile(HWND owner) {
    return PickFile(owner, L"选择皮肤图片", L"PNG 图片 (*.png)\0*.png\0", std::wstring());
}

std::wstring PickIconFile(HWND owner) {
    return PickFile(owner, L"选择版本图标（PNG）", L"PNG 图片 (*.png)\0*.png\0", std::wstring());
}

std::wstring PickZipFile(HWND owner) {
    return PickFile(owner, L"选择整合包",
                    L"整合包 (*.zip;*.mrpack)\0*.zip;*.mrpack\0所有文件 (*.*)\0*.*\0",
                    std::wstring());
}

#else  // POSIX：对话框实现由 GTK 壳注册（voxel-core 不依赖 GTK）

std::wstring PickFolder(platform::WindowHandle owner, const std::wstring& initial) {
    return g_picker ? g_picker(owner, initial, 0) : std::wstring();
}

std::wstring PickJavaFile(platform::WindowHandle owner) {
    return g_picker ? g_picker(owner, std::wstring(), 1) : std::wstring();
}

std::wstring PickPngFile(platform::WindowHandle owner) {
    return g_picker ? g_picker(owner, std::wstring(), 2) : std::wstring();
}

std::wstring PickIconFile(platform::WindowHandle owner) {
    return g_picker ? g_picker(owner, std::wstring(), 2) : std::wstring();
}

std::wstring PickZipFile(platform::WindowHandle owner) {
    return g_picker ? g_picker(owner, std::wstring(), 3) : std::wstring();
}

#endif

}  // namespace voxel
