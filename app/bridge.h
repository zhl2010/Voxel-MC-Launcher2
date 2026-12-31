// IPC 桥：页面消息 ⇄ C++ 命令表。与具体 WebView 实现解耦。
//
// 协议（对齐旧 Electron 版 preload + main.js 的 handle() 信封）：
//   页面 → 宿主  { id, cmd, args }
//   宿主 → 页面  { id, ok: true, data }  /  { id, ok: false, error }
//   宿主 → 页面  { type: "event", event, payload }
//
// 线程模型：
//  - 同步命令在 UI 线程执行，用于读配置、开文件对话框。
//  - 异步命令丢进工作线程，结果/事件通过 Transport::PostToUi 回投 UI 线程再发给页面。
//  - Transport 由平台壳实现：Windows 是 WebView2，Linux 是 WebKitGTK。
#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// 页面方向的传输层。所有方法都允许从工作线程调用。
class Transport {
  public:
    virtual ~Transport() = default;

    // 把 JSON 文本发到页面。实现必须切回 UI 线程。
    virtual void SendJson(const std::string& json) = 0;
    // 把一个任务调度到 UI 线程执行。
    virtual void PostToUi(std::function<void()> task) = 0;
};

class Bridge;

class Reply {
  public:
    Reply(std::shared_ptr<Bridge> bridge, std::string id);
    void Ok(const nlohmann::json& data);
    void Fail(const std::string& error);
    void Event(const std::string& event, const nlohmann::json& payload);

  private:
    std::shared_ptr<Bridge> bridge_;
    std::string id_;
};

class Bridge : public std::enable_shared_from_this<Bridge> {
  public:
    using SyncHandler = std::function<nlohmann::json(const nlohmann::json& args)>;
    using AsyncHandler = std::function<void(const nlohmann::json& args, Reply reply)>;

    void Register(const std::string& cmd, SyncHandler handler);
    void RegisterAsync(const std::string& cmd, AsyncHandler handler);

    bool Attach(Transport* transport);
    void Detach();
    void Shutdown();

    void Emit(const std::string& event, const nlohmann::json& payload);
    void Post(std::function<void()> task);

    // 传输层收到一条页面消息后调用（必须已在 UI 线程）。
    void Dispatch(const nlohmann::json& message);

  private:
    friend class Reply;

    void Drain();
    void Respond(const std::string& id, bool ok, const nlohmann::json& data,
                 const std::string& error);

    std::map<std::string, SyncHandler> sync_;
    std::map<std::string, AsyncHandler> async_;

    // worker 线程会通过它投递回复，关闭时 UI 线程会 Detach；用原子指针避免数据竞争。
    std::atomic<Transport*> transport_{nullptr};

    struct WorkerSlot {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };

    // 适当放大并发上限：原生界面会并行预取多份加载器元数据，8 太小会被快速点击打满
    static constexpr int kMaxConcurrentWorkers = 32;

    std::mutex queueMutex_;
    std::vector<std::function<void()>> queue_;
    std::vector<WorkerSlot> workers_;
    std::atomic<int> activeWorkers_{0};
    std::atomic<bool> alive_{true};
};
