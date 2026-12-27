// 平台无关的命令表：界面命令 → core/net/launch。
//
// Windows 与 Linux 的入口只负责窗口/WebView 生命周期和 Host 的实现，
// 命令注册全部复用这里，避免两套壳逐渐长成两个不同的启动器。
#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <mutex>
#include <string>

#include "platform/os.h"

class Bridge;

namespace voxel::app {

class Host {
  public:
    virtual ~Host() = default;

    virtual platform::WindowHandle Window() = 0;
    virtual const char* Platform() const = 0;
    virtual const char* Arch() const = 0;

    virtual void ApplyZoom(int percent) = 0;
    virtual void Minimize() = 0;
    virtual bool ToggleMaximize() = 0;
    virtual void Close() = 0;
    virtual bool ToggleFullscreen() = 0;
    // 启动器窗口显示大小（百分比，锁定宽高比；仅原生展示宿主实现）
    virtual void ApplyLauncherScale(int) {}

    // 无边框窗口没有系统标题栏，拖拽由页面 .titlebar-drag 区域触发。
    virtual void BeginDrag(int button, double xRoot, double yRoot) = 0;

    virtual void OpenUrl(const std::wstring& url) = 0;
    virtual void OpenDirectory(const std::wstring& path) = 0;
};

nlohmann::json BuildAppInfo(const nlohmann::json& settings, Host& host);

class Commands {
  public:
    Commands(std::shared_ptr<Bridge> bridge, Host& host);

    void Register();

    // 关闭启动器时：请求取消所有仍在进行的下载/校验/安装和启动中会话。
    void CancelAll();

    nlohmann::json Settings();

  private:
    nlohmann::json Snapshot();
    void Replace(const nlohmann::json& next);

    std::shared_ptr<Bridge> bridge_;
    Host& host_;
    std::mutex settingsMutex_;
    nlohmann::json settings_;

    // 下载任务取消标志：key = taskId（"verify:<版本>" / "mod:<项目>" / "launch"）
    std::mutex downloadCancelsMutex_;
    std::map<std::string, std::shared_ptr<std::atomic<bool>>> downloadCancels_;
    // 同一个加载器实例的安装不允许并发（多线程同时下载/解压同一目标会互踩 .part 文件）
    std::mutex loaderInstallsMutex_;
    std::set<std::string> loaderInstalls_;
};

}  // namespace voxel::app
