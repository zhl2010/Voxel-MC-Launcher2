// 终端控制：ANSI 转义 + 跨平台原始按键读取。
//
// Windows 走 Win32 控制台 API（打开 ENABLE_VIRTUAL_TERMINAL_PROCESSING 后
// 直接输出 ANSI 序列），按键用 _getch 读；POSIX 走 termios 原始模式。
// 不引第三方 TUI 库，保证零依赖可交叉编译。
#pragma once

#include <string>

namespace voxel::cli {

enum class Key {
    None,
    Up,
    Down,
    Left,
    Right,
    PageUp,
    PageDown,
    Enter,
    Esc,
    Backspace,
    CtrlC,
    Char
};

struct Term {
    // forcePlain=true 时不打开 VT / 原始模式。返回是否可以进入符号图形模式。
    static bool Init(bool forcePlain);
    static void Restore();

    // 输入输出都是终端（管道重定向时为 false）
    static bool Tty();

    static int Cols();
    static int Rows();

    // 阻塞读一个键；ch 在 Key::Char 时写入字符
    static Key ReadKey(int* ch = nullptr);

    // 读取一行时临时恢复行缓冲（TUI 模式下需要让用户看见自己输入的内容）
    static void SuspendRaw();
    static void ResumeRaw();

    static void Write(const std::string& text);
    static void Goto(int row, int col);  // 1 基
    static void ClearLine();
    static void ClearScreen();
    static void HideCursor(bool hide);
    static void SleepMs(int ms);
};

}  // namespace voxel::cli
