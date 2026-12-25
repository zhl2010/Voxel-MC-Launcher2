// 屏幕绘制：同一套菜单/输入/进度原语，两种呈现方式。
//
//   纯文本模式：逐行输出 + 数字选择，管道重定向也能用。
//   符号图形模式：整屏重绘，用制表符画框、箭头选择、方块进度条。
//
// 所有绘制都过 mutex，因为进度回调与启动事件可能来自工作线程。
#pragma once

#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "i18n.h"
#include "term.h"

namespace voxel::cli {

class Ui {
  public:
    explicit Ui(bool tui) : tui_(tui) {}

    bool Tui() const { return tui_; }

    // 返回选中下标；-1 表示返回/取消
    int Menu(const std::string& title, const std::vector<std::string>& items,
             const std::string& status = std::string(), int initial = 0);

    std::string Prompt(const std::string& label, const std::string& def = std::string());
    // 密码输入：符号图形模式下逐键读取并回显 *；纯文本模式只能按普通输入（终端自己回显）。
    std::string Secret(const std::string& label);
    bool Confirm(const std::string& question);
    void Info(const std::string& title, const std::string& body = std::string());
    void Warn(const std::string& title, const std::string& body = std::string());

    void Progress(const std::string& label, int percent, const std::string& detail);
    void ProgressDone();

    void Pager(const std::string& title, const std::vector<std::string>& lines);
    void WriteLine(const std::string& text);
    void Clear();
    void Banner();

    std::mutex& Mutex() { return mutex_; }

    // 阻塞调用期间显示动画；纯文本模式下只打印一行标签。
    template <typename F>
    auto Busy(const std::string& label, F&& fn) -> std::invoke_result_t<F> {
        using R = std::invoke_result_t<F>;
        if (!tui_) {
            WriteLine(label);
            return fn();
        }

        std::atomic<bool> done{false};
        std::thread anim([&]() {
            const char* frames[] = {"|", "/", "-", "\\"};
            int tick = 0;
            while (!done.load()) {
                DrawBusy(label, frames[tick++ % 4]);
                Term::SleepMs(120);
            }
        });

        std::optional<R> result;
        try {
            if constexpr (std::is_void_v<R>) {
                fn();
            } else {
                result.emplace(fn());
            }
        } catch (...) {
            done.store(true);
            anim.join();
            BusyDone();
            throw;
        }
        done.store(true);
        anim.join();
        BusyDone();
        if constexpr (!std::is_void_v<R>) return std::move(*result);
    }

  private:
    void DrawBusy(const std::string& label, const char* frame);
    void BusyDone();
    void Draw(const std::vector<std::string>& lines);

    bool tui_ = false;
    std::mutex mutex_;
    int busyRow_ = 0;
    int progressRow_ = 0;
    int lastPercent_ = -100;
    std::string lastLabel_;
};

}  // namespace voxel::cli
