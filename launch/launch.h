// 启动核心：解析版本 → 补齐文件 → 构建 JVM/游戏参数 → 拉起 java → 转发输出与状态。
//
// 参数拼装规则对齐旧 Electron 版 minecraft-launcher.js：
//  1. 版本 JSON 的 arguments.jvm / arguments.game 先按 rules 过滤再替换占位符，
//     含未解析 ${...} 的条目整条丢弃（否则会变成 --quickPlayPath 这种空值）。
//  2. 类路径只由启动器生成：清单里遗留的 -cp / -Djava.class.path 一律剥离。
//  3. 老版本没有 -Djava.library.path，缺了就注入，否则 LWJGL 报 UnsatisfiedLinkError。
//
// 一个 Launcher 里可以同时跑多个会话：每次启动新建一个 Session，
// 各自持有进程句柄、取消标记和日志线程，所以能同时开几个游戏。
#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "core/auth.h"
#include "platform/os.h"

namespace voxel {

class Launcher {
  public:
    using EmitFn = std::function<void(const std::string& event, const nlohmann::json& payload)>;

    struct Session {
        int id = 0;
        std::string status = "launching";  // launching / running / cancelling
        std::string version;
        std::string loader;
        std::string name;
        int64_t startedAt = 0;
        uint32_t pid = 0;
        std::atomic<bool> cancel{false};
        platform::ProcessHandle process = platform::kInvalidProcess;
        std::thread worker;
        // 启动器退出后还要不要往界面推事件：关闭窗口时置 false，
        // 这样残留的读日志线程不会往已经销毁的 WebView 投消息
        std::shared_ptr<std::atomic<bool>> emitAlive;
    };

    static Launcher& Instance();

    // 立即返回，真正的启动在后台线程里跑；返回值里带 sessionId
    nlohmann::json Start(const nlohmann::json& settings, const Account& account,
                         const std::wstring& gameDir, EmitFn emit);

    void Cancel();  // 取消所有还在启动中的会话
    // 结束指定会话：启动中的中止流程；已经跑起来的直接关掉游戏进程
    bool CancelSession(int sessionId);
    nlohmann::json State();
    void Shutdown();

    bool Busy();  // 是否还有会话处于启动中

  private:
    Launcher() = default;

    void Run(std::shared_ptr<Session> session, nlohmann::json settings, Account account,
             std::wstring gameDir, EmitFn emit);
    void RunImpl(const std::shared_ptr<Session>& session, nlohmann::json settings, Account account,
                 std::wstring gameDir, EmitFn emit);
    void SetRunning(const std::shared_ptr<Session>& session, uint32_t pid);
    void FinishSession(const std::shared_ptr<Session>& session);
    void EmitGame(const EmitFn& emit, const std::string& type, const nlohmann::json& data);
    void EmitState(const EmitFn& emit);
    nlohmann::json SnapshotLocked();

    std::mutex mutex_;
    std::map<int, std::shared_ptr<Session>> sessions_;
    int nextId_ = 1;
    nlohmann::json accountJson_ = nullptr;
};

}  // namespace voxel