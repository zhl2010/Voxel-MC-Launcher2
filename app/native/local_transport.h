// 进程内传输层：把 WebView2 的消息通道换成同一进程里的回调。
//
// Bridge 的所有回复与事件都会先经过 PostToUi 回到界面线程，再交给 SetHandler，
// 顺序与 WebView2 版本完全一致，命令层因此不需要任何改动。
#pragma once

#include <windows.h>

#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

#include "app/bridge.h"

namespace voxel::native {

class LocalTransport final : public Transport {
  public:
    using Handler = std::function<void(const nlohmann::json&)>;

    explicit LocalTransport(HWND wake) : wake_(wake) {}
    ~LocalTransport() override { Detach(); }

    void SetHandler(Handler handler) { handler_ = std::move(handler); }

    void SendJson(const std::string& text) override {
        nlohmann::json message = nlohmann::json::parse(text, nullptr, false);
        if (message.is_discarded() || !message.is_object()) return;
        if (handler_) handler_(message);
    }

    void PostToUi(std::function<void()> task) override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!alive_) return;
            tasks_.push_back(std::move(task));
        }
        if (wake_) PostMessageW(wake_, kWakeMessage, 0, 0);
    }

    void Drain() {
        std::vector<std::function<void()>> tasks;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tasks.swap(tasks_);
        }
        for (auto& task : tasks) {
            try {
                task();
            } catch (...) {
                // 单个任务出错不能拖垮消息循环
            }
        }
    }

    void Detach() {
        std::lock_guard<std::mutex> lock(mutex_);
        alive_ = false;
        tasks_.clear();
        handler_ = nullptr;
    }

    void SetWakeWindow(HWND hwnd) { wake_ = hwnd; }

    static constexpr UINT kWakeMessage = WM_APP + 71;

  private:
    HWND wake_ = nullptr;
    Handler handler_;
    std::mutex mutex_;
    std::vector<std::function<void()>> tasks_;
    bool alive_ = true;
};

}  // namespace voxel::native
