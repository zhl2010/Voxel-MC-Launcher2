#include "ui.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iostream>

namespace voxel::cli {
namespace {

// 解码一个 UTF-8 码点，返回消耗的字节数（非法字节按 1 处理）
size_t DecodeUtf8(const std::string& text, size_t index, unsigned& code) {
    const unsigned char first = static_cast<unsigned char>(text[index]);
    if (first < 0x80) {
        code = first;
        return 1;
    }
    size_t length = 0;
    if ((first & 0xE0) == 0xC0) {
        code = first & 0x1F;
        length = 2;
    } else if ((first & 0xF0) == 0xE0) {
        code = first & 0x0F;
        length = 3;
    } else if ((first & 0xF8) == 0xF0) {
        code = first & 0x07;
        length = 4;
    } else {
        code = first;
        return 1;
    }
    if (index + length > text.size()) return 1;
    for (size_t i = 1; i < length; ++i) {
        const unsigned char next = static_cast<unsigned char>(text[index + i]);
        if ((next & 0xC0) != 0x80) return 1;
        code = (code << 6) | (next & 0x3F);
    }
    return length;
}

bool WideCode(unsigned code) {
    // CJK、假名、韩文、全角标点按两格宽计算，否则画框会错位
    return (code >= 0x1100 && code <= 0x115F) || (code >= 0x2E80 && code <= 0xA4CF) ||
           (code >= 0xAC00 && code <= 0xD7A3) || (code >= 0xF900 && code <= 0xFAFF) ||
           (code >= 0xFE30 && code <= 0xFE4F) || (code >= 0xFF00 && code <= 0xFF60) ||
           (code >= 0xFFE0 && code <= 0xFFE6) || (code >= 0x20000 && code <= 0x3FFFD) ||
           (code >= 0x1F300 && code <= 0x1FAFF);
}

int DisplayWidth(const std::string& text) {
    int width = 0;
    size_t index = 0;
    while (index < text.size()) {
        unsigned code = 0;
        const size_t used = DecodeUtf8(text, index, code);
        width += WideCode(code) ? 2 : 1;
        index += used;
    }
    return width;
}

std::string Repeat(const std::string& unit, int count) {
    std::string out;
    for (int i = 0; i < count; ++i) out += unit;
    return out;
}

std::string PadRight(const std::string& text, int width) {
    const int current = DisplayWidth(text);
    if (current >= width) return text;
    return text + std::string(static_cast<size_t>(width - current), ' ');
}

std::string Truncate(const std::string& text, int width) {
    if (width <= 0) return std::string();
    if (DisplayWidth(text) <= width) return text;
    std::string out;
    int used = 0;
    size_t index = 0;
    while (index < text.size()) {
        unsigned code = 0;
        const size_t step = DecodeUtf8(text, index, code);
        const int cell = WideCode(code) ? 2 : 1;
        if (used + cell > width - 1) break;
        out.append(text, index, step);
        used += cell;
        index += step;
    }
    out += "…";
    return out;
}

std::vector<std::string> Wrap(const std::string& text, int width) {
    std::vector<std::string> lines;
    if (width < 8) width = 8;
    std::string current;
    int used = 0;
    size_t index = 0;
    while (index < text.size()) {
        if (text[index] == '\n') {
            lines.push_back(current);
            current.clear();
            used = 0;
            ++index;
            continue;
        }
        unsigned code = 0;
        const size_t step = DecodeUtf8(text, index, code);
        const int cell = WideCode(code) ? 2 : 1;
        if (used + cell > width && !current.empty()) {
            lines.push_back(current);
            current.clear();
            used = 0;
        }
        current.append(text, index, step);
        used += cell;
        index += step;
    }
    lines.push_back(current);
    return lines;
}

std::string Border(const char* left, const char* mid, const char* right, int inner) {
    return std::string(left) + Repeat(mid, inner) + right;
}

std::string Row(const std::string& text, int inner) {
    return "│" + PadRight(" " + Truncate(text, inner - 1), inner) + "│";
}

std::string Trim(std::string text) {
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) {
        text.pop_back();
    }
    size_t start = 0;
    while (start < text.size() && text[start] == ' ') ++start;
    return text.substr(start);
}

int ClampInt(int value, int low, int high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

}  // namespace

// 整屏重绘但不清屏：光标回左上角，逐行「清行 + 覆写」。
// 原来每帧都发 \x1b[2J（清屏），方向键连按时会看到整屏一黑一亮，
// 这就是频闪的来源；改成覆写后只有变化的行内容在动，画面连续。
void Ui::Draw(const std::vector<std::string>& lines) {
    std::string out = "\x1b[H";
    for (size_t i = 0; i < lines.size(); ++i) {
        out += "\x1b[2K";  // 只清这一行
        out += lines[i];
        out += "\r\n";
    }
    out += "\x1b[2K\x1b[J";  // 收尾：清掉新帧以下的残留
    Term::Write(out);
}

void Ui::Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (tui_) {
        Term::ClearScreen();
    }
    progressRow_ = 0;
    busyRow_ = 0;
}

void Ui::Banner() {
    if (!tui_) {
        WriteLine(std::string(Tr(Str::AppTitle)) + " · " + Tr(Str::AppTagline));
        return;
    }
    // 纯 ASCII：方块 logo + VOXEL 字标。终端字体不保证有制表符以外的图形字符，
    // 所以这里一个非 ASCII 字符都不用，复制到日志里也不会乱码。
    const char* art[] = {
        "   +---------------------+",
        "  /                     /|",
        " +---------------------+ |",
        " |  ##  ##  ##  ##  ## | |",
        " |  ##  ##  ##  ##  ## | +",
        " |                     |/",
        " +---------------------+",
        "",
        "   __     __  ___  __  __ _____ _",
        "   \\ \\   / / / _ \\|  \\/  | ____| |",
        "    \\ \\ / / | | | | |\\/| |  _| | |",
        "     \\ V /  | |_| | |  | | |___| |___",
        "      \\_/    \\___/|_|  |_|_____|_____|",
    };
    std::string out = "\x1b[2J\x1b[H";
    for (const char* line : art) out += std::string(line) + "\r\n";
    out += std::string("  ") + Tr(Str::AppTitle);
    out += std::string(" · ") + Tr(Str::AppTagline) + "\r\n";
    Term::Write(out);
}

void Ui::WriteLine(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    Term::Write(text + "\n");
}

int Ui::Menu(const std::string& title, const std::vector<std::string>& items,
             const std::string& status, int initial) {
    if (items.empty()) {
        Info(title, Tr(Str::NoSelection));
        return -1;
    }

    if (!tui_) {
        std::string out = "\n=== " + title + " ===\n";
        if (!status.empty()) out += status + "\n";
        for (size_t i = 0; i < items.size(); ++i) {
            out += "  " + std::to_string(i + 1) + ") " + items[i] + "\n";
        }
        out += std::string("  0) ") + Tr(Str::MenuBack) + "\n";
        Term::Write(out);
        for (;;) {
            Term::Write(std::string(Tr(Str::SelectPrompt)) + " [" +
                        std::to_string(std::min<int>(initial, static_cast<int>(items.size()) - 1) + 1) +
                        "]: ");
            std::string line;
            if (!std::getline(std::cin, line)) return -1;
            line = Trim(line);
            if (line.empty()) return ClampInt(initial, 0, static_cast<int>(items.size()) - 1);
            if (line == "q" || line == "Q") return -1;
            const int value = std::atoi(line.c_str());
            if (value == 0) return -1;
            if (value >= 1 && value <= static_cast<int>(items.size())) return value - 1;
            Term::Write(std::string(Tr(Str::InvalidChoice)) + "\n");
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    int selected = ClampInt(initial, 0, static_cast<int>(items.size()) - 1);
    int top = 0;
    // 光标在菜单里没有意义，来回闪会放大重绘的视觉抖动
    Term::HideCursor(true);

    for (;;) {
        int cols = std::min(Term::Cols(), 96);
        if (cols < 44) cols = 44;
        int rows = std::max(Term::Rows(), 14);
        const int inner = cols - 2;
        const int visible = std::max(3, rows - 9);

        if (selected < top) top = selected;
        if (selected >= top + visible) top = selected - visible + 1;

        std::vector<std::string> lines;
        lines.push_back(Border("┌", "─", "┐", inner));

        const std::string headerLeft = std::string(Tr(Str::AppTitle));
        std::string headerRight = status;
        const int room = inner - 2 - DisplayWidth(headerLeft) - DisplayWidth(headerRight);
        if (room <= 0 && !headerRight.empty()) headerRight.clear();
        const std::string header =
            headerLeft + std::string(static_cast<size_t>(std::max(1, room)), ' ') + headerRight;
        lines.push_back(Row(header, inner));
        lines.push_back(Border("├", "─", "┤", inner));

        for (int slot = 0; slot < visible; ++slot) {
            const int index = top + slot;
            if (index >= static_cast<int>(items.size())) {
                lines.push_back(Row("", inner));
                continue;
            }
            std::string text = (index == selected ? "▶ " : "  ") + items[index];
            text = PadRight(Truncate(text, inner - 2), inner - 2);
            if (index == selected) {
                lines.push_back("│" + std::string("\x1b[7m ") + text + " \x1b[0m" + "│");
            } else {
                lines.push_back("│ " + text + " │");
            }
        }

        lines.push_back(Border("├", "─", "┤", inner));
        lines.push_back(Row(Tr(Str::MenuHint), inner));
        if (items.size() > static_cast<size_t>(visible)) {
            const std::string counter = std::to_string(selected + 1) + "/" +
                                        std::to_string(items.size());
            lines.push_back(Row(counter, inner));
        }
        lines.push_back(Border("└", "─", "┘", inner));

        Draw(lines);

        int ch = 0;
        const Key key = Term::ReadKey(&ch);
        if (key == Key::Up) {
            selected = (selected - 1 + static_cast<int>(items.size())) %
                       static_cast<int>(items.size());
        } else if (key == Key::Down) {
            selected = (selected + 1) % static_cast<int>(items.size());
        } else if (key == Key::PageUp) {
            selected = std::max(0, selected - visible);
        } else if (key == Key::PageDown) {
            selected = std::min(static_cast<int>(items.size()) - 1, selected + visible);
        } else if (key == Key::Enter) {
            Term::HideCursor(false);
            return selected;
        } else if (key == Key::Esc || key == Key::CtrlC) {
            Term::HideCursor(false);
            return -1;
        } else if (key == Key::Char) {
            if (ch == 'q' || ch == 'Q') {
                Term::HideCursor(false);
                return -1;
            }
            if (ch == 'k' || ch == 'K') {
                selected = (selected - 1 + static_cast<int>(items.size())) %
                           static_cast<int>(items.size());
            } else if (ch == 'j' || ch == 'J') {
                selected = (selected + 1) % static_cast<int>(items.size());
            } else if (ch >= '1' && ch <= '9') {
                const int index = ch - '1';
                if (index < static_cast<int>(items.size())) {
                    Term::HideCursor(false);
                    return index;
                }
            }
        }
    }
}

std::string Ui::Prompt(const std::string& label, const std::string& def) {
    if (!tui_) {
        Term::Write(label + (def.empty() ? ": " : " [" + def + "]: "));
        std::string line;
        if (!std::getline(std::cin, line)) return def;
        line = Trim(line);
        return line.empty() ? def : line;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        int cols = std::min(Term::Cols(), 96);
        if (cols < 44) cols = 44;
        const int inner = cols - 2;
        std::vector<std::string> lines;
        lines.push_back(Border("┌", "─", "┐", inner));
        lines.push_back(Row(Tr(Str::AppTitle), inner));
        lines.push_back(Border("├", "─", "┤", inner));
        for (const auto& part : Wrap(label, inner - 4)) lines.push_back(Row(part, inner));
        if (!def.empty()) lines.push_back(Row(std::string(Tr(Str::MenuBack)) + ": " + def, inner));
        lines.push_back(Border("└", "─", "┘", inner));
        Draw(lines);
    }

    Term::Write("\r\n  > ");
    Term::SuspendRaw();
    Term::HideCursor(false);
    std::string line;
    if (!std::getline(std::cin, line)) line.clear();
    Term::HideCursor(true);
    Term::ResumeRaw();
    line = Trim(line);
    return line.empty() ? def : line;
}

std::string Ui::Secret(const std::string& label) {
    if (!tui_) {
        // 纯文本模式下终端自己回显，这里无法屏蔽；提示文案里会说明。
        return Prompt(label);
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        int cols = std::min(Term::Cols(), 96);
        if (cols < 44) cols = 44;
        const int inner = cols - 2;
        std::vector<std::string> lines;
        lines.push_back(Border("┌", "─", "┐", inner));
        lines.push_back(Row(Tr(Str::AppTitle), inner));
        lines.push_back(Border("├", "─", "┤", inner));
        for (const auto& part : Wrap(label, inner - 4)) lines.push_back(Row(part, inner));
        lines.push_back(Border("└", "─", "┘", inner));
        Draw(lines);
    }

    Term::Write("\r\n  > ");
    Term::HideCursor(false);
    std::string value;
    for (;;) {
        int ch = 0;
        const Key key = Term::ReadKey(&ch);
        if (key == Key::Enter) break;
        if (key == Key::Esc || key == Key::CtrlC) {
            value.clear();
            break;
        }
        if (key == Key::Backspace) {
            if (!value.empty()) {
                value.pop_back();
                Term::Write("\b \b");
            }
            continue;
        }
        if (key == Key::Char && ch >= 32 && ch < 127) {
            value.push_back(static_cast<char>(ch));
            Term::Write("*");
        }
    }
    Term::Write("\r\n");
    Term::HideCursor(true);
    return value;
}

bool Ui::Confirm(const std::string& question) {
    if (tui_) {
        const std::vector<std::string> items{Tr(Str::Yes), Tr(Str::No)};
        return Menu(std::string(Tr(Str::ConfirmTitle)) + " · " + question, items, std::string(),
                    1) == 0;
    }
    const std::string answer = Prompt(question + " (y/N)", "n");
    return answer == "y" || answer == "Y" || answer == "yes";
}

void Ui::Info(const std::string& title, const std::string& body) {
    if (!tui_) {
        std::string out = "[i] " + title + "\n";
        if (!body.empty()) {
            for (const auto& line : Wrap(body, 100)) out += "    " + line + "\n";
        }
        Term::Write(out);
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    int cols = std::min(Term::Cols(), 96);
    if (cols < 44) cols = 44;
    const int inner = cols - 2;
    std::vector<std::string> lines;
    lines.push_back(Border("┌", "─", "┐", inner));
    lines.push_back(Row(std::string(Tr(Str::DoneMark)) + " " + title, inner));
    lines.push_back(Border("├", "─", "┤", inner));
    if (body.empty()) {
        lines.push_back(Row("", inner));
    } else {
        for (const auto& part : Wrap(body, inner - 4)) lines.push_back(Row(part, inner));
    }
    lines.push_back(Border("├", "─", "┤", inner));
    lines.push_back(Row(Tr(Str::PressEnter), inner));
    lines.push_back(Border("└", "─", "┘", inner));
    Draw(lines);

    // 吞掉多余按键，避免误触下一步
    for (;;) {
        const Key key = Term::ReadKey();
        if (key == Key::Enter || key == Key::Esc || key == Key::CtrlC) break;
    }
}

void Ui::Warn(const std::string& title, const std::string& body) {
    if (!tui_) {
        std::string out = "[!] " + title + "\n";
        if (!body.empty()) {
            for (const auto& line : Wrap(body, 100)) out += "    " + line + "\n";
        }
        Term::Write(out);
        return;
    }
    Info(std::string(Tr(Str::WarnMark)) + " " + title, body);
}

void Ui::Progress(const std::string& label, int percent, const std::string& detail) {
    percent = ClampInt(percent, 0, 100);

    if (!tui_) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (label != lastLabel_ || percent >= lastPercent_ + 10 || percent >= 100) {
            Term::Write("[" + label + "] " + std::to_string(percent) + "% " +
                        Truncate(detail, 70) + "\n");
            lastLabel_ = label;
            lastPercent_ = percent;
        }
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    int cols = std::min(Term::Cols(), 96);
    if (cols < 44) cols = 44;

    if (progressRow_ == 0) {
        std::vector<std::string> lines;
        lines.push_back(Border("┌", "─", "┐", cols - 2));
        lines.push_back(Row(Tr(Str::Working), cols - 2));
        lines.push_back(Border("├", "─", "┤", cols - 2));
        Draw(lines);
        progressRow_ = 4;
        Term::HideCursor(true);
    }

    const int barWidth = std::max(10, std::min(40, cols - 24));
    const int filled = barWidth * percent / 100;
    const std::string bar = "[" + Repeat("█", filled) + Repeat("░", barWidth - filled) + "]";

    Term::Goto(progressRow_, 1);
    Term::ClearLine();
    Term::Write("  " + label);

    Term::Goto(progressRow_ + 1, 1);
    Term::ClearLine();
    Term::Write("  " + bar + " " + std::to_string(percent) + "%");

    Term::Goto(progressRow_ + 2, 1);
    Term::ClearLine();
    Term::Write("  " + Truncate(detail, cols - 6));
}

void Ui::ProgressDone() {
    std::lock_guard<std::mutex> lock(mutex_);
    progressRow_ = 0;
    lastPercent_ = -100;
    lastLabel_.clear();
    if (!tui_) Term::Write("\n");
}

void Ui::DrawBusy(const std::string& label, const char* frame) {
    std::lock_guard<std::mutex> lock(mutex_);
    int cols = std::min(Term::Cols(), 96);
    if (cols < 44) cols = 44;
    if (busyRow_ == 0) {
        std::vector<std::string> lines;
        lines.push_back(Border("┌", "─", "┐", cols - 2));
        lines.push_back(Row(Tr(Str::Working), cols - 2));
        lines.push_back(Border("├", "─", "┤", cols - 2));
        Draw(lines);
        busyRow_ = 4;
        Term::HideCursor(true);
    }
    Term::Goto(busyRow_, 1);
    Term::ClearLine();
    Term::Write("  " + std::string(frame) + " " + Truncate(label, cols - 8));
}

void Ui::BusyDone() {
    std::lock_guard<std::mutex> lock(mutex_);
    busyRow_ = 0;
}

void Ui::Pager(const std::string& title, const std::vector<std::string>& lines) {
    if (lines.empty()) {
        Info(title, Tr(Str::LogsEmpty));
        return;
    }

    if (!tui_) {
        std::string out = "\n=== " + title + " ===\n";
        const size_t start = lines.size() > 300 ? lines.size() - 300 : 0;
        for (size_t i = start; i < lines.size(); ++i) out += lines[i] + "\n";
        Term::Write(out);
        return;
    }

    int offset = static_cast<int>(lines.size()) - 1;
    for (;;) {
        int cols = std::min(Term::Cols(), 110);
        if (cols < 44) cols = 44;
        int rows = std::max(Term::Rows(), 12);
        const int inner = cols - 2;
        const int visible = std::max(3, rows - 6);

        offset = ClampInt(offset, 0, std::max(0, static_cast<int>(lines.size()) - 1));
        if (offset + 1 > static_cast<int>(lines.size())) offset = static_cast<int>(lines.size()) - 1;
        int start = offset - visible + 1;
        if (start < 0) start = 0;

        std::vector<std::string> frame;
        frame.push_back(Border("┌", "─", "┐", inner));
        frame.push_back(Row(title + "  (" + std::to_string(offset + 1) + "/" +
                                std::to_string(lines.size()) + ")",
                            inner));
        frame.push_back(Border("├", "─", "┤", inner));
        for (int i = 0; i < visible; ++i) {
            const int index = start + i;
            if (index >= static_cast<int>(lines.size())) {
                frame.push_back(Row("", inner));
            } else {
                frame.push_back(Row(Truncate(lines[index], inner - 2), inner));
            }
        }
        frame.push_back(Border("├", "─", "┤", inner));
        frame.push_back(Row(Tr(Str::HintPager), inner));
        frame.push_back(Border("└", "─", "┘", inner));
        Draw(frame);

        const Key key = Term::ReadKey();
        if (key == Key::Up) {
            offset = std::max(0, offset - 1);
        } else if (key == Key::Down) {
            offset = std::min(static_cast<int>(lines.size()) - 1, offset + 1);
        } else if (key == Key::PageUp) {
            offset = std::max(0, offset - visible);
        } else if (key == Key::PageDown) {
            offset = std::min(static_cast<int>(lines.size()) - 1, offset + visible);
        } else if (key == Key::Esc || key == Key::Enter || key == Key::CtrlC) {
            return;
        }
    }
}

}  // namespace voxel::cli
