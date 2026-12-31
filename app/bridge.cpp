#include "bridge.h"

#include <chrono>

#include "../core/util.h"

// ---------------------------------------------------------------- Reply

Reply::Reply(std::shared_ptr<Bridge> bridge, std::string id)
    : bridge_(std::move(bridge)), id_(std::move(id)) {}

void Reply::Ok(const nlohmann::json& data) {
    if (!bridge_) return;
    bridge_->Respond(id_, true, data, std::string());
}

void Reply::Fail(const std::string& error) {
    if (!bridge_) return;
    bridge_->Respond(id_, false, nlohmann::json(), error);
}

void Reply::Event(const std::string& event, const nlohmann::json& payload) {
    if (!bridge_) return;
    bridge_->Emit(event, payload);
}

// ---------------------------------------------------------------- Bridge

void Bridge::Register(const std::string& cmd, SyncHandler handler) {
    sync_[cmd] = std::move(handler);
}

void Bridge::RegisterAsync(const std::string& cmd, AsyncHandler handler) {
    async_[cmd] = std::move(handler);
    // 同名同步表里若还留着旧实现会优先命中同步表，这里显式清掉
    sync_.erase(cmd);
}

void Bridge::Post(std::function<void()> task) {
    if (!alive_.load()) return;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        queue_.push_back(std::move(task));
    }
    Transport* transport = transport_.load();
    if (!transport) return;
    auto self = shared_from_this();
    transport->PostToUi([self]() { self->Drain(); });
}

void Bridge::Respond(const std::string& id, bool ok, const nlohmann::json& data,
                     const std::string& error) {
    nlohmann::json reply = {{"id", id}};
    if (ok) {
        reply["ok"] = true;
        reply["data"] = data;
    } else {
        reply["ok"] = false;
        reply["error"] = error;
    }
    const std::string text = reply.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);

    Post([this, text]() {
        if (Transport* transport = transport_.load()) transport->SendJson(text);
    });
}

void Bridge::Emit(const std::string& event, const nlohmann::json& payload) {
    const std::string text =
        nlohmann::json{{"type", "event"}, {"event", event}, {"payload", payload}}
            .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);

    Post([this, text]() {
        if (Transport* transport = transport_.load()) transport->SendJson(text);
    });
}

void Bridge::Drain() {
    std::vector<std::function<void()>> tasks;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        tasks.swap(queue_);
    }
    for (auto& task : tasks) {
        try {
            task();
        } catch (...) {
            // 一个任务的异常不能拖垮整个消息循环
        }
    }
}

bool Bridge::Attach(Transport* transport) {
    if (!transport) return false;
    transport_.store(transport);
    return true;
}

void Bridge::Dispatch(const nlohmann::json& message) {
    Transport* transport = transport_.load();
    if (!transport) return;

    const std::string cmd = message.value("cmd", std::string());
    const std::string id = message.contains("id") && message["id"].is_number()
                               ? std::to_string(message["id"].get<long long>())
                               : message.value("id", std::string());
    const nlohmann::json args =
        message.contains("args") ? message["args"] : nlohmann::json::object();

    auto it = sync_.find(cmd);
    if (it != sync_.end()) {
        nlohmann::json reply = nlohmann::json::object();
        try {
            reply["ok"] = true;
            reply["data"] = it->second(args);
        } catch (const std::exception& error) {
            reply["ok"] = false;
            reply["error"] = std::string("命令执行失败：") + error.what();
        } catch (...) {
            reply["ok"] = false;
            reply["error"] = "命令执行失败（未知错误）";
        }
        reply["id"] = message.contains("id") ? message["id"] : nlohmann::json(id);
        transport->SendJson(reply.dump());
        return;
    }

    auto async = async_.find(cmd);
    if (async != async_.end()) {
        // 并发上限：超了就如实拒绝，不能让线程数随点击次数无限增长
        if (activeWorkers_.load() >= kMaxConcurrentWorkers) {
            nlohmann::json busy = {
                {"id", message.contains("id") ? message["id"] : nlohmann::json(id)},
                {"ok", false},
                {"error", "后台任务过多，请稍候再试"},
            };
            transport->SendJson(busy.dump());
            return;
        }

        auto self = shared_from_this();
        Reply reply(self, id);
        AsyncHandler handler = async->second;
        auto done = std::make_shared<std::atomic<bool>>(false);
        activeWorkers_.fetch_add(1);

        // 先把已经结束的线程移出容器，再追加新线程；join 必须在锁外做 ——
        // 工作线程回调 Reply::Ok 时会去抢 queueMutex_，持锁 join 会直接死锁。
        std::vector<std::thread> finished;
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            for (auto it = workers_.begin(); it != workers_.end();) {
                if (it->done->load()) {
                    finished.push_back(std::move(it->thread));
                    it = workers_.erase(it);
                } else {
                    ++it;
                }
            }
            workers_.push_back(WorkerSlot{
                std::thread([self, handler, args, reply, done]() mutable {
                    try {
                        handler(args, reply);
                    } catch (const std::exception& error) {
                        reply.Fail(std::string("命令执行失败：") + error.what());
                    } catch (...) {
                        reply.Fail("命令执行失败（未知错误）");
                    }
                    done->store(true);
                    self->activeWorkers_.fetch_sub(1);
                }),
                done});
        }
        for (auto& thread : finished) {
            if (thread.joinable()) thread.join();
        }
        return;
    }

    nlohmann::json reply = {
        {"id", message.contains("id") ? message["id"] : nlohmann::json(id)},
        {"ok", false},
        {"error", "该功能尚未接入原生后端（" + cmd + "）"},
    };
    transport->SendJson(reply.dump());
}

void Bridge::Shutdown() {
    // 关窗口时不能再无限期等后台线程：先停止接收新任务，给协作式取消一点收尾时间，
    // 仍未退出的线程（卡在网络 I/O 等）分离后由主进程 ExitProcess 统一结束，
    // 避免任务管理器里长期残留 voxel-<版本>-windows-<架构>.exe。
    alive_ = false;
    struct Slot {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::vector<Slot> workers;
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        for (auto& slot : workers_) workers.push_back(Slot{std::move(slot.thread), slot.done});
        workers_.clear();
        queue_.clear();
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(350);
    for (auto& slot : workers) {
        while (slot.done && !slot.done->load() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
    for (auto& slot : workers) {
        if (!slot.thread.joinable()) continue;
        if (!slot.done || slot.done->load()) slot.thread.join();
        else slot.thread.detach();
    }
}

void Bridge::Detach() {
    Shutdown();
    std::lock_guard<std::mutex> lock(queueMutex_);
    queue_.clear();
    transport_.store(nullptr);
}
