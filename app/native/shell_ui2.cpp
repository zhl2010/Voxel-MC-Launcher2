// 内容 / 整合包 / 账户 / 设置 / 日志页，以及任务浮层与启动蒙版。
#include "shell.h"

#include <algorithm>
#include <cstdio>

#include "json_util.h"

namespace voxel::native {
namespace {

constexpr float kPad = 28.0f;
constexpr float kSidePad = 32.0f;

std::string JoinText(const std::string& a, const std::string& b, const char* sep = " · ") {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return a + sep + b;
}

std::string TrimRight(const std::string& text) {
    size_t end = text.size();
    while (end > 0 && (text[end - 1] == ' ' || text[end - 1] == '\t')) --end;
    return text.substr(0, end);
}

bool ParseInt(const std::string& text, int& value) {
    if (text.empty()) return false;
    try {
        size_t used = 0;
        const int parsed = std::stoi(text, &used);
        if (used != text.size()) return false;
        value = parsed;
        return true;
    } catch (...) {
        return false;
    }
}

}  // namespace

// ------------------------------------------------------------------ 内容下载

void Shell::PageContent(nui::Rect area) {
    const float headH =
        PageHead(area, "MODRINTH / CONTENT", L"内容下载",
                 "按 Modrinth 官方接口搜索；右侧管理目标实例里已安装的文件");

    // 页头右侧：刷新已安装 / 导入整合包 / 打开目录
    float bx = area.Right();
    if (ui_.GhostButton("content-open", nui::Rect{bx - 108, area.y + 20, 108, 34}, "打开目录",
                        false, nui::Icon::Folder)) {
        api_->Call("mods_open_folder",
                   Json{{"projectType", contentTab_}, {"targetVersionId", CurrentVersionId()}},
                   [this](bool ok, const Json&, const std::string& error) {
            if (!ok) ShowToast(error, true);
        });
    }
    bx -= 118;
    if (ui_.GhostButton("content-import", nui::Rect{bx - 116, area.y + 20, 116, 34}, "导入整合包",
                        false, nui::Icon::Package)) {
        api_->Call("modpack_pick", Json::object(),
                   [this](bool ok, const Json& data, const std::string& error) {
            if (!ok) {
                ShowToast(error, true);
                return;
            }
            if (data.is_string() && !data.get<std::string>().empty()) {
                ImportModpack(data.get<std::string>());
            }
        });
    }
    bx -= 126;
    if (ui_.GhostButton("content-reload", nui::Rect{bx - 112, area.y + 20, 112, 34}, "刷新已安装",
                        contentLoading_, nui::Icon::Refresh)) {
        RefreshInstalled();
    }

    area.y += headH;
    area.h -= headH;
    if (area.h < 160) return;

    // 内容类型标签
    nui::Rect typeRow = area.CutTop(34);
    const char* typeKeys[] = {"mod", "resourcepack", "shader", "modpack"};
    const char* typeLabels[] = {"模组", "资源包", "光影包", "整合包"};
    float tx = typeRow.x;
    for (int i = 0; i < 4; ++i) {
        const float w = gfx_.Measure8(typeLabels[i], 11.0f, true) + 32.0f;
        nui::Rect cell{tx, typeRow.y, w, 32};
        if (ui_.Tab(std::string("ctype-") + typeKeys[i], cell, typeLabels[i],
                    contentTab_ == typeKeys[i])) {
            if (contentTab_ != typeKeys[i]) {
                contentTab_ = typeKeys[i];
                search_.clear();
                if (contentTab_ == "modpack") {
                    RefreshModpacks();
                } else {
                    RefreshInstalled();
                }
            }
        }
        tx += w + 6;
    }
    const std::string target = ContentTarget();
    gfx_.Text8("目标实例：" + (target.empty() ? std::string("未选择") : target),
               nui::Rect{typeRow.Right() - 320, typeRow.y, 320, 32}, theme_.muted, 9.5f, 2);

    area.y += 16;
    area.h -= 16;

    // 整合包：直接复用整合包面板（导入 / 已安装 / Modrinth 搜索）
    if (contentTab_ == "modpack") {
        contentField_ = -1;
        popupRect_ = nui::Rect{};
        PageModpacks(area);
        return;
    }

    // 目标筛选：三个可点开的下拉（游戏版本 / 加载器 / 安装到实例）
    nui::Rect fields = area.CutTop(52);
    std::vector<std::string> options[3];
    options[0].push_back("");
    for (const auto& item : versions_) {
        if (item.local || item.type != "release") continue;
        if (std::find(options[0].begin() + 1, options[0].end(), item.id) != options[0].end()) {
            continue;
        }
        options[0].push_back(item.id);
        if (options[0].size() >= 13) break;
    }
    options[1] = {std::string(), "vanilla", "fabric", "forge", "neoforge"};
    options[2].push_back("");
    for (const auto& item : versions_) {
        if (item.installed) options[2].push_back(item.id);
    }

    auto fieldLabel = [&](int field, const std::string& value) -> std::string {
        if (value.empty()) {
            return field == 0 ? "跟随当前 · " + CurrentGameVersion()
                   : field == 1 ? "跟随当前 · " + LoaderLabel(CurrentLoader())
                                : "跟随当前 · " + ContentTarget();
        }
        if (field == 1) {
            return value == "vanilla" ? "不限 / 原版" : LoaderLabel(value);
        }
        return value;
    };
    // 点在下拉面板和三个字段之外时收起
    if (contentField_ >= 0 && input_.pressed && !popupRect_.In(input_.mx, input_.my)) {
        bool onField = false;
        for (int i = 0; i < 3; ++i) {
            if (fieldRects_[i].In(input_.mx, input_.my)) onField = true;
        }
        if (!onField) contentField_ = -1;
    }
    {
        std::string values[3] = {contentGameVersion_, contentLoader_, contentTarget_};
        const char* captions[3] = {"游戏版本", "加载器", "安装到实例"};
        const float fw = (fields.w - 24) / 3.0f;
        for (int i = 0; i < 3; ++i) {
            nui::Rect box{fields.x + (fw + 12) * static_cast<float>(i), fields.y, fw, 46};
            fieldRects_[i] = box;
            const bool hover = box.In(input_.mx, input_.my);
            const bool open = contentField_ == i;
            const float hk = ui_.Animate("cf-hover-" + std::to_string(i), hover ? 1.0f : 0.0f);
            gfx_.Fill(box, open ? theme_.panelSoft : theme_.panel);
            gfx_.Frame(box, open ? theme_.accent : nui::Mix(theme_.line, theme_.lineStrong, hk));
            gfx_.Text8(captions[i], nui::Rect{box.x + 12, box.y + 7, box.w - 40, 12}, theme_.muted2,
                       7.5f, 0, false, false, true);
            gfx_.Text8(fieldLabel(i, values[i]),
                       nui::Rect{box.x + 12, box.y + 22, box.w - 40, 18}, theme_.text, 11.0f, 0,
                       true);
            // 下拉箭头
            const float ax = box.Right() - 17;
            const float ay = box.y + 22;
            gfx_.FillPoly({{ax - 4, ay}, {ax + 4, ay}, {ax, ay + 5}}, theme_.muted);
            if (ui_.ClickArea("cf-" + std::to_string(i), box)) {
                contentField_ = open ? -1 : i;
            }
        }
    }
    area.y += 12;
    area.h -= 12;

    // 搜索行
    nui::Rect searchRow = area.CutTop(36);
    ui_.InputText("content-query", nui::Rect{searchRow.x, searchRow.y, searchRow.w - 208, 32},
                  contentQuery_, "搜索 Modrinth，中文会自动映射成英文关键词");
    const bool triggerSearch =
        ui_.Primary("content-search", nui::Rect{searchRow.Right() - 200, searchRow.y, 92, 32},
                    searchLoading_ ? "搜索中…" : "搜索", searchLoading_);
    if (ui_.GhostButton("content-refresh", nui::Rect{searchRow.Right() - 100, searchRow.y, 100, 32},
                        "刷新本地")) {
        RefreshInstalled();
    }
    area.y += 12;
    area.h -= 12;

    if (triggerSearch) {
        std::string gameVersion = ContentGameVersion();
        std::string loader = ContentLoader();
        if (contentTab_ != "mod") loader.clear();
        if (loader == "vanilla") loader.clear();

        Json payload{{"query", contentQuery_}, {"projectType", contentTab_},
                     {"limit", 20},         {"offset", 0}};
        if (!gameVersion.empty()) payload["gameVersion"] = gameVersion;
        if (!loader.empty()) payload["loader"] = loader;

        searchLoading_ = true;
        api_->Call("mods_search", Json{{"payload", payload}},
                   [this](bool ok, const Json& data, const std::string& error) {
            searchLoading_ = false;
            if (!ok) {
                ShowToast("搜索失败：" + error, true);
                return;
            }
            search_.clear();
            for (const auto& item : JArr(data, "hits")) {
                SearchRow row;
                row.projectId = JStr(item, "projectId");
                row.slug = JStr(item, "slug");
                row.title = JStr(item, "title");
                row.description = JStr(item, "description");
                row.iconUrl = JStr(item, "iconUrl");
                row.author = JStr(item, "author");
                row.projectType = JStr(item, "projectType", contentTab_);
                row.downloads = JInt(item, "downloads");
                search_.push_back(std::move(row));
            }
            if (search_.empty()) ShowToast("没有搜到结果，换个关键词试试", true);
        });
    }

    // 左：搜索结果；右：已安装
    const float leftW = std::max(360.0f, area.w * 0.56f);
    nui::Rect left{area.x, area.y, leftW, area.h};
    nui::Rect right{area.x + leftW + 14, area.y, area.w - leftW - 14, area.h};

    ui_.Card(left);
    gfx_.Text8("搜索结果", nui::Rect{left.x + 16, left.y + 10, 200, 16}, theme_.muted2, 8.5f, 0,
               false, false, true);
    gfx_.Text8(searchLoading_ ? "正在查询 Modrinth…" : std::to_string(search_.size()) + " 条结果",
               nui::Rect{left.Right() - 180, left.y + 10, 164, 16}, theme_.muted2, 8.5f, 2);

    nui::Rect leftView = left.Pad(1, 32, 6, 6);
    const float hitH = 76.0f;
    const float hitTop = ui_.BeginScroll("content-hits", leftView,
                                         hitH * static_cast<float>(search_.size()) + 8);
    int installIndex = -1;
    if (searchLoading_ && search_.empty()) {
        ui_.Skeleton(nui::Rect{leftView.x + 8, leftView.y + 6, leftView.w - 30, leftView.h - 12}, 5,
                     62.0f, 10.0f);
    }
    for (size_t i = 0; i < search_.size(); ++i) {
        const SearchRow& row = search_[i];
        nui::Rect r{leftView.x, hitTop + 4 + hitH * static_cast<float>(i), leftView.w, hitH - 6};
        const bool hover = r.In(input_.mx, input_.my);
        const float hk = ui_.Animate("mh-" + row.projectId, hover ? 1.0f : 0.0f, 22.0f);
        if (hk > 0.01f) gfx_.Fill(r, nui::WithAlpha(theme_.hover, hk));
        gfx_.HLine(r.x, r.Right(), r.Bottom() - 1, theme_.line);

        nui::Rect icon{r.x + 14, r.y + 10, 44, 44};
        std::string dataUrl;
        auto cached = iconCache_.find(row.iconUrl);
        if (cached != iconCache_.end()) {
            dataUrl = cached->second;
        } else if (!row.iconUrl.empty() && iconPending_.insert(row.iconUrl).second) {
            const std::string url = row.iconUrl;
            api_->Call("mods_icon", Json{{"payload", Json{{"iconUrl", url}}}},
                       [this, url](bool ok, const Json& data, const std::string&) {
                iconPending_.erase(url);
                if (ok && data.is_string()) iconCache_[url] = data.get<std::string>();
                Invalidate();
            });
        }
        ID2D1Bitmap* bitmap = gfx_.DataUrlImage(dataUrl);
        if (bitmap) {
            gfx_.Image(bitmap, icon);
        } else {
            gfx_.Fill(icon, theme_.panelSoft);
            gfx_.Frame(icon, theme_.line);
            gfx_.Text8(row.title.empty() ? "?" : row.title.substr(0, 1), icon, theme_.muted, 16, 1,
                       true);
        }

        gfx_.Text8(row.title, nui::Rect{icon.Right() + 12, r.y + 8, r.w - 210, 18}, theme_.text,
                   12.0f, 0, true);
        gfx_.Text8(JoinText(row.author, std::to_string(row.downloads) + " 次下载"),
                   nui::Rect{icon.Right() + 12, r.y + 27, r.w - 210, 14}, theme_.muted, 8.5f);
        gfx_.Text8(row.description, nui::Rect{icon.Right() + 12, r.y + 44, r.w - 210, 16},
                   theme_.textSoft, 9.0f);

        nui::Rect install{r.Right() - 86, r.y + 22, 74, 28};
        const float ak = ui_.Animate("ma-" + row.projectId, hover ? 1.0f : 0.55f, 20.0f);
        if (ui_.MiniButton("content-install-" + row.projectId, install, "安装", false, ak, 9.5f)) {
            installIndex = static_cast<int>(i);
        }
    }
    ui_.EndScroll();
    if (search_.empty()) {
        gfx_.Text8("输入关键词后点「搜索」，结果来自 Modrinth 官方接口",
                   nui::Rect{leftView.x + 18, leftView.y + 14, 460, 18}, theme_.muted, 9.5f);
    }

    ui_.Card(right);
    const char* tabName =
        contentTab_ == "shader" ? "光影" : (contentTab_ == "mod" ? "模组" : "资源包");
    gfx_.Text8(std::string("已安装的") + tabName,
               nui::Rect{right.x + 16, right.y + 10, 240, 16}, theme_.muted2, 8.5f, 0, false,
               false, true);
    gfx_.Text8(contentLoading_ ? "读取中…" : std::to_string(content_.size()) + " 个文件",
               nui::Rect{right.Right() - 150, right.y + 10, 134, 16}, theme_.muted2, 8.5f, 2);

    nui::Rect rightView = right.Pad(1, 32, 6, 6);
    const float localH = 60;
    const float localTop = ui_.BeginScroll("content-local", rightView,
                                           localH * static_cast<float>(content_.size()) + 6);
    int toggleIndex = -1;
    int removeIndex = -1;
    if (contentLoading_ && content_.empty()) {
        ui_.Skeleton(nui::Rect{rightView.x + 8, rightView.y + 6, rightView.w - 30, rightView.h - 12},
                     5, 46.0f, 8.0f);
    }
    for (size_t i = 0; i < content_.size(); ++i) {
        const ContentRow& row = content_[i];
        nui::Rect r{rightView.x, localTop + 3 + localH * static_cast<float>(i), rightView.w,
                    localH - 3};
        const bool hover = r.In(input_.mx, input_.my);
        const float hk = ui_.Animate("lh-" + std::to_string(i), hover ? 1.0f : 0.0f, 22.0f);
        const float ak = ui_.Animate("la-" + std::to_string(i), hover ? 1.0f : 0.55f, 20.0f);
        if (hk > 0.01f) gfx_.Fill(r, nui::WithAlpha(theme_.hover, hk));
        gfx_.HLine(r.x, r.Right(), r.Bottom() - 1, theme_.line);
        gfx_.Text8(row.fileName, nui::Rect{r.x + 12, r.y + 8, r.w - 180, 18},
                   row.enabled ? theme_.text : theme_.muted, 11.0f, 0, false, false, true);
        gfx_.Text8(JoinText(row.scope == "shared" ? "公共目录" : "实例目录",
                            row.loader.empty() ? "" : LoaderLabel(row.loader)) +
                       " · " + FormatBytes(row.size),
                   nui::Rect{r.x + 12, r.y + 28, r.w - 180, 16}, theme_.muted, 8.5f);
        nui::Rect toggle{r.Right() - 78, r.y + 14, 66, 26};
        if (ui_.MiniButton("content-toggle-" + std::to_string(i), toggle,
                           row.enabled ? "禁用" : "启用", false, ak, 9.5f)) {
            toggleIndex = static_cast<int>(i);
        }
        if (ui_.MiniButton("content-remove-" + std::to_string(i),
                           nui::Rect{r.Right() - 148, r.y + 14, 62, 26}, "删除", true, ak, 9.5f)) {
            removeIndex = static_cast<int>(i);
        }
    }
    ui_.EndScroll();
    if (content_.empty() && !contentLoading_) {
        gfx_.Text8("这个实例还没有安装任何文件",
                   nui::Rect{rightView.x + 16, rightView.y + 12, 320, 18}, theme_.muted, 9.5f);
    }

    // 下拉面板最后画，盖在列表之上
    if (contentField_ >= 0 && contentField_ < 3) {
        const int field = contentField_;
        const std::vector<std::string>& items = options[field];
        const float rowH = 30.0f;
        const float panelH = std::min(8.0f, static_cast<float>(items.size())) * rowH + 8.0f;
        nui::Rect panel{fieldRects_[field].x, fieldRects_[field].Bottom() + 4, fieldRects_[field].w,
                        panelH};
        if (panel.Bottom() > area.Bottom()) {
            panel.y = fieldRects_[field].y - panelH - 4;
        }
        popupRect_ = panel;
        gfx_.Fill(panel, theme_.panel);
        gfx_.Frame(panel, theme_.lineStrong);
        nui::Rect view = panel.Deflate(1).Pad(4, 4, 4, 4);
        const float top = ui_.BeginScroll("cf-options", view,
                                          rowH * static_cast<float>(items.size()) + 4);
        const std::string current = field == 0 ? contentGameVersion_
                                    : field == 1 ? contentLoader_
                                                 : contentTarget_;
        int picked = -1;
        for (size_t i = 0; i < items.size(); ++i) {
            nui::Rect r{view.x, top + rowH * static_cast<float>(i), view.w, rowH - 2};
            if (r.In(input_.mx, input_.my)) gfx_.Fill(r, theme_.hover);
            if (items[i] == current) {
                gfx_.Fill(nui::Rect{r.x + 4, r.y + 7, 2, r.h - 14}, theme_.accent);
            }
            gfx_.Text8(fieldLabel(field, items[i]), nui::Rect{r.x + 12, r.y, r.w - 24, r.h},
                       items[i] == current ? theme_.text : theme_.textSoft, 10.0f, 0, false, false,
                       true);
            if (ui_.ClickArea("cf-opt-" + std::to_string(i), r)) picked = static_cast<int>(i);
        }
        ui_.EndScroll();
        if (picked >= 0) {
            const std::string value = items[static_cast<size_t>(picked)];
            if (field == 0) {
                contentGameVersion_ = value;
            } else if (field == 1) {
                contentLoader_ = value;
            } else {
                contentTarget_ = value;
            }
            contentField_ = -1;
            popupRect_ = nui::Rect{};
            RefreshInstalled();
        }
    } else {
        popupRect_ = nui::Rect{};
    }

    if (installIndex >= 0 && installIndex < static_cast<int>(search_.size())) {
        InstallProject(search_[static_cast<size_t>(installIndex)]);
    }
    if (toggleIndex >= 0 && toggleIndex < static_cast<int>(content_.size())) {
        const ContentRow row = content_[static_cast<size_t>(toggleIndex)];
        ToggleLocalItem(row, !row.enabled);
    }
    if (removeIndex >= 0 && removeIndex < static_cast<int>(content_.size())) {
        RemoveLocalItem(content_[static_cast<size_t>(removeIndex)]);
    }
}

// ------------------------------------------------------------------ 整合包

void Shell::PageModpacks(nui::Rect area) {
    // 本地导入
    nui::Rect import{area.x, area.y, area.w, 80};
    ui_.Card(import);
    gfx_.Text8("从本地导入", nui::Rect{import.x + 16, import.y + 12, 200, 16}, theme_.muted2, 8.5f,
               0, false, false, true);
    if (ui_.Primary("pack-pick", nui::Rect{import.x + 16, import.y + 34, 120, 32}, "选择整合包")) {
        api_->Call("modpack_pick", Json::object(), [this](bool ok, const Json& data,
                                                          const std::string& error) {
            if (!ok) {
                ShowToast(error, true);
                return;
            }
            if (data.is_string() && !data.get<std::string>().empty()) {
                pendingPackPath_ = data.get<std::string>();
            }
        });
    }
    gfx_.Text8(pendingPackPath_.empty() ? "尚未选择文件" : pendingPackPath_,
               nui::Rect{import.x + 148, import.y + 34, import.w - 520, 32}, theme_.textSoft, 9.0f,
               0, false, false, true);
    if (import.w > 560) {
        ui_.InputText("pack-name", nui::Rect{import.Right() - 348, import.y + 34, 180, 32},
                      importName_, "实例名（可选）");
    }
    if (ui_.GhostButton("pack-import", nui::Rect{import.Right() - 152, import.y + 34, 136, 32},
                        "导入", pendingPackPath_.empty(), nui::Icon::Package)) {
        ImportModpack(pendingPackPath_);
    }

    area.y += 94;
    area.h -= 94;
    if (area.h < 200) return;

    // 已安装的整合包
    const float installedH = std::min(210.0f, area.h * 0.42f);
    nui::Rect installed{area.x, area.y, area.w, installedH};
    ui_.Card(installed);
    gfx_.Text8("已安装的整合包", nui::Rect{installed.x + 16, installed.y + 10, 240, 16},
               theme_.muted2, 8.5f, 0, false, false, true);
    if (ui_.GhostButton("packs-refresh", nui::Rect{installed.Right() - 88, installed.y + 8, 72, 26},
                        "刷新")) {
        RefreshModpacks();
    }

    nui::Rect packView = installed.Pad(1, 32, 6, 6);
    const float packRowH = 58;
    const float packTop =
        ui_.BeginScroll("packs-list", packView, packRowH * static_cast<float>(packs_.size()) + 6);
    int selectPack = -1;
    for (size_t i = 0; i < packs_.size(); ++i) {
        const PackRow& row = packs_[i];
        nui::Rect r{packView.x, packTop + 2 + packRowH * static_cast<float>(i), packView.w,
                    packRowH - 2};
        if (r.In(input_.mx, input_.my)) gfx_.Fill(r, theme_.hover);
        gfx_.HLine(r.x, r.Right(), r.Bottom() - 1, theme_.line);
        gfx_.Text8(row.name, nui::Rect{r.x + 14, r.y + 8, r.w - 260, 18}, theme_.text, 11.0f, 0,
                   true);
        gfx_.Text8(JoinText(row.gameVersion, LoaderLabel(row.loader)) + " · " +
                       std::to_string(row.files) + " 个文件",
                   nui::Rect{r.x + 14, r.y + 28, r.w - 260, 16}, theme_.muted, 8.5f);
        if (ui_.GhostButton("pack-select-" + std::to_string(i),
                            nui::Rect{r.Right() - 92, r.y + 16, 78, 26}, "设为当前")) {
            selectPack = static_cast<int>(i);
        }
    }
    ui_.EndScroll();
    if (packs_.empty()) {
        gfx_.Text8("还没有导入过整合包", nui::Rect{packView.x + 16, packView.y + 12, 240, 18},
                   theme_.muted, 9.5f);
    }

    area.y += installedH + 14;
    area.h -= installedH + 14;
    if (area.h < 120) return;

    // Modrinth 整合包搜索
    nui::Rect panel{area.x, area.y, area.w, area.h};
    ui_.Card(panel);
    gfx_.Text8("Modrinth 整合包", nui::Rect{panel.x + 16, panel.y + 10, 240, 16}, theme_.muted2,
               8.5f, 0, false, false, true);
    ui_.InputText("pack-query", nui::Rect{panel.x + 16, panel.y + 30, 300, 30}, packQuery_,
                  "搜索整合包");
    const bool triggerSearch =
        ui_.Primary("pack-search", nui::Rect{panel.x + 326, panel.y + 30, 84, 30}, "搜索");

    nui::Rect packListView{panel.x + 12, panel.y + 68, panel.w - 24, panel.h - 80};
    const float itemH = 58;
    const float listTop = ui_.BeginScroll("pack-hits", packListView,
                                          itemH * static_cast<float>(search_.size()) + 6);
    int installIndex = -1;
    for (size_t i = 0; i < search_.size(); ++i) {
        const SearchRow& row = search_[i];
        nui::Rect r{packListView.x, listTop + 2 + itemH * static_cast<float>(i),
                    packListView.w, itemH - 2};
        if (r.In(input_.mx, input_.my)) gfx_.Fill(r, theme_.hover);
        gfx_.HLine(r.x, r.Right(), r.Bottom() - 1, theme_.line);
        gfx_.Text8(row.title, nui::Rect{r.x + 12, r.y + 8, r.w - 210, 18}, theme_.text, 11.0f, 0,
                   true);
        gfx_.Text8(JoinText(row.author, std::to_string(row.downloads) + " 次下载"),
                   nui::Rect{r.x + 12, r.y + 28, r.w - 210, 16}, theme_.muted, 8.5f);
        if (ui_.GhostButton("pack-install-" + row.projectId,
                            nui::Rect{r.Right() - 86, r.y + 16, 74, 26}, "安装")) {
            installIndex = static_cast<int>(i);
        }
    }
    ui_.EndScroll();
    if (search_.empty()) {
        gfx_.Text8("搜索 Modrinth 上的整合包", nui::Rect{packListView.x + 10, packListView.y + 10,
                                                        300, 18},
                   theme_.muted, 9.5f);
    }

    if (triggerSearch) {
        searchLoading_ = true;
        api_->Call("mods_search",
                   Json{{"payload", Json{{"query", packQuery_}, {"projectType", "modpack"},
                                         {"limit", 20}, {"offset", 0}}}},
                   [this](bool ok, const Json& data, const std::string& error) {
            searchLoading_ = false;
            if (!ok) {
                ShowToast("搜索失败：" + error, true);
                return;
            }
            search_.clear();
            for (const auto& item : JArr(data, "hits")) {
                SearchRow row;
                row.projectId = JStr(item, "projectId");
                row.title = JStr(item, "title");
                row.description = JStr(item, "description");
                row.author = JStr(item, "author");
                row.iconUrl = JStr(item, "iconUrl");
                row.projectType = "modpack";
                row.downloads = JInt(item, "downloads");
                search_.push_back(std::move(row));
            }
        });
    }

    if (installIndex >= 0 && installIndex < static_cast<int>(search_.size())) {
        const std::string projectId = search_[static_cast<size_t>(installIndex)].projectId;
        api_->Call("mods_versions", Json{{"payload", Json{{"projectId", projectId}}}},
                   [this, projectId](bool ok, const Json& data, const std::string& error) {
            if (!ok) {
                ShowToast("获取整合包版本失败：" + error, true);
                return;
            }
            std::string versionId;
            for (const auto& item : JArr(data, "versions")) {
                versionId = JStr(item, "id");
                if (!versionId.empty()) break;
            }
            if (versionId.empty()) {
                ShowToast("这个整合包没有可下载版本", true);
                return;
            }
            Json payload{{"projectId", projectId}, {"versionId", versionId}};
            if (!importName_.empty()) payload["name"] = importName_;
            api_->Call("modpack_install", Json{{"payload", payload}},
                       [this](bool installed, const Json& result, const std::string& err) {
                if (!installed) {
                    ShowToast("整合包安装失败：" + err, true);
                    return;
                }
                ShowToast("整合包已安装：" + JStr(result, "id"));
                RefreshVersions(true);
                RefreshModpacks();
            });
        });
    }

    if (selectPack >= 0 && selectPack < static_cast<int>(packs_.size())) {
        SelectVersion(packs_[static_cast<size_t>(selectPack)].id);
        ShowToast("当前版本：" + packs_[static_cast<size_t>(selectPack)].name);
    }
}

// ------------------------------------------------------------------ 账户

void Shell::PageAccount(nui::Rect area) {
    // 遮罩 + 居中卡片，对应网页版的账户弹层
    gfx_.Fill(area, nui::Color{0.10f, 0.12f, 0.10f, theme_.dark ? 0.55f : 0.38f});

    const float w = std::min(860.0f, area.w - 60);
    const float h = std::min(548.0f, area.h - 40);
    nui::Rect card{area.x + (area.w - w) / 2, area.y + (area.h - h) / 2, w, h};
    // 只有点在卡片外的遮罩上才关闭弹层；对整块 area 做 ClickArea 会把卡片内的每次点击也抢走
    bool maskClicked = false;
    const nui::Rect strips[] = {
        nui::Rect{area.x, area.y, area.w, card.y - area.y},
        nui::Rect{area.x, card.Bottom(), area.w, area.Bottom() - card.Bottom()},
        nui::Rect{area.x, card.y, card.x - area.x, card.h},
        nui::Rect{card.Right(), card.y, area.Right() - card.Right(), card.h},
    };
    for (int i = 0; i < 4; ++i) {
        if (strips[i].w > 0 && strips[i].h > 0 && ui_.ClickArea("account-close-mask-" + std::to_string(i), strips[i])) {
            maskClicked = true;
        }
    }
    if (maskClicked) page_ = Page::Home;

    gfx_.Fill(card, theme_.panel);
    gfx_.Frame(card, theme_.lineStrong);

    nui::Rect head = card.Deflate(1).CutTop(58);
    gfx_.Fill(head, theme_.chrome);
    gfx_.Fill(nui::Rect{head.x + 16, head.y + 14, 4, 12}, theme_.accent);  // eyebrow 竖条
    gfx_.Text8("ACCOUNT / SIGN IN", nui::Rect{head.x + 28, head.y + 12, 300, 14}, theme_.muted2,
               7.5f, 0, false, false, true);
    gfx_.Text(L"账户中心", nui::Rect{head.x + 16, head.y + 26, 300, 24}, theme_.text, 17.0f, 0,
              true);
    if (ui_.ClickArea("account-close", nui::Rect{head.Right() - 44, head.y + 15, 28, 28})) {
        page_ = Page::Home;
    }
    {
        nui::Rect close{head.Right() - 44, head.y + 15, 28, 28};
        const bool hover = close.In(input_.mx, input_.my);
        gfx_.Frame(close, hover ? theme_.lineStrong : theme_.line);
        nui::DrawIcon(gfx_, nui::Icon::Close, close.Deflate(8),
                      hover ? theme_.text : theme_.muted, 1.5f);
    }
    gfx_.HLine(card.x + 1, card.Right() - 1, head.Bottom(), theme_.line);

    nui::Rect body = card.Deflate(1).Pad(18, 72, 18, 16);
    body.y = head.Bottom() + 1;
    body.h = card.Bottom() - body.y - 16;

    // 当前账户
    const bool logged = account_.is_object() && account_.contains("name");
    nui::Rect current{body.x, body.y, body.w, 76};
    gfx_.Fill(current, theme_.sideCard);
    gfx_.Frame(current, theme_.line);
    nui::Rect avatar{current.x + 14, current.y + 14, 46, 46};
    gfx_.Fill(avatar, theme_.panel);
    DrawAvatarHead(avatar);
    gfx_.Frame(avatar, theme_.sideLine);
    const std::string type = JStr(account_, "type");
    gfx_.Text8(logged ? JStr(account_, "name") : "未登录",
               nui::Rect{avatar.Right() + 14, current.y + 16, current.w - 240, 20}, theme_.text,
               14.0f, 0, true);
    gfx_.Text8(type == "msa" ? "Microsoft 账户"
               : type == "yggdrasil" ? "Littleskin · Yggdrasil"
                                     : (logged ? "离线账户" : "选择一个登录方式开始游戏"),
               nui::Rect{avatar.Right() + 14, current.y + 40, current.w - 240, 16}, theme_.muted,
               9.0f);
    if (ui_.GhostButton("account-logout", nui::Rect{current.Right() - 104, current.y + 22, 90, 32},
                        "退出登录", !logged)) {
        api_->Call("auth_logout", Json::object(), [this](bool ok, const Json&,
                                                         const std::string& error) {
            if (!ok) {
                ShowToast(error, true);
                return;
            }
            account_ = Json();
            statusText_ = "未登录";
            RefreshSkin();
            ShowToast("已登出");
        });
    }

    // 四个登录 / 皮肤区块
    const float gap = 12.0f;
    const float colW = (body.w - gap) / 2.0f;
    const float rowTop = current.Bottom() + 12;
    const float rowH = std::max(120.0f, std::min(178.0f, (body.Bottom() - rowTop - gap) / 2.0f));
    nui::Rect offline{body.x, rowTop, colW, rowH};
    nui::Rect microsoft{body.x, rowTop + rowH + gap, colW, rowH};
    nui::Rect external{body.x + colW + gap, rowTop, colW, rowH};
    nui::Rect skin{body.x + colW + gap, rowTop + rowH + gap, colW, rowH};

    auto block = [&](nui::Rect box, const char* title, const char* caption) {
        ui_.Card(box);
        gfx_.Text8(title, nui::Rect{box.x + 16, box.y + 12, box.w - 32, 18}, theme_.text, 12.0f, 0,
                   true);
        gfx_.Text8(caption, nui::Rect{box.x + 16, box.y + 30, box.w - 32, 14}, theme_.muted, 8.5f);
    };

    block(offline, "离线登录", "只能进入单人游戏与离线服务器");
    ui_.InputText("account-offline-name",
                  nui::Rect{offline.x + 16, offline.y + 54, offline.w - 132, 32}, offlineName_,
                  "3–16 位字母、数字或下划线");
    if (ui_.Primary("account-offline-go",
                    nui::Rect{offline.Right() - 108, offline.y + 54, 92, 32}, "登录")) {
        LoginOffline();
    }
    gfx_.Text8("用户名会用于生成皮肤与本地存档的玩家档案",
               nui::Rect{offline.x + 16, offline.y + 94, offline.w - 32, 16}, theme_.muted2, 8.0f);

    block(microsoft, "Microsoft 登录", "正版账户与官方皮肤服务");
    if (ui_.Primary("account-ms-go", nui::Rect{microsoft.x + 16, microsoft.y + 54, 132, 32},
                    authPending_ ? "等待授权…" : "设备码登录", authPending_)) {
        LoginMicrosoft();
    }
    if (!deviceCode_.empty()) {
        gfx_.Text8("代码 " + deviceCode_,
                   nui::Rect{microsoft.x + 158, microsoft.y + 58, 160, 24}, theme_.text, 13.0f, 0,
                   true);
        if (ui_.GhostButton("account-ms-open",
                            nui::Rect{microsoft.x + 16, microsoft.y + 94, 120, 28}, "打开页面")) {
            if (host_) host_->OpenUrl(nui::Widen(deviceUrl_));
        }
    } else {
        gfx_.Text8("浏览器打开后输入代码，完成后自动返回",
                   nui::Rect{microsoft.x + 16, microsoft.y + 94, microsoft.w - 32, 16},
                   theme_.muted2, 8.0f);
    }

    block(external, "外置登录（Yggdrasil）", "Littleskin 等第三方认证服务器");
    ui_.InputText("account-ext-server", nui::Rect{external.x + 16, external.y + 52, external.w - 32, 30},
                  extServer_, "https:// 认证服务器");
    ui_.InputText("account-ext-user",
                  nui::Rect{external.x + 16, external.y + 88, external.w / 2 - 24, 30}, extUser_,
                  "账号");
    ui_.InputText("account-ext-pass",
                  nui::Rect{external.x + external.w / 2 - 8, external.y + 88, external.w / 2 - 24,
                            30},
                  extPass_, "密码", true);
    if (ui_.GhostButton("account-ext-go",
                        nui::Rect{external.x + 16, external.y + 124, 96, 28}, "登录")) {
        LoginExternal();
    }

    block(skin, "皮肤", "游戏内使用的角色模型与贴图");
    const std::string model = JStr(skin_, "model", "steve");
    if (ui_.Tab("skin-steve", nui::Rect{skin.x + 16, skin.y + 52, 76, 30}, "Steve",
                model != "alex")) {
        api_->Call("skin_set_model", Json{{"model", "steve"}},
                   [this](bool ok, const Json& data, const std::string& error) {
            if (!ok) {
                ShowToast(error, true);
                return;
            }
            if (data.is_object()) skin_ = data;
            Invalidate();
        });
    }
    if (ui_.Tab("skin-alex", nui::Rect{skin.x + 98, skin.y + 52, 76, 30}, "Alex",
                model == "alex")) {
        api_->Call("skin_set_model", Json{{"model", "alex"}},
                   [this](bool ok, const Json& data, const std::string& error) {
            if (!ok) {
                ShowToast(error, true);
                return;
            }
            if (data.is_object()) skin_ = data;
            Invalidate();
        });
    }
    if (ui_.GhostButton("skin-upload", nui::Rect{skin.x + 16, skin.y + 90, 96, 28}, "上传皮肤")) {
        api_->Call("skin_upload", Json::object(), [this](bool ok, const Json& data,
                                                         const std::string& error) {
            if (!ok) {
                ShowToast(error, true);
                return;
            }
            if (data.is_null()) return;
            RefreshSkin();
            ShowToast("皮肤已更新");
        });
    }
    if (ui_.GhostButton("skin-clear", nui::Rect{skin.x + 120, skin.y + 90, 88, 28}, "清除")) {
        api_->Call("skin_clear", Json::object(), [this](bool ok, const Json&,
                                                        const std::string& error) {
            if (!ok) {
                ShowToast(error, true);
                return;
            }
            RefreshSkin();
            ShowToast("已清除自定义皮肤");
        });
    }
    gfx_.Text8(JBool(skin_, "custom") ? "使用自定义皮肤" : "使用默认皮肤（按用户名生成）",
               nui::Rect{skin.x + 16, skin.y + 126, skin.w - 32, 16}, theme_.muted2, 8.0f);
}

// ------------------------------------------------------------------ 设置

void Shell::PageSettings(nui::Rect area) {
    area = area.Pad(kSidePad, kPad, kSidePad, 30);
    const float headH = PageHead(area, "LAUNCH OPTIONS", L"设置",
                                 "改动会立即写入配置文件；游戏目录变更会重新扫描 Java 与版本");
    {
        nui::Rect done{area.Right() - 128, area.y + 26, 128, 24};
        nui::DrawIcon(gfx_, nui::Icon::Check, nui::Rect{done.x + 4, done.y + 6, 12, 12},
                      theme_.accent, 1.8f);
        gfx_.Text8("已自动保存", nui::Rect{done.x + 22, done.y, 106, done.h}, theme_.muted, 9.5f);
    }
    area.y += headH;
    area.h -= headH;
    if (area.h < 160) return;

    // 七个分组，高度固定，整页一起滚动
    const float heights[] = {118, 188, 232, 188, 144, 188, 84};
    const float gap = 14.0f;
    float total = 8.0f;
    for (float h : heights) total += h + gap;

    nui::Rect view{area.x, area.y, area.w, area.h};
    const float top = ui_.BeginScroll("settings-scroll", view, total);

    auto section = [&](float y, float h, const char* title, const char* caption,
                       const char* tag) {
        nui::Rect box{view.x, y, view.w, h};
        ui_.Card(box);
        gfx_.HLine(box.x + 1, box.Right() - 1, box.y + 46, theme_.line);
        gfx_.Text8(title, nui::Rect{box.x + 16, box.y + 10, 300, 18}, theme_.text, 12.5f, 0, true);
        if (caption != nullptr && *caption != '\0') {
            gfx_.Text8(caption, nui::Rect{box.x + 16, box.y + 28, box.w - 160, 14}, theme_.muted,
                       8.5f);
        }
        if (tag != nullptr && *tag != '\0') {
            const float tw = gfx_.Measure8(tag, 7.5f, false, true) + 16;
            nui::Rect tagBox{box.Right() - 16 - tw, box.y + 14, tw, 20};
            gfx_.Frame(tagBox, theme_.line);
            gfx_.Text8(tag, tagBox, theme_.muted2, 7.5f, 1, false, false, true);
        }
        return nui::Rect{box.x + 16, box.y + 46, box.w - 32, box.h - 46};
    };
    auto row = [&](nui::Rect body, int index, const std::string& label) {
        nui::Rect r{body.x, body.y + 4 + 44.0f * static_cast<float>(index), body.w, 40};
        if (index > 0) gfx_.HLine(r.x, r.Right(), r.y, theme_.line);
        gfx_.Text8(label, nui::Rect{r.x + 4, r.y, 200, r.h}, theme_.textSoft, 10.5f);
        return r;
    };
    // 数字项：滑杆粗调 + 输入框精确输入 + 按钮微调；拖动时先记下来，松手才落盘
    auto numberRow = [&](nui::Rect body, int index, const std::string& label,
                         const std::string& key, int value, int lo, int hi, int step, int fine,
                         const std::string& suffix, bool exponential = false) {
        nui::Rect r = row(body, index, label);
        int shown = value;
        if (pendingNumKey_ == key) shown = pendingNumValue_;
        const float sliderW = std::clamp(r.w * 0.42f, 150.0f, 320.0f);
        nui::Rect slider{r.x + 214, r.y + r.h / 2 - 8, sliderW, 16};
        int next = shown;
        if (ui_.Slider("set-" + key, slider, next, lo, hi, step, exponential)) {
            pendingNumKey_ = key;
            pendingNumValue_ = next;
        }
        shown = next;

        const std::string inputId = "num-" + key;
        if (!ui_.Focused(inputId)) numberBuf_[key] = std::to_string(shown);
        ui_.InputText(inputId, nui::Rect{slider.Right() + 14, r.y + 6, 86, 28}, numberBuf_[key], "");
        if (ui_.Focused(inputId)) {
            int parsed = 0;
            if (ParseInt(numberBuf_[key], parsed) && parsed >= lo && parsed <= hi &&
                appliedNum_[key] != parsed) {
                appliedNum_[key] = parsed;
                SaveSetting(key, parsed);
            }
        }

        nui::Rect minus{slider.Right() + 112, r.y + 6, 28, 28};
        nui::Rect plus{slider.Right() + 144, r.y + 6, 28, 28};
        if (ui_.MiniButton("set-" + key + "-dn", minus, "-", false, 1.0f, 12.0f)) {
            const int stepped = std::clamp(shown - fine, lo, hi);
            appliedNum_[key] = stepped;
            SaveSetting(key, stepped);
        }
        if (ui_.MiniButton("set-" + key + "-up", plus, "+", false, 1.0f, 12.0f)) {
            const int stepped = std::clamp(shown + fine, lo, hi);
            appliedNum_[key] = stepped;
            SaveSetting(key, stepped);
        }
        if (!suffix.empty()) {
            gfx_.Text8(suffix, nui::Rect{plus.Right() + 8, r.y, 50, r.h}, theme_.muted2, 8.0f, 0,
                       false, false, true);
        }
    };

    float y = top + 8.0f;

    // 1 账户
    {
        nui::Rect body = section(y, heights[0], "账户", "离线、Microsoft 或 Littleskin / Yggdrasil",
                                 "ACCOUNT");
        nui::Rect r{body.x, body.y + 8, body.w, 56};
        nui::Rect avatar{r.x + 2, r.y, 44, 44};
        gfx_.Fill(avatar, theme_.panelSoft);
        DrawAvatarHead(avatar);
        gfx_.Frame(avatar, theme_.sideLine);
        const bool logged = account_.is_object() && account_.contains("name");
        gfx_.Text8(logged ? JStr(account_, "name") : "未登录",
                   nui::Rect{avatar.Right() + 14, r.y + 2, 320, 20}, theme_.text, 12.5f, 0, true);
        gfx_.Text8(JStr(account_, "type") == "yggdrasil" ? "Littleskin · Yggdrasil"
                   : JStr(account_, "type") == "msa"     ? "Microsoft 账户"
                                                         : (logged ? "离线账户" : "点击切换账户开始登录"),
                   nui::Rect{avatar.Right() + 14, r.y + 24, 320, 16}, theme_.muted, 9.0f);
        if (ui_.GhostButton("set-account-switch", nui::Rect{r.Right() - 196, r.y + 8, 96, 30},
                            "切换账户")) {
            page_ = Page::Account;
        }
        if (ui_.GhostButton("set-account-out", nui::Rect{r.Right() - 92, r.y + 8, 88, 30}, "退出",
                            !logged)) {
            api_->Call("auth_logout", Json::object(), [this](bool ok, const Json&,
                                                             const std::string& error) {
                if (!ok) {
                    ShowToast(error, true);
                    return;
                }
                account_ = Json();
                statusText_ = "未登录";
                RefreshSkin();
                ShowToast("已登出");
            });
        }
    }
    y += heights[0] + gap;

    // 2 界面与主题
    {
        nui::Rect body = section(y, heights[1], "界面与主题", "调整界面明暗，设置立即生效", "UI / THEME");
        nui::Rect r = row(body, 0, "外观模式");
        int mode = JStr(settings_, "themeMode", "dark") == "light" ? 1 : 0;
        std::vector<std::string> modes{"深色", "浅色"};
        if (ui_.Segmented("set-theme", nui::Rect{r.Right() - 240, r.y + 7, 240, 26}, modes, mode)) {
            SaveSetting("themeMode", mode == 1 ? "light" : "dark");
        }
        nui::Rect r2 = row(body, 1, "字体与密度");
        gfx_.Text8("界面按 96 DPI 排版，跟随系统缩放自动放大", nui::Rect{r2.Right() - 380, r2.y,
                                                                      376, r2.h},
                   theme_.muted, 9.0f, 2);
        nui::Rect r3 = row(body, 2, "主题强调色");
        // 主题强调色：六个可选色块（与 WebView 同一套配色），点击保存 accentColor 并即时生效
        struct SwatchDef { const char* hex; const char* name; };
        const SwatchDef swatches[] = {{"#eef0ea", "骨白"}, {"#d7b06a", "黄铜"}, {"#8fb8d4", "冰蓝"},
                                      {"#d58b7c", "赤铜"}, {"#88b49b", "苔绿"}, {"#b3a6c9", "紫灰"}};
        const std::string currentAccent = JStr(settings_, "accentColor", "#eef0ea");
        for (int i = 0; i < 6; ++i) {
            nui::Rect sw{r3.Right() - 300 + i * 42.0f, r3.y + 8, 28, 24};
            const unsigned rgb = static_cast<unsigned>(std::stoul(swatches[i].hex + 1, nullptr, 16));
            const bool active = (currentAccent == swatches[i].hex);
            const bool swHover = sw.In(input_.mx, input_.my);
            gfx_.Fill(sw, nui::Rgb(rgb));
            gfx_.Frame(sw, active ? theme_.text : (swHover ? theme_.lineStrong : theme_.lineStrong));
            if (active) gfx_.Frame(nui::Rect{sw.x - 3, sw.y - 3, sw.w + 6, sw.h + 6}, theme_.text);
            if (ui_.ClickArea(std::string("set-accent-") + std::to_string(i), sw)) {
                SaveSetting("accentColor", std::string(swatches[i].hex));
            }
        }
    }
    y += heights[1] + gap;

    // 3 Java 与内存
    {
        nui::Rect body = section(y, heights[2], "Java 与内存", "运行时由启动器自动准备，也可手动指定", "RUNTIME");
        nui::Rect r = row(body, 0, "Java 运行环境");
        int mode = JStr(settings_, "javaMode", "auto") == "manual" ? 1 : 0;
        std::vector<std::string> modes{"自动下载", "手动指定"};
        if (ui_.Segmented("set-java", nui::Rect{r.Right() - 240, r.y + 7, 240, 26}, modes, mode)) {
            SaveSetting("javaMode", mode == 1 ? "manual" : "auto");
        }
        nui::Rect r2 = row(body, 1, "Java 路径");
        std::string javaPath = JStr(appInfo_, "javaPath");
        gfx_.Text8(javaPath.empty() ? JStr(appInfo_, "javaVersion", "自动选择")
                                    : JStr(appInfo_, "javaVersion") + "  " + javaPath,
                   nui::Rect{r2.x + 200, r2.y, r2.w - 340, r2.h}, theme_.muted, 9.0f, 0, false,
                   false, true);
        if (ui_.GhostButton("set-java-choose", nui::Rect{r2.Right() - 116, r2.y + 6, 112, 28},
                            "选择 java.exe")) {
            api_->Call("dialog_choose_java", Json::object(),
                       [this](bool ok, const Json& data, const std::string& error) {
                if (!ok) {
                    ShowToast(error, true);
                    return;
                }
                if (!data.is_string() || data.get<std::string>().empty()) return;
                const std::string path = data.get<std::string>();
                SaveSettings(Json{{"javaMode", "manual"}, {"javaPath", path}});
                ShowToast("Java 路径已保存");
            });
        }
        numberRow(body, 2, "最小内存", "minMemory",
                  static_cast<int>(JInt(settings_, "minMemory", 1024)), 512, 32768, 64, 64, "MB",
                  true);
        numberRow(body, 3, "最大内存", "maxMemory",
                  static_cast<int>(JInt(settings_, "maxMemory", 2048)), 1024, 65536, 128, 128, "MB",
                  true);
    }
    y += heights[2] + gap;

    // 4 启动窗口
    {
        nui::Rect body = section(y, heights[3], "启动窗口", "游戏窗口尺寸与语言", "WINDOW");
        numberRow(body, 0, "窗口宽度", "windowWidth",
                  static_cast<int>(JInt(settings_, "windowWidth", 1280)), 640, 7680, 64, 8, "px");
        numberRow(body, 1, "窗口高度", "windowHeight",
                  static_cast<int>(JInt(settings_, "windowHeight", 720)), 480, 4320, 64, 8, "px");
        nui::Rect r2 = row(body, 2, "启动时全屏");
        bool fullscreen = JBool(settings_, "fullscreen");
        if (ui_.SwitchRow("set-fullscreen", nui::Rect{r2.Right() - 240, r2.y + 6, 240, 28},
                          fullscreen)) {
            SaveSetting("fullscreen", fullscreen);
        }
    }
    y += heights[3] + gap;

    // 5 隔离与镜像
    {
        nui::Rect body = section(y, heights[4], "版本隔离与下载镜像", "隔离后每个版本独享 mods 与存档",
                                 "ISOLATION");
        nui::Rect r = row(body, 0, "版本隔离");
        const std::string mode = JStr(settings_, "isolationMode", "all");
        const char* keys[] = {"off", "modded", "all"};
        const char* labels[] = {"关闭", "仅模组", "全部"};
        float tx = r.Right() - 240;
        for (int i = 0; i < 3; ++i) {
            nui::Rect cell{tx + i * 80.0f, r.y + 7, 76, 26};
            if (ui_.Tab(std::string("set-iso-") + keys[i], cell, labels[i], mode == keys[i])) {
                SaveSetting("isolationMode", keys[i]);
            }
        }
        nui::Rect r2 = row(body, 1, "下载镜像");
        struct Mirror {
            const char* key;
            const char* label;
        };
        const Mirror mirrors[] = {{"mirrorMojang", "Mojang"}, {"mirrorFabric", "Fabric"},
                                  {"mirrorForge", "Forge"}, {"mirrorNeoForge", "NeoForge"}};
        for (int i = 0; i < 4; ++i) {
            bool value = JBool(settings_, mirrors[i].key);
            const std::string id = std::string("set-mirror-") + mirrors[i].key;
            if (ui_.Check(id, nui::Rect{r2.Right() - 400 + i * 100.0f, r2.y, 96, r2.h}, value,
                          mirrors[i].label)) {
                SaveSetting(mirrors[i].key, value);
            }
        }
    }
    y += heights[4] + gap;

    // 6 网络
    {
        nui::Rect body = section(y, heights[5], "网络与下载源", "代理与镜像策略，留空表示直连默认源",
                                 "NETWORK");
        nui::Rect r = row(body, 0, "代理地址");
        std::string proxy = JStr(settings_, "proxyUrl");
        ui_.InputText("set-proxy", nui::Rect{r.x + 200, r.y + 6, r.w - 350, 28}, proxy,
                      "http://127.0.0.1:7890");
        if (ui_.GhostButton("set-proxy-save", nui::Rect{r.Right() - 116, r.y + 6, 112, 28},
                            "保存")) {
            SaveSetting("proxyUrl", proxy);
            ShowToast("代理设置已保存");
        }
        nui::Rect r2 = row(body, 1, "下载源");
        std::string source = JStr(settings_, "downloadSource");
        ui_.InputText("set-source", nui::Rect{r2.x + 200, r2.y + 6, r2.w - 350, 28}, source,
                      "留空使用默认镜像策略");
        if (ui_.GhostButton("set-source-save", nui::Rect{r2.Right() - 116, r2.y + 6, 112, 28},
                            "保存")) {
            SaveSetting("downloadSource", source);
            ShowToast("下载源已保存");
        }
        nui::Rect r3 = row(body, 2, "游戏目录");
        const std::string dir = JStr(appInfo_, "gameDir");
        gfx_.Text8(dir, nui::Rect{r3.x + 200, r3.y, r3.w - 350, r3.h}, theme_.textSoft, 9.0f, 0,
                   false, false, true);
        if (ui_.GhostButton("set-dir-choose", nui::Rect{r3.Right() - 116, r3.y + 6, 112, 28},
                            "选择目录")) {
            api_->Call("directories_choose_game", Json::object(),
                       [this](bool ok, const Json& data, const std::string& error) {
                if (!ok) {
                    ShowToast(error, true);
                    return;
                }
                if (!data.is_string() || data.get<std::string>().empty()) return;
                const std::string path = data.get<std::string>();
                api_->Call("directories_set_game_dir", Json{{"value", path}},
                           [this](bool saved, const Json& result, const std::string& err) {
                    if (!saved) {
                        ShowToast(err, true);
                        return;
                    }
                    settings_ = JObj(result, "settings");
                    appInfo_ = JObj(result, "appInfo");
                    ShowToast("游戏目录已更新");
                    RefreshVersions(true);
                });
            });
        }
    }
    y += heights[5] + gap;

    // 7 运行信息
    {
        nui::Rect body = section(y, heights[6], "运行信息", nullptr, "BUILD");
        nui::Rect r{body.x, body.y + 4, body.w, 28};
        gfx_.Text8("v" + JStr(appInfo_, "version", "2.6.1") + " · " +
                       JStr(appInfo_, "platform", "win32") + "/" + JStr(appInfo_, "arch", "x64") +
                       " · 内存 " + std::to_string(JInt(appInfo_, "totalMemoryMB")) + " MB",
                   nui::Rect{r.x + 4, r.y, r.w - 400, r.h}, theme_.muted, 9.0f, 0, false, false, true);
        if (ui_.GhostButton("settings-open-game",
                            nui::Rect{r.Right() - 348, r.y - 2, 110, 28}, "游戏目录")) {
            api_->Call("app_open_path", Json{{"target", "game"}});
        }
        if (ui_.GhostButton("settings-open-data", nui::Rect{r.Right() - 230, r.y - 2, 110, 28},
                            "数据目录")) {
            api_->Call("app_open_path", Json{{"target", "userData"}});
        }
        if (ui_.GhostButton("settings-open-logs", nui::Rect{r.Right() - 112, r.y - 2, 108, 28},
                            "日志目录")) {
            api_->Call("app_open_path", Json{{"target", "logs"}});
        }
    }

    // 滑杆松手才落盘：拖动过程只更新界面，避免一路写配置文件
    if (!pendingNumKey_.empty() && !input_.down) {
        appliedNum_[pendingNumKey_] = pendingNumValue_;
        SaveSetting(pendingNumKey_, pendingNumValue_);
        pendingNumKey_.clear();
    }
    ui_.EndScroll();
}

// ------------------------------------------------------------------ 日志

void Shell::PageLogs(nui::Rect area) {
    area = area.Pad(kSidePad, kPad, kSidePad, 30);
    const float headH = PageHead(area, "SESSION CONSOLE", L"运行日志",
                                 "跟踪启动、下载与游戏输出。此处的日志仅保留本次运行。");
    float bx = area.Right() - 96;
    if (ui_.GhostButton("logs-game", nui::Rect{bx, area.y + 20, 96, 34}, "游戏日志", false,
                        nui::Icon::External)) {
        api_->Call("app_open_path", Json{{"target", "logs"}});
    }
    bx -= 104;
    if (ui_.GhostButton("logs-clear", nui::Rect{bx, area.y + 20, 84, 34}, "清空", false,
                        nui::Icon::Trash)) {
        logs_.clear();
        Invalidate();
    }
    bx -= 94;
    if (ui_.GhostButton("logs-copy", nui::Rect{bx, area.y + 20, 84, 34}, "复制", false,
                        nui::Icon::Copy)) {
        std::string all;
        for (const auto& line : logs_) all += line + "\r\n";
        if (!all.empty() && OpenClipboard(hwnd_)) {
            EmptyClipboard();
            const std::wstring wide = nui::Widen(all);
            const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                if (void* target = GlobalLock(memory)) {
                    memcpy(target, wide.c_str(), bytes);
                    GlobalUnlock(memory);
                    SetClipboardData(CF_UNICODETEXT, memory);
                }
            }
            CloseClipboard();
        }
        ShowToast("日志已复制到剪贴板");
    }

    area.y += headH;
    area.h -= headH;
    if (area.h < 160) return;

    nui::Rect panel{area.x, area.y, area.w, area.h};
    ui_.Card(panel);
    nui::Rect head = panel.Deflate(1).CutTop(34);
    gfx_.Fill(head, theme_.chrome);
    // 三个圆点
    const nui::Color dots[3] = {nui::Rgb(0xc07a6f), nui::Rgb(0xc2a86a), nui::Rgb(0x86a877)};
    for (int i = 0; i < 3; ++i) {
        ui_.Dot(head.x + 15 + i * 13.0f, head.y + head.h / 2, 3.5f, dots[i]);
    }
    gfx_.Text8("voxel://session-log", nui::Rect{head.x + 62, head.y, 300, head.h}, theme_.muted,
               9.5f, 0, false, false, true);
    gfx_.Text8("■ LIVE", nui::Rect{head.Right() - 74, head.y, 60, head.h}, theme_.muted2, 8.0f, 2,
               false, false, true);
    gfx_.HLine(head.x, head.Right(), head.Bottom(), theme_.line);

    nui::Rect foot = panel.Deflate(1).CutBottom(30);
    gfx_.HLine(foot.x, foot.Right(), foot.y, theme_.line);
    gfx_.Text8(std::to_string(logs_.size()) + " 条记录", nui::Rect{foot.x + 14, foot.y, 200, foot.h},
               theme_.muted2, 8.5f, 0, false, false, true);
    gfx_.Text8("下载速度由启动器提供", nui::Rect{foot.Right() - 220, foot.y, 206, foot.h},
               theme_.muted2, 8.5f, 2, false, false, true);

    nui::Rect view = panel.Deflate(1).Pad(14, 8, 14, 8);
    view.y = head.Bottom() + 1;
    view.h = foot.y - view.y - 2;

    const float lineH = 22.0f;
    // 每条日志完整折行显示（不省略、不截断）：先量出每条在可用宽度下的实际高度，再算总内容高度。
    struct LogLayout { std::string clock, level, message; bool isError; float h; };

    std::vector<LogLayout> rows;

    rows.reserve(logs_.size());

    float totalH = 10.0f;

    for (size_t i = 0; i < logs_.size(); ++i) {

        const std::string& line = logs_[i];

        LogLayout row{};

        row.message = line;

        if (!row.message.empty() && row.message.front() == '[') {

            const size_t close = row.message.find(']');

            if (close != std::string::npos) {

                row.clock = row.message.substr(1, close - 1);

                row.message = row.message.substr(close + 1);

                while (!row.message.empty() && row.message.front() == ' ') row.message.erase(0, 1);

                const size_t space = row.message.find(' ');

                if (space != std::string::npos) {

                    row.level = row.message.substr(0, space);

                    row.message = TrimRight(row.message.substr(space + 1));

                }

            }

        }

        row.isError = row.level == "ERROR" || row.level == "WARN";

        const float textW = std::max(40.0f, view.w - 120);

        const float measured = gfx_.MeasureWrapped8(row.message, textW, 9.5f, true);

        row.h = std::max(lineH, measured + 6.0f);

        totalH += row.h;

        rows.push_back(std::move(row));

    }

    const float top = ui_.BeginScroll("logs-scroll", view, totalH);

    float ly = top + 4;

    for (size_t i = 0; i < rows.size(); ++i) {

        const LogLayout& row = rows[i];

        // 只画视口内的行，长日志也能流畅滚动

        if (ly + row.h >= view.y && ly <= view.Bottom()) {

            nui::Rect r{view.x, ly, view.w, row.h};

            if (!row.clock.empty()) {

                gfx_.Text8(row.clock, nui::Rect{r.x, r.y + 2, 60, 16}, theme_.muted2, 8.5f, 0, false,

                           false, true);

            }

            if (!row.level.empty()) {

                gfx_.Text8(row.level, nui::Rect{r.x + 68, r.y + 2, 44, 16},

                           row.isError ? theme_.danger : theme_.accent, 8.0f, 0, false, false, true);

            }

            gfx_.Text8(row.message, nui::Rect{r.x + 118, r.y + 2, r.w - 120, row.h - 2},

                       row.isError ? theme_.danger : theme_.textSoft, 9.5f, 0, false, true, true);

        }

        ly += row.h;

    }

    ui_.EndScroll();
    if (logs_.empty()) {
        gfx_.Text8("启动与下载事件会实时出现在这里",
                   nui::Rect{view.x + 4, view.y + 6, 420, 18}, theme_.muted, 9.5f, 0, false, false,
                   true);
    }
}

// ------------------------------------------------------------------ 浮层

void Shell::DrawTasks(nui::Rect content) {
    if (tasks_.empty()) return;
    const int count = std::min<int>(5, static_cast<int>(tasks_.size()));
    const float rowH = 56;
    const float panelH = 34 + rowH * static_cast<float>(count) + 8;
    nui::Rect panel{content.Right() - 360, content.Bottom() - panelH - 16, 344, panelH};
    gfx_.Fill(panel, theme_.panel);
    gfx_.Frame(panel, theme_.lineStrong);
    gfx_.Text8("下载任务", nui::Rect{panel.x + 14, panel.y + 8, 160, 18}, theme_.muted2, 8.5f, 0,
               false, false, true);
    // 右上角叉号：关掉任务面板（未完成的请求取消，已完成的直接移除）
    const nui::Rect closeBtn{panel.Right() - 30, panel.y + 5, 22, 22};
    const bool closeHover = closeBtn.In(input_.mx, input_.my);
    if (closeHover) gfx_.Fill(closeBtn, theme_.hover);
    nui::DrawIcon(gfx_, nui::Icon::Close, closeBtn.Deflate(5),
                  closeHover ? theme_.text : theme_.muted, 1.6f);
    if (ui_.ClickArea("tasks-clear", closeBtn)) {
        // 先记下 id 再清空，避免上面已算好的 count 在循环里越界
        std::vector<std::string> cancelIds;
        for (const auto& task : tasks_) {
            if (!task.finished) {
                std::string id = task.taskId;
                if (id.rfind("launch:", 0) == 0) id = "launch";
                cancelIds.push_back(id);
            }
        }
        for (const auto& task : tasks_) dismissedTaskIds_.insert(task.taskId);
        tasks_.clear();
        Invalidate();
        for (const auto& id : cancelIds) {
            api_->Call("download_cancel", Json{{"taskId", id}}, [this](bool, const Json&, const std::string&) {
                ShowToast("已请求取消");
            });
        }
        return;
    }

    int cancelIndex = -1;
    for (int i = 0; i < count; ++i) {
        const size_t index = tasks_.size() - 1 - static_cast<size_t>(i);
        const TaskRow& task = tasks_[index];
        nui::Rect row{panel.x + 10, panel.y + 30 + rowH * static_cast<float>(i), panel.w - 20,
                      rowH - 4};
        gfx_.Text8(task.name, nui::Rect{row.x + 4, row.y + 4, row.w - 90, 18}, theme_.text, 10.5f,
                   0, true);
        const std::string speed = FormatSpeed(task.speed);
        std::string detail = task.detail;
        if (!speed.empty()) detail += "  " + speed;
        gfx_.Text8(detail, nui::Rect{row.x + 4, row.y + 22, row.w - 90, 16}, theme_.muted, 9.0f);
        gfx_.Text8(task.failed ? "失败" : PercentText(task.percent),
                   nui::Rect{row.Right() - 84, row.y + 4, 44, 18}, theme_.textSoft, 9.5f, 2, false,
                   false, true);
        nui::Rect bar{row.x + 4, row.Bottom() - 8, row.w - 96, 3};
        gfx_.Fill(bar, theme_.line);
        gfx_.Fill(nui::Rect{bar.x, bar.y,
                            bar.w * static_cast<float>(std::min(100.0, task.percent) / 100.0),
                            bar.h},
                  task.finished ? theme_.textSoft : theme_.accent);
        if (!task.finished) {
            nui::Rect cancel{row.Right() - 52, row.y + 12, 48, 24};
            if (ui_.GhostButton("task-cancel-" + task.taskId, cancel, "取消")) {
                cancelIndex = static_cast<int>(index);
            }
        }
    }

    if (cancelIndex >= 0) {
        std::string taskId = tasks_[static_cast<size_t>(cancelIndex)].taskId;
        if (taskId.rfind("launch:", 0) == 0) taskId = "launch";
        api_->Call("download_cancel", Json{{"taskId", taskId}},
                   [this](bool, const Json&, const std::string&) { ShowToast("已请求取消"); });
    }
}

void Shell::DrawToasts(nui::Rect content) {
    if (toast_.empty() || toastAt_ == 0) return;
    nui::Rect box{content.x + 20, content.Bottom() - 56, std::min(520.0f, content.w - 420), 38};
    gfx_.Fill(box, theme_.panel);
    gfx_.Frame(box, toastError_ ? theme_.danger : theme_.lineStrong);
    gfx_.Fill(nui::Rect{box.x, box.y, 3, box.h}, toastError_ ? theme_.danger : theme_.accent);
    gfx_.Text8(toast_, box.Pad(16, 0, 14, 0), toastError_ ? theme_.danger : theme_.text, 10.5f, 0,
               false, false, false);
}

void Shell::DrawBoot() {
    nui::Rect full{0, 0, static_cast<float>(width_), static_cast<float>(height_)};
    gfx_.Fill(full, theme_.bg);

    const float w = 420;
    const float h = bootError_.empty() ? 140.0f : 200.0f;
    nui::Rect box{(full.w - w) / 2, (full.h - h) / 2, w, h};
    gfx_.Fill(box, theme_.panel);
    gfx_.Frame(box, theme_.lineStrong);

    gfx_.Frame(nui::Rect{box.x + (w - 18) / 2, box.y + 24, 18, 18}, theme_.accent);
    gfx_.Fill(nui::Rect{box.x + (w - 10) / 2, box.y + 28, 10, 10}, theme_.accent);

    if (bootError_.empty()) {
        gfx_.Text(L"正在唤醒方块世界…", nui::Rect{box.x, box.y + 56, w, 24}, theme_.text, 14, 1,
                  true);
        gfx_.Text8("正在载入配置、账户与版本清单", nui::Rect{box.x, box.y + 86, w, 20},
                   theme_.muted, 11, 1);
    } else {
        gfx_.Text(L"启动失败", nui::Rect{box.x, box.y + 54, w, 24}, theme_.danger, 14, 1, true);
        gfx_.Text8(bootError_, nui::Rect{box.x + 24, box.y + 86, w - 48, 50}, theme_.textSoft, 11,
                   1, false, true);
        if (ui_.Primary("boot-retry", nui::Rect{box.x + (w - 120) / 2, box.y + h - 44, 120, 30},
                        "重试")) {
            Bootstrap();
        }
    }
}

// ---- 诊断模式：调试叠层（F12 开关）与 DEBUG 胶囊

void Shell::DrawDebugOverlay(nui::Rect content) {
    // 右上角一列半透明诊断信息：帧耗时、画布、DPI、页签、各页数据条数、输入聚焦、任务数
    const float panelW = 286.0f;
    const float lineH = 15.0f;
    char frameBuf[96]{};
    char intervalBuf[48]{};
    snprintf(frameBuf, sizeof(frameBuf), "%.1f", frameMs_);
    snprintf(intervalBuf, sizeof(intervalBuf), "%.0f", frameIntervalMs_);
    const std::vector<std::string> lines = {
        std::string("FRAME  paint ") + frameBuf + " ms  interval " + intervalBuf + " ms",
        "CANVAS " + std::to_string(width_) + " x " + std::to_string(height_) + "  DPI " +
            std::to_string(GetDpiForWindow(hwnd_)),
        "PAGE   " + (debugPage_.empty() ? std::string("unknown") : debugPage_) + "  tab " + std::to_string(versionsTab_) +
            "  ctab " + contentTab_,
        "DATA   versions " + std::to_string(versions_.size()) + "  content " +
            std::to_string(content_.size()) + "  search " + std::to_string(search_.size()) +
            "  packs " + std::to_string(packs_.size()),
        "INPUT  focus " + (ui_.AnyFocus() ? ("[" + ui_.focus() + "]") : std::string("none")) +
            "  tasks " + std::to_string(tasks_.size()) + "  logs " + std::to_string(logs_.size()),
    };
    const float h = lineH * static_cast<float>(lines.size()) + 16.0f;
    nui::Rect box{content.Right() - panelW - 14, content.y + 10, panelW, h};
    gfx_.Fill(box, nui::WithAlpha(nui::Rgb(0x0b0f0e), 0.88f));
    gfx_.Frame(box, nui::Rgb(0x3a4a3f));
    float y = box.y + 7;
    for (const auto& line : lines) {
        gfx_.Text8(line, nui::Rect{box.x + 10, y, panelW - 20, lineH}, nui::Rgb(0x8ff0b0), 9.0f, 0,
                   false, false, true);
        y += lineH;
    }
}

}  // namespace voxel::native
