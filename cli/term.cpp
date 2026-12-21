#include "term.h"

#include <cstdio>
#include <cstdlib>
#include <thread>
#include <chrono>

#ifdef _WIN32
#include <conio.h>
#include <io.h>
#include <windows.h>
#else
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace voxel::cli {
namespace {

bool gTty = false;
bool gVt = false;
bool gRaw = false;

#ifdef _WIN32
HANDLE gOut = INVALID_HANDLE_VALUE;
HANDLE gIn = INVALID_HANDLE_VALUE;
DWORD gOldOutMode = 0;
#else
termios gOrig{};
#endif

void WriteRaw(const std::string& text) {
    if (text.empty()) return;
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

}  // namespace

bool Term::Init(bool forcePlain) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    gOut = GetStdHandle(STD_OUTPUT_HANDLE);
    gIn = GetStdHandle(STD_INPUT_HANDLE);
    gTty = _isatty(_fileno(stdout)) != 0 && _isatty(_fileno(stdin)) != 0;

    if (!forcePlain && gOut != INVALID_HANDLE_VALUE) {
        if (GetConsoleMode(gOut, &gOldOutMode)) {
            const DWORD mode = gOldOutMode | ENABLE_PROCESSED_OUTPUT |
                               ENABLE_VIRTUAL_TERMINAL_PROCESSING;
            gVt = SetConsoleMode(gOut, mode) != 0;
        }
    }
    gRaw = gVt;
#else
    gTty = isatty(STDOUT_FILENO) != 0 && isatty(STDIN_FILENO) != 0;
    if (!forcePlain && gTty) {
        if (tcgetattr(STDIN_FILENO, &gOrig) == 0) {
            termios raw = gOrig;
            raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
            raw.c_cc[VMIN] = 1;
            raw.c_cc[VTIME] = 0;
            gRaw = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
        }
    }
    // POSIX 终端没有"VT 开关"这一说，能进 raw 模式就说明 ANSI 可用；
    // 不置这个标志会导致 Linux/macOS 上永远进不了符号图形模式
    gVt = gRaw;
    if (gRaw) std::atexit(&Term::Restore);
#endif
    return gTty && !forcePlain && gVt;
}

void Term::Restore() {
#ifdef _WIN32
    if (gOut != INVALID_HANDLE_VALUE && gVt) {
        SetConsoleMode(gOut, gOldOutMode);
    }
    gVt = false;
    gRaw = false;
#else
    if (gRaw) {
        tcsetattr(STDIN_FILENO, TCSANOW, &gOrig);
        gRaw = false;
    }
#endif
}

bool Term::Tty() { return gTty; }

int Term::Cols() {
#ifdef _WIN32
    if (gOut == INVALID_HANDLE_VALUE) return 80;
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (GetConsoleScreenBufferInfo(gOut, &info)) {
        const int width = info.srWindow.Right - info.srWindow.Left + 1;
        if (width > 0) return width;
    }
    return 80;
#else
    winsize size{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col > 0) return size.ws_col;
    return 80;
#endif
}

int Term::Rows() {
#ifdef _WIN32
    if (gOut == INVALID_HANDLE_VALUE) return 24;
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (GetConsoleScreenBufferInfo(gOut, &info)) {
        const int height = info.srWindow.Bottom - info.srWindow.Top + 1;
        if (height > 0) return height;
    }
    return 24;
#else
    winsize size{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_row > 0) return size.ws_row;
    return 24;
#endif
}

Key Term::ReadKey(int* ch) {
    if (ch) *ch = 0;
#ifdef _WIN32
    const int first = _getch();
    if (first == 0 || first == 0xE0) {
        const int second = _getch();
        switch (second) {
            case 72: return Key::Up;
            case 80: return Key::Down;
            case 75: return Key::Left;
            case 77: return Key::Right;
            case 73: return Key::PageUp;
            case 81: return Key::PageDown;
            case 71: return Key::None;  // Home
            case 79: return Key::None;  // End
            default: return Key::None;
        }
    }
    if (first == 13) return Key::Enter;
    if (first == 27) return Key::Esc;
    if (first == 8) return Key::Backspace;
    if (first == 3) return Key::CtrlC;
    if (ch) *ch = first;
    return Key::Char;
#else
    unsigned char byte = 0;
    const ssize_t got = read(STDIN_FILENO, &byte, 1);
    if (got != 1) return Key::None;

    if (byte == 0x1b) {
        pollfd probe{STDIN_FILENO, POLLIN, 0};
        if (poll(&probe, 1, 30) <= 0) return Key::Esc;
        unsigned char seq[2] = {0, 0};
        if (read(STDIN_FILENO, seq, 1) != 1) return Key::Esc;
        if (seq[0] != '[' && seq[0] != 'O') return Key::Esc;
        if (read(STDIN_FILENO, seq + 1, 1) != 1) return Key::None;
        switch (seq[1]) {
            case 'A': return Key::Up;
            case 'B': return Key::Down;
            case 'C': return Key::Right;
            case 'D': return Key::Left;
            case 'H': return Key::None;
            case 'F': return Key::None;
            case '5': {
                unsigned char tail = 0;
                if (read(STDIN_FILENO, &tail, 1) == 1 && tail == '~') return Key::PageUp;
                return Key::None;
            }
            case '6': {
                unsigned char tail = 0;
                if (read(STDIN_FILENO, &tail, 1) == 1 && tail == '~') return Key::PageDown;
                return Key::None;
            }
            default: return Key::None;
        }
    }
    if (byte == '\r' || byte == '\n') return Key::Enter;
    if (byte == 127 || byte == 8) return Key::Backspace;
    if (byte == 3) return Key::CtrlC;
    if (ch) *ch = byte;
    return Key::Char;
#endif
}

void Term::SuspendRaw() {
#ifdef _WIN32
    // Windows 的按键读取走 _getch，不改变 stdin 的缓冲模式，行输入本来就能用
#else
    if (gRaw) tcsetattr(STDIN_FILENO, TCSANOW, &gOrig);
#endif
}

void Term::ResumeRaw() {
#ifdef _WIN32
#else
    if (gRaw) {
        termios raw = gOrig;
        raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    }
#endif
}

void Term::Write(const std::string& text) { WriteRaw(text); }

void Term::Goto(int row, int col) {
    WriteRaw("\x1b[" + std::to_string(row) + ";" + std::to_string(col) + "H");
}

void Term::ClearLine() { WriteRaw("\x1b[2K"); }

void Term::ClearScreen() { WriteRaw("\x1b[2J\x1b[H"); }

void Term::HideCursor(bool hide) { WriteRaw(hide ? "\x1b[?25l" : "\x1b[?25h"); }

void Term::SleepMs(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

}  // namespace voxel::cli
