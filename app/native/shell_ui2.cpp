// 内容 / 整合包 / 账户 / 设置 / 日志页，以及任务浮层与启动蒙版。
#include "shell.h"
#include <array>

#include <algorithm>
#include <cstdio>

#include "json_util.h"

namespace voxel::native {
namespace {

constexpr float kPad = 28.0f;
constexpr float kSidePad = 32.0f;

// 浮层/弹层/下拉面板必须使用不透明实底：玻璃主题下 theme_.panel 可能是半透明的，
// 直接叠在底层列表或卡片上会让两层文字互相透出、无法阅读。半透明染色只保留给背景上的普通面板。
nui::Color SolidSurface(nui::Color color) {
    color.a = 1.0f;
    return color;
}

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

// M-5：默认背景三色标的唯一真源。DrawPlainBackground 与设置页色标预览共用它，
// 避免两边各自维护一套混色公式/目标色导致预览与实际背景不一致。
unsigned ColorHex(nui::Color c) {
    auto ch = [](float v) -> unsigned {
        return static_cast<unsigned>(std::max(0.0f, std::min(1.0f, v)) * 255.0f + 0.5f);
    };
    return (ch(c.r) << 16) | (ch(c.g) << 8) | ch(c.b);
}

unsigned MixHexStops(unsigned a, unsigned b, double t) {
    t = std::max(0.0, std::min(1.0, t));
    unsigned out = 0;
    for (int sh : {16, 8, 0}) {
        const double x = static_cast<double>((a >> sh) & 255);
        const double y = static_cast<double>((b >> sh) & 255);
        out |= static_cast<unsigned>(static_cast<long long>(x + (y - x) * t) & 255) << sh;
    }
    return out;
}

std::array<nui::Color, 3> DefaultBackgroundStops(const nui::Theme& theme) {
    const unsigned accent = ColorHex(theme.accent);
    if (theme.dark) {
        // 深色：强调色分别向 0x080909 / 0x101018 / 0x080909 混合 72% / 45% / 60%
        return {nui::Rgb(MixHexStops(accent, 0x080909, 0.72)),
                nui::Rgb(MixHexStops(accent, 0x101018, 0.45)),
                nui::Rgb(MixHexStops(accent, 0x080909, 0.60))};
    }
    // 浅色：强调色分别向白色混合 72% / 50% / 68%
    return {nui::Rgb(MixHexStops(accent, 0xffffff, 0.72)),
            nui::Rgb(MixHexStops(accent, 0xffffff, 0.50)),
            nui::Rgb(MixHexStops(accent, 0xffffff, 0.68))};
}

}  // namespace

// ------------------------------------------------------------------ 内容下载

void Shell::PageContent(nui::Rect area) {
    // 页头与操作按钮已由 PageVersions 顶部统一页头绘制；这里直接排版内容
    if (area.h < 160) return;

    // 内容类型标签已移到顶部统一标签栏；这里只显示目标实例
    const std::string target = ContentTarget();
    nui::Rect targetRow = area.CutTop(20);
    const std::string targetHint = contentTarget_ == "*"
        ? std::string("目标实例：不限（仅用于浏览筛选；安装时使用当前实例）")
        : "目标实例：" + (target.empty() ? std::string("未选择") : target);
    gfx_.Text8(targetHint, nui::Rect{targetRow.Right() - 430, targetRow.y, 430, 20}, theme_.muted, 9.5f, 2);
    area.y += 6;
    area.h -= 6;

    // 整合包：直接复用整合包面板（导入 / 已安装 / Modrinth 搜索）
    if (contentTab_ == "modpack") {
        contentField_ = -1;
        popupRect_ = nui::Rect{};
        PageModpacks(area);
        return;
    }

    // 目标筛选：模组/光影三个可点开的下拉（游戏版本 / 加载器 / 安装到实例）；资源包没有加载器选项
    nui::Rect fields = area.CutTop(52);
    std::vector<std::string> options[3];
    options[0].push_back("");
    options[0].push_back("*");  // 不限游戏版本
    for (const auto& item : versions_) {
        if (item.local || item.type != "release") continue;
        if (std::find(options[0].begin() + 1, options[0].end(), item.id) != options[0].end()) {
            continue;
        }
        options[0].push_back(item.id);
        if (options[0].size() >= 14) break;
    }
    if (contentTab_ == "shader") {
        options[1] = {std::string(), "iris", "optifine"};
        if (!contentLoader_.empty() && contentLoader_ != "iris" && contentLoader_ != "optifine") contentLoader_.clear();
    } else if (contentTab_ == "mod") {
        // 模组只运行在模组加载器上，不提供「原版」；空值=跟随当前实例，"*"=不限加载器。
        options[1].push_back("*");
        if (CurrentLoader() != "vanilla") options[1].insert(options[1].begin(), std::string());
        for (const char* key : {"fabric", "quilt", "forge", "neoforge", "liteloader"}) options[1].push_back(key);
        if (contentLoader_ == "vanilla") contentLoader_ = "*";
        if (contentLoader_.empty() && CurrentLoader() == "vanilla") contentLoader_ = "*";
    }
    options[2].push_back("");
    options[2].push_back("*");  // 不限实例版本（只浏览）
    for (const auto& item : versions_) {
        if (item.installed) options[2].push_back(item.id);
    }
    // 目标实例选不限且游戏版本仍是跟随模式时，只显示「不限」这一项，避免出现两个同义选项。
    if (contentTarget_ == "*" && contentGameVersion_.empty()) {
        options[0].erase(std::remove(options[0].begin(), options[0].end(), std::string()), options[0].end());
    }

    auto fieldLabel = [&](int field, const std::string& value) -> std::string {
        if (field == 0) {
            if (value == "*") return "不限";
            if (value.empty()) return contentTarget_ == "*" ? "不限" : "跟随当前 · " + CurrentGameVersion();
            return value;
        }
        if (field == 1) {
            if (contentTab_ == "shader") {
                if (value.empty()) return "原版可用";
                if (value == "iris") return "Iris";
                if (value == "optifine") return "OptiFine";
                return value;
            }
            if (value == "*") return "不限";
            if (value.empty()) {
                if (CurrentLoader() == "vanilla") return "不限";
                return "跟随当前 · " + LoaderLabel(CurrentLoader());
            }
            return LoaderLabel(value);
        }
        if (value == "*") return "不限";
        return value.empty() ? "跟随当前 · " + ContentTarget() : value;
    };
    // 资源包没有加载器筛选：只渲染游戏版本与安装到实例两列
    const bool hideLoaderField = contentTab_ == "resourcepack";
    const std::vector<int> fieldIds = hideLoaderField ? std::vector<int>{0, 2} : std::vector<int>{0, 1, 2};
    if (hideLoaderField) fieldRects_[1] = nui::Rect{};
    // 点在下拉面板和字段之外时收起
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
        const float colCount = static_cast<float>(fieldIds.size());
        const float fw = (fields.w - 12.0f * (colCount - 1.0f)) / colCount;
        for (size_t n = 0; n < fieldIds.size(); ++n) {
            const int field = fieldIds[n];
            nui::Rect box{fields.x + (fw + 12.0f) * static_cast<float>(n), fields.y, fw, 46};
            fieldRects_[field] = box;
            const bool hover = box.In(input_.mx, input_.my);
            const bool open = contentField_ == field;
            const std::string cfId = "cf-" + std::to_string(field);
            const float hk = ui_.Animate("cf-hover-" + std::to_string(field), hover ? 1.0f : 0.0f);
            const float pk = ui_.Animate("ps-" + cfId, ui_.Held(cfId) && hover ? 1.0f : 0.0f, 32.0f);
            nui::Rect drawBox{box.x, box.y - hk + 2.0f * pk, box.w, box.h};
            gfx_.Fill(drawBox, open ? theme_.panelSoft : nui::Mix(theme_.panelSoft, theme_.panel, hk));
            gfx_.Frame(drawBox, open ? theme_.accent : nui::Mix(theme_.line, theme_.lineStrong, hk));
            gfx_.Text8(captions[field], nui::Rect{drawBox.x + 12, drawBox.y + 7, drawBox.w - 40, 12}, theme_.muted2,
                       7.5f, 0, false, false, true);
            gfx_.Text8(fieldLabel(field, values[field]),
                       nui::Rect{drawBox.x + 12, drawBox.y + 22, drawBox.w - 40, 18}, theme_.text, 11.0f, 0,
                       true);
            const float ax = drawBox.Right() - 17;
            const float ay = drawBox.y + 22;
            gfx_.FillPoly({{ax - 4, ay}, {ax + 4, ay}, {ax, ay + 5}}, nui::Mix(theme_.muted, theme_.text, hk));
            if (ui_.ClickArea(cfId, box)) {
                contentField_ = open ? -1 : field;
            }
        }
    }
    area.y += 12;
    area.h -= 12;

    // 搜索行
    nui::Rect searchRow = area.CutTop(36);
    {
        int sourceIndex = contentSource_ == "curseforge" ? 1 : 0;
        const int before = sourceIndex;
        if (ui_.Segmented("content-source", nui::Rect{searchRow.x, searchRow.y, 172, 32},
                          {"Modrinth", "CurseForge"}, sourceIndex) &&
            sourceIndex != before) {
            contentSource_ = sourceIndex == 1 ? "curseforge" : "modrinth";
            ++searchRequest_;
            search_.clear();
            contentLoadedKey_.clear();
            contentLoadedQuery_.clear();
            contentPage_ = 1;
            contentLoadedPage_ = 1;
            contentTotal_ = 0;
        }
    }
    ui_.InputText("content-query",
                  nui::Rect{searchRow.x + 180, searchRow.y, searchRow.w - 180 - 108, 32},
                  contentQuery_, contentSource_ == "curseforge"
                                     ? "在 CurseForge 搜索模组/整合包（需配置 API Key）"
                                     : "搜索 Modrinth，中文会自动映射成英文关键词");
    const bool triggerSearch =
        ui_.Primary("content-search", nui::Rect{searchRow.Right() - 100, searchRow.y, 100, 32},
                    searchLoading_ ? "搜索中…" : "搜索", searchLoading_);
    area.y += 12;
    area.h -= 12;

    // 未输入关键词时自动展示下载量最高的结果（后端固定 index=downloads）；切分类/筛选或清空搜索框都会刷新
    const std::string searchGameVersion = ContentGameVersion();
    std::string searchLoader = contentTab_ == "resourcepack" ? std::string()
        : contentTab_ == "shader" ? contentLoader_ : ContentLoader();
    if (searchLoader == "vanilla") searchLoader.clear();
    if (contentTab_ == "shader" && searchLoader != "iris" && searchLoader != "optifine") searchLoader.clear();
    const std::string searchKey = contentSource_ + "|" + contentTab_ + "|" + searchGameVersion + "|" + searchLoader;
    const bool autoPopular = contentQuery_.empty() && !searchLoading_ &&
        (contentLoadedKey_ != searchKey || !contentLoadedQuery_.empty());
    if (triggerSearch || autoPopular) {
        // 新搜索/新筛选总是回到第 1 页；翻页则保留当前查询条件。
        contentPage_ = 1;
        contentLoadedPage_ = 1;
    }
    constexpr int kContentPageSize = 20;
    const bool contentPageChanged = contentPage_ != contentLoadedPage_;
    if (triggerSearch || autoPopular || contentPageChanged) {
        Json payload{{"query", contentQuery_}, {"projectType", contentTab_},
                     {"source", contentSource_}, {"limit", kContentPageSize},
                     {"offset", (contentPage_ - 1) * kContentPageSize}};
        if (!searchGameVersion.empty()) payload["gameVersion"] = searchGameVersion;
        if (!searchLoader.empty()) payload["loader"] = searchLoader;
        const std::string query = contentQuery_;
        const unsigned request = ++searchRequest_;
        contentLoadedKey_ = searchKey;
        contentLoadedQuery_ = query;
        contentLoadedPage_ = contentPage_;
        searchLoading_ = true;
        api_->Call("mods_search", Json{{"payload", payload}},
                   [this, request, query](bool ok, const Json& data, const std::string& error) {
            if (request != searchRequest_) return;  // 已有更新搜索，丢弃旧回包
            searchLoading_ = false;
            if (!ok) {
                if (query.empty()) search_.clear();
                ShowToast("搜索失败：" + error, true);
                Invalidate();
                return;
            }
            contentTotal_ = JInt(data, "total");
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
                row.source = contentSource_;
                row.downloads = JInt(item, "downloads");
                search_.push_back(std::move(row));
            }
            const int gotTotal = std::max(contentTotal_, (contentPage_ - 1) * kContentPageSize +
                                                             static_cast<int>(search_.size()));
            contentTotal_ = gotTotal;
            if (search_.empty() && !query.empty()) ShowToast("没有搜到结果，换个关键词试试", true);
            Invalidate();
        });
    }

    // 下载页只负责搜索与安装；已安装文件不再占右栏，统一到版本面板的「模组管理」弹层。
    // 模组搜索结果采用双列卡片；其他类型保持单列宽卡片。
    nui::Rect left{area.x, area.y, area.w, area.h};
    ui_.Card(left);
    gfx_.Text8("搜索结果", nui::Rect{left.x + 16, left.y + 10, 200, 16}, theme_.muted2, 8.5f, 0,
               false, false, true);
    const int contentTotalShown = std::max(contentTotal_, (contentPage_ - 1) * kContentPageSize +
                                                                 static_cast<int>(search_.size()));
    gfx_.Text8(searchLoading_ ? (contentSource_ == "curseforge" ? "正在查询 CurseForge…" : "正在查询 Modrinth…")
                              : std::to_string(contentTotalShown) + " 条结果",
               nui::Rect{left.Right() - 180, left.y + 10, 164, 16}, theme_.muted2, 8.5f, 2);

    constexpr float kPageFooterH = 44.0f;
    nui::Rect leftView{left.x + 1, left.y + 32, left.w - 7, std::max(1.0f, left.h - 32 - kPageFooterH - 1)};
    const bool twoColumns = contentTab_ == "mod";
    const int hitCols = twoColumns ? 2 : 1;
    const float hitGap = twoColumns ? 12.0f : 0.0f;
    const float hitH = twoColumns ? 88.0f : 78.0f;
    const float hitW = (leftView.w - hitGap * static_cast<float>(hitCols - 1)) / static_cast<float>(hitCols);
    const int hitRows = (static_cast<int>(search_.size()) + hitCols - 1) / hitCols;
    const float hitTop = ui_.BeginScroll("content-hits-" + std::to_string(contentPage_), leftView,
                                         hitH * static_cast<float>(hitRows) + 8);
    int installIndex = -1;
    if (searchLoading_ && search_.empty()) {
        ui_.Skeleton(nui::Rect{leftView.x + 8, leftView.y + 6, leftView.w - 30, leftView.h - 12}, 5,
                     62.0f, 10.0f);
    }
    for (size_t i = 0; i < search_.size(); ++i) {
        const SearchRow& row = search_[i];
        const int col = static_cast<int>(i) % hitCols;
        const int gridRow = static_cast<int>(i) / hitCols;
        nui::Rect r{leftView.x + hitGap * static_cast<float>(col) + hitW * static_cast<float>(col),
                    hitTop + 4 + hitH * static_cast<float>(gridRow), hitW, hitH - 6};
        const bool hover = r.In(input_.mx, input_.my);
        const float hk = ui_.Animate("mh-" + row.projectId, hover ? 1.0f : 0.0f, 22.0f);
        if (hk > 0.01f) gfx_.Fill(r, nui::WithAlpha(theme_.hover, hk));
        gfx_.HLine(r.x, r.Right(), r.Bottom() - 1, theme_.line);

        nui::Rect icon{r.x + 12, r.y + 11, 44, 44};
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

        const float textX = icon.Right() + 11;
        const float textW = std::max(80.0f, r.Right() - 80 - textX);
        gfx_.Text8(row.title, nui::Rect{textX, r.y + 8, textW, 18}, theme_.text, 11.5f, 0, true);
        gfx_.Text8(JoinText(row.author, std::to_string(row.downloads) + " 次下载"),
                   nui::Rect{textX, r.y + 27, textW, 14}, theme_.muted, 8.5f);
        gfx_.Text8(row.description, nui::Rect{textX, r.y + 45, textW, 16}, theme_.textSoft, 8.8f);

        nui::Rect install{r.Right() - 78, r.y + 25, 66, 28};
        const float ak = ui_.Animate("ma-" + row.projectId, hover ? 1.0f : 0.55f, 20.0f);
        if (ui_.MiniButton("content-install-" + row.projectId, install, "安装", false, ak, 9.5f)) {
            installIndex = static_cast<int>(i);
        }
    }
    ui_.EndScroll();
    if (search_.empty()) {
        gfx_.Text8(contentSource_ == "curseforge" ? "输入关键词后点「搜索」，结果来自 CurseForge 官方 API"
                                                   : "输入关键词后点「搜索」，结果来自 Modrinth 官方接口",
                   nui::Rect{leftView.x + 18, leftView.y + 14, 460, 18}, theme_.muted, 9.5f);
    }
    // 分页栏：每页固定 20 条，由服务端 limit/offset 分页；切换条件/来源/分类时回到第一页。
    {
        const int pageSize = kContentPageSize;
        const int totalForPages = std::max(contentTotalShown, pageSize);
        const int totalPages = std::max(1, (totalForPages + pageSize - 1) / pageSize);
        const int currentPage = std::clamp(contentPage_, 1, totalPages);
        nui::Rect footer{left.x + 1, left.Bottom() - kPageFooterH, left.w - 2, kPageFooterH - 1};
        gfx_.HLine(footer.x, footer.Right(), footer.y, theme_.line);
        const bool canPrev = currentPage > 1 && !searchLoading_;
        const bool canNext = currentPage < totalPages && !searchLoading_;
        if (ui_.GhostButton("content-page-prev", nui::Rect{footer.x + 14, footer.y + 8, 82, 28},
                            "‹ 上一页", !canPrev, nui::Icon::None, 9.5f) && canPrev) {
            contentPage_ = currentPage - 1;
            Invalidate();
        }
        if (ui_.GhostButton("content-page-next", nui::Rect{footer.Right() - 96, footer.y + 8, 82, 28},
                            "下一页 ›", !canNext, nui::Icon::None, 9.5f) && canNext) {
            contentPage_ = currentPage + 1;
            Invalidate();
        }
        const std::string pageText = "第 " + std::to_string(currentPage) + " / " +
                                     std::to_string(totalPages) + " 页 · 每页 " + std::to_string(pageSize) + " 个";
        gfx_.Text8(pageText, nui::Rect{footer.x + 102, footer.y, footer.w - 204, footer.h}, theme_.muted,
                   9.0f, 1, false, false, true);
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
        gfx_.Fill(panel, SolidSurface(theme_.panel));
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
            const std::string optId = "cf-opt-" + std::to_string(i);
            const bool hover = r.In(input_.mx, input_.my);
            const float k = ui_.Animate("hv-cf-" + std::to_string(field) + "-" + std::to_string(i), hover ? 1.0f : 0.0f);
            const float p = ui_.Animate("ps-" + optId, ui_.Held(optId) && hover ? 1.0f : 0.0f, 32.0f);
            nui::Rect drawR{r.x, r.y - k + 2.0f * p, r.w, r.h};
            if (k > 0.01f) gfx_.Fill(drawR, nui::WithAlpha(theme_.hover, k));
            if (items[i] == current) {
                gfx_.Fill(nui::Rect{drawR.x + 4, drawR.y + 7, 2, drawR.h - 14}, theme_.accent);
            }
            gfx_.Text8(fieldLabel(field, items[i]), nui::Rect{drawR.x + 12, drawR.y, drawR.w - 24, drawR.h},
                       items[i] == current ? theme_.text : nui::Mix(theme_.textSoft, theme_.text, k), 10.0f, 0, false, false,
                       true);
            if (ui_.ClickArea(optId, r)) picked = static_cast<int>(i);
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
        }
    } else {
        popupRect_ = nui::Rect{};
    }

    if (installIndex >= 0 && installIndex < static_cast<int>(search_.size())) {
        OpenModVersions(search_[static_cast<size_t>(installIndex)]);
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
        const float rowK = ui_.Animate("packs-row-" + std::to_string(i), r.In(input_.mx, input_.my) ? 1.0f : 0.0f, 22.0f);
        if (rowK > 0.01f) gfx_.Fill(r, nui::WithAlpha(theme_.hover, rowK));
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

    constexpr int kPackPageSize = 20;
    constexpr float kPackFooterH = 40.0f;
    nui::Rect packListView{panel.x + 12, panel.y + 68, panel.w - 24,
                           std::max(1.0f, panel.h - 80 - kPackFooterH)};
    const float itemH = 58;
    const float listTop = ui_.BeginScroll("pack-hits-" + std::to_string(packPage_), packListView,
                                          itemH * static_cast<float>(search_.size()) + 6);
    int installIndex = -1;
    for (size_t i = 0; i < search_.size(); ++i) {
        const SearchRow& row = search_[i];
        nui::Rect r{packListView.x, listTop + 2 + itemH * static_cast<float>(i),
                    packListView.w, itemH - 2};
        const float rowK = ui_.Animate("pack-hit-" + row.projectId, r.In(input_.mx, input_.my) ? 1.0f : 0.0f, 22.0f);
        if (rowK > 0.01f) gfx_.Fill(r, nui::WithAlpha(theme_.hover, rowK));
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
        gfx_.Text8(packQuery_.empty() ? "当前没有可显示的整合包" : "没有搜到匹配的整合包",
                   nui::Rect{packListView.x + 10, packListView.y + 10, 300, 18},
                   theme_.muted, 9.5f);
    }
    // 整合包搜索分页栏：每页 20 个，由服务端 limit/offset 翻页。
    {
        const int totalShown = std::max(packTotal_, (packPage_ - 1) * kPackPageSize +
                                                         static_cast<int>(search_.size()));
        const int totalPages = std::max(
            1, (std::max(totalShown, kPackPageSize) + kPackPageSize - 1) / kPackPageSize);
        const int currentPage = std::clamp(packPage_, 1, totalPages);
        nui::Rect footer{panel.x + 13, panel.Bottom() - kPackFooterH - 6, panel.w - 26,
                         kPackFooterH - 2};
        gfx_.HLine(footer.x, footer.Right(), footer.y, theme_.line);
        const bool canPrev = currentPage > 1 && !searchLoading_;
        const bool canNext = currentPage < totalPages && !searchLoading_;
        if (ui_.GhostButton("pack-page-prev", nui::Rect{footer.x + 2, footer.y + 6, 82, 26},
                            "‹ 上一页", !canPrev, nui::Icon::None, 9.5f) && canPrev) {
            packPage_ = currentPage - 1;
            Invalidate();
        }
        if (ui_.GhostButton("pack-page-next", nui::Rect{footer.Right() - 84, footer.y + 6, 82, 26},
                            "下一页 ›", !canNext, nui::Icon::None, 9.5f) && canNext) {
            packPage_ = currentPage + 1;
            Invalidate();
        }
        const std::string pageText = "第 " + std::to_string(currentPage) + " / " +
                                     std::to_string(totalPages) + " 页 · 每页 " +
                                     std::to_string(kPackPageSize) + " 个 · 共 " +
                                     std::to_string(totalShown) + " 个";
        gfx_.Text8(pageText, nui::Rect{footer.x + 90, footer.y, footer.w - 180, footer.h},
                   theme_.muted, 9.0f, 1, false, false, true);
    }

    const bool packAutoPopular = packQuery_.empty() && !searchLoading_ && packLoadedQuery_ != "";
    if (triggerSearch || packAutoPopular) {
        packPage_ = 1;
        packLoadedPage_ = 1;
    }
    const bool packPageChanged = packPage_ != packLoadedPage_;
    if (triggerSearch || packAutoPopular || packPageChanged) {
        const std::string query = packQuery_;
        const unsigned request = ++packSearchRequest_;
        packLoadedQuery_ = query;
        packLoadedPage_ = packPage_;
        searchLoading_ = true;
        api_->Call("mods_search",
                   Json{{"payload", Json{{"query", query}, {"projectType", "modpack"},
                                         {"limit", kPackPageSize},
                                         {"offset", (packPage_ - 1) * kPackPageSize}}}},
                   [this, request](bool ok, const Json& data, const std::string& error) {
            if (request != packSearchRequest_) return;
            searchLoading_ = false;
            if (!ok) {
                ShowToast("搜索失败：" + error, true);
                Invalidate();
                return;
            }
            packTotal_ = std::max(static_cast<int>(JInt(data, "total")),
                                  (packPage_ - 1) * kPackPageSize + static_cast<int>(search_.size()));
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
            Invalidate();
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
            // 重新发起同一整合包时恢复它的进度行（之前点过取消/清除会记入 dismissedTaskIds_）
            dismissedTaskIds_.erase("modpack:" + projectId);
            api_->Call("modpack_install", Json{{"payload", payload}},
                       [this, projectId](bool installed, const Json& result, const std::string& err) {
                // 成功/失败/取消都必须收尾任务行；否则取消或外层下载失败时任务中心会永远停在最后一个进度、
                // 既不显示“失败”也不会自动清理，用户以为后台还在跑。
                FinishTask("modpack:" + projectId, installed, err);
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

    gfx_.Fill(card, SolidSurface(theme_.panel));
    gfx_.Frame(card, theme_.lineStrong);

    nui::Rect head = card.Deflate(1).CutTop(58);
    gfx_.Fill(head, theme_.chrome);
    gfx_.Fill(nui::Rect{head.x + 16, head.y + 14, 4, 12}, theme_.accent);  // eyebrow 竖条
    gfx_.Text8("ACCOUNT / SIGN IN", nui::Rect{head.x + 28, head.y + 12, 300, 14}, theme_.muted2,
               7.5f, 0, false, false, true);
    gfx_.Text(L"账户中心", nui::Rect{head.x + 16, head.y + 26, 300, 24}, theme_.text, 17.0f, 0,
              true);
    if (DrawCloseButton("account-close", nui::Rect{head.Right() - 44, head.y + 15, 28, 28}, 8.0f)) {
        page_ = Page::Home;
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
    // 可选邮箱：作为 login_hint 预填到微软官方授权页；密码/2FA 永远在微软页面完成，启动器不接触密码。
    ui_.InputText("account-ms-email",
                  nui::Rect{microsoft.x + 16, microsoft.y + 51, microsoft.w - 32, 30}, msEmail_,
                  "邮箱（可选，用于预填微软登录页）");
    if (ui_.Primary("account-ms-go", nui::Rect{microsoft.x + 16, microsoft.y + 88, 132, 30},
                    authPending_ ? "等待授权…" : "设备码登录", authPending_)) {
        LoginMicrosoft();
    }
    if (!deviceCode_.empty()) {
        gfx_.Text8("代码 " + deviceCode_,
                   nui::Rect{microsoft.x + 158, microsoft.y + 88, 170, 30}, theme_.text, 13.0f, 0,
                   true);
        if (ui_.GhostButton("account-ms-open",
                            nui::Rect{microsoft.x + 16, microsoft.y + 126, 120, 28}, "打开页面")) {
            if (host_) host_->OpenUrl(nui::Widen(deviceUrl_));
        }
        gfx_.Text8("在微软页面输入左侧代码完成授权",
                   nui::Rect{microsoft.x + 146, microsoft.y + 130, microsoft.w - 162, 20},
                   theme_.muted2, 7.8f);
    } else {
        gfx_.Text8(msEmail_.empty() ? "留空邮箱或填写后点击设备码登录，完成后自动返回"
                                    : "邮箱会预填到微软官方授权页，密码与验证仍在微软完成",
                   nui::Rect{microsoft.x + 16, microsoft.y + 128, microsoft.w - 32, 28},
                   theme_.muted2, 7.8f, 0, false, true);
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
    // 自定义皮肤只对离线账户生效；未登录、Microsoft、Yggdrasil 下上传/清除均置灰不可点。
    const bool offlineSkinAllowed = logged && type == "crack";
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
    if (ui_.GhostButton("skin-upload", nui::Rect{skin.x + 16, skin.y + 90, 96, 28}, "上传皮肤",
                        !offlineSkinAllowed)) {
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
    if (ui_.GhostButton("skin-clear", nui::Rect{skin.x + 120, skin.y + 90, 88, 28}, "清除",
                        !offlineSkinAllowed)) {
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
    const std::string skinHint =
        !logged ? std::string("登录离线账户后可上传自定义皮肤")
        : !offlineSkinAllowed ? std::string("仅离线账户支持自定义皮肤，在线账户使用官方皮肤")
        : (JBool(skin_, "custom") ? std::string("使用自定义皮肤") : std::string("使用默认皮肤（按用户名生成）"));
    gfx_.Text8(skinHint, nui::Rect{skin.x + 16, skin.y + 126, skin.w - 32, 16}, theme_.muted2, 8.0f);
}

// ------------------------------------------------------------------ 设置

void Shell::PageSettings(nui::Rect area) {
    area = area.Pad(kSidePad, kPad, kSidePad, 30);
    const float headH = PageHead(area, "LAUNCH OPTIONS", L"设置", "");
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
    const float heights[] = {118, 188, 232, 144, 144, 232, 84, 762};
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
        // 主题强调色：六个预设色块 + 自定义颜色代码输入（支持 #RRGGBB / RRGGBB / #RGB），点击或输入即保存 accentColor 并即时生效
        struct SwatchDef { const char* hex; const char* name; };
        const SwatchDef swatches[] = {{"#eef0ea", "骨白"}, {"#d7b06a", "黄铜"}, {"#8fb8d4", "冰蓝"},
                                      {"#d58b7c", "赤铜"}, {"#88b49b", "苔绿"}, {"#b3a6c9", "紫灰"}};
        const std::string currentAccent = JStr(settings_, "accentColor", "#eef0ea");
        if (accentColorInputSynced_ != currentAccent) {
            accentColorInputSynced_ = currentAccent;
            accentColorInput_ = currentAccent;
        }
        // 颜色代码规范化：去空白、可选 #、支持 3 位缩写，统一成小写 #rrggbb；非法返回空串
        auto normalizeHexColor = [](const std::string& raw) -> std::string {
            std::string text;
            for (char ch : raw) {
                if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') continue;
                text.push_back(ch);
            }
            if (!text.empty() && text[0] == '#') text.erase(text.begin());
            if (text.size() == 3) {
                std::string expanded;
                for (char ch : text) { expanded.push_back(ch); expanded.push_back(ch); }
                text = expanded;
            }
            if (text.size() != 6) return std::string();
            std::string hex = "#";
            for (char ch : text) {
                if (ch >= '0' && ch <= '9') hex.push_back(ch);
                else if (ch >= 'a' && ch <= 'f') hex.push_back(ch);
                else if (ch >= 'A' && ch <= 'F') hex.push_back(static_cast<char>(ch - 'A' + 'a'));
                else return std::string();
            }
            return hex;
        };
        // 自定义颜色输入框（位于色块左侧）
        nui::Rect inputRect{r3.Right() - 300 - 178, r3.y + 6, 166, 28};
        ui_.InputText("set-accent-hex", inputRect, accentColorInput_, "#RRGGBB");
        const std::string parsedAccent = normalizeHexColor(accentColorInput_);
        // 输入框左侧的当前主题色预览
        nui::Rect previewRect{inputRect.x - 36, r3.y + 8, 28, 24};
        gfx_.Fill(previewRect, theme_.accent);
        gfx_.Frame(previewRect, theme_.lineStrong);
        if (!parsedAccent.empty() && parsedAccent != currentAccent) {
            SaveSetting("accentColor", parsedAccent);
        }
        for (int i = 0; i < 6; ++i) {
            nui::Rect sw{r3.Right() - 300 + i * 42.0f, r3.y + 8, 28, 24};
            const unsigned rgb = static_cast<unsigned>(std::stoul(swatches[i].hex + 1, nullptr, 16));
            const bool active = (currentAccent == swatches[i].hex);
            const bool swHover = sw.In(input_.mx, input_.my);
            const std::string swId = "set-accent-" + std::to_string(i);
            const float sk = ui_.Animate("hv-" + swId, swHover ? 1.0f : 0.0f);
            const float sp = ui_.Animate("ps-" + swId, ui_.Held(swId) && swHover ? 1.0f : 0.0f, 32.0f);
            nui::Rect swBox{sw.x, sw.y - sk + 2.0f * sp, sw.w, sw.h};
            gfx_.Fill(swBox, nui::Rgb(rgb));
            gfx_.Frame(swBox, active ? theme_.text : nui::Mix(theme_.line, theme_.text, sk));
            if (active) gfx_.Frame(nui::Rect{swBox.x - 3, swBox.y - 3, swBox.w + 6, swBox.h + 6}, theme_.text);
            if (ui_.ClickArea(swId, sw)) {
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

    // 4 显示：文字大小与启动器窗口显示大小（窗口大小按固定比例缩放）
    {
        nui::Rect body = section(y, heights[3], "显示", "显示文字大小和显示大小", "DISPLAY");
        numberRow(body, 0, "显示文字大小", "fontScale",
                  static_cast<int>(JInt(settings_, "fontScale", 100)), 70, 150, 5, 5, "%");
        numberRow(body, 1, "显示大小", "uiScale",
                  static_cast<int>(JInt(settings_, "uiScale", 100)), 70, 150, 5, 5, "%");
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
        nui::Rect r4 = row(body, 3, "CurseForge API Key");
        std::string cfKey = JStr(settings_, "curseForgeApiKey");
        ui_.InputText("set-cf-key", nui::Rect{r4.x + 200, r4.y + 6, r4.w - 350, 28}, cfKey,
                      "官方 API Key（也可用环境变量 CURSEFORGE_API_KEY）", true);
        if (ui_.GhostButton("set-cf-key-save", nui::Rect{r4.Right() - 116, r4.y + 6, 112, 28},
                            "保存")) {
            SaveSetting("curseForgeApiKey", cfKey);
            ShowToast("CurseForge API Key 已保存");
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

    y += heights[6] + gap;

    // 8 壁纸与液态玻璃（当前浅色/深色主题分别保存模式、场景、背景渐变与方框透明度）
    {
        nui::Rect body = section(y, heights[7], "壁纸与液态玻璃", "壁纸模式/场景/动画速度、背景渐变色、方框液态玻璃", "WALLPAPER / GLASS");
        const std::string sfx = theme_.dark ? "Dark" : "Light";
        const std::string modeKey = "wallpaperMode" + sfx;
        const std::string sceneKey = "wallpaperScene" + sfx;
        const std::string gradKey = "bgGradient" + sfx;
        const std::string opKey = "glassOpacity" + sfx;
        auto put = [&](const std::string& key, const Json& value) { SaveSetting(key, value); };
        // 壁纸模式
        {
            nui::Rect r = row(body, 0, "壁纸模式");
            const std::string cur = JStr(settings_, modeKey.c_str(), "dynamic");
            std::vector<std::string> labels{"关闭", "静态", "动态"};
            int mode = cur == "off" ? 0 : cur == "static" ? 1 : 2;
            if (ui_.Segmented("wp-mode", nui::Rect{r.Right() - 300, r.y + 7, 300, 26}, labels, mode)) {
                put(modeKey, mode == 0 ? "off" : mode == 1 ? "static" : "dynamic");
            }
        }
        // 壁纸场景
        {
            const std::string curMode = JStr(settings_, modeKey.c_str(), "dynamic");
            nui::Rect r = row(body, 1, curMode == "dynamic" ? "壁纸场景（动态为单页走马灯）" : "壁纸场景");
            const std::string cur = JStr(settings_, sceneKey.c_str(), theme_.dark ? "dusk" : "morning");
            std::vector<std::string> labels{"清晨", "黄昏", "夜晚", "雨天"};
            const char* keys[] = {"morning", "dusk", "night", "rain"};
            int sel = 0;
            for (int i = 0; i < 4; ++i) if (cur == keys[i]) sel = i;
            if (ui_.Segmented("wp-scene", nui::Rect{r.Right() - 360, r.y + 7, 360, 26}, labels, sel)) {
                put(sceneKey, std::string(keys[sel]));
            }
        }
        numberRow(body, 2, "动态速度", "animationSpeed", static_cast<int>(JInt(settings_, "animationSpeed", 100)), 50, 200, 10, 5, "%");
        // 背景颜色：预设 + 三色标十六进制 + HSV 调节第一色标（仅壁纸关闭时显示）
        auto validHex = [](const std::string& raw) -> std::string {
            std::string t = raw;
            while (!t.empty() && t.front() == ' ') t.erase(t.begin());
            while (!t.empty() && t.back() == ' ') t.pop_back();
            if (!t.empty() && t[0] == '#') t.erase(t.begin());
            if (t.size() != 6) return std::string();
            for (char ch : t) { if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) return std::string(); }
            for (char& ch : t) if (ch >= 'A' && ch <= 'F') ch = static_cast<char>(ch - 'A' + 'a');
            return "#" + t;
        };
        auto hexToRgb = [](const std::string& hex, float& rr, float& gg, float& bb) {
            unsigned v = 0; try { v = static_cast<unsigned>(std::stoul(hex.substr(1), nullptr, 16)); } catch (...) { v = 0; }
            rr = static_cast<float>((v >> 16) & 255) / 255.0f; gg = static_cast<float>((v >> 8) & 255) / 255.0f; bb = static_cast<float>(v & 255) / 255.0f;
        };
        auto rgbToHex = [](float rr, float gg, float bb) -> std::string {
            char buf[16]{}; snprintf(buf, sizeof(buf), "#%02x%02x%02x", static_cast<int>(std::max(0.0f, std::min(1.0f, rr)) * 255.0f + 0.5f), static_cast<int>(std::max(0.0f, std::min(1.0f, gg)) * 255.0f + 0.5f), static_cast<int>(std::max(0.0f, std::min(1.0f, bb)) * 255.0f + 0.5f)); return buf;
        };
        auto toHexStr = [](nui::Color c) { char buf[16]{}; snprintf(buf, sizeof(buf), "#%02x%02x%02x", static_cast<int>(std::max(0.0f, std::min(1.0f, c.r)) * 255.0f + 0.5f), static_cast<int>(std::max(0.0f, std::min(1.0f, c.g)) * 255.0f + 0.5f), static_cast<int>(std::max(0.0f, std::min(1.0f, c.b)) * 255.0f + 0.5f)); return std::string(buf); };
        // 跟随强调色时的默认三色标（与 DrawPlainBackground 一致）
        auto defaultStops = [&]() {
            // M-5：与 DrawPlainBackground 共用同一份混色结果，不再单独用浮点近似猜目标色
            const auto palette = DefaultBackgroundStops(theme_);
            return std::array<std::string, 3>{toHexStr(palette[0]), toHexStr(palette[1]), toHexStr(palette[2])};
        };
        std::array<std::string, 3> shown = defaultStops();
        Json grad = JArr(settings_, gradKey.c_str());
        if (grad.size() >= 3) {
            bool ok = true; std::array<std::string, 3> custom{};
            for (int i = 0; i < 3; ++i) { custom[i] = grad[i].is_string() ? validHex(grad[i].get<std::string>()) : std::string(); if (custom[i].empty()) ok = false; }
            if (ok) shown = custom;
        }
        static const char* kPresets[6][3] = {
            {"#f7e7d4", "#f5c7b8", "#e8b7d0"}, {"#d9e8f7", "#c7d7f2", "#e2d4f3"},
            {"#dff2ea", "#c6e5df", "#f3e7c9"}, {"#f6e2c8", "#f2c6a6", "#d7a9b8"},
            {"#e8def7", "#d2c5ef", "#b9c9ef"}, {"#20304a", "#28213f", "#3b2a55"}
        };
        nui::Rect rp = row(body, 3, "背景颜色（关闭壁纸时生效）");
        for (int i = 0; i < 6; ++i) {
            nui::Rect sw{rp.Right() - 6 * 38 + i * 38.0f, rp.y + 8, 30, 24};
            const bool swHover = sw.In(input_.mx, input_.my);
            const std::string bgId = "bg-preset-" + std::to_string(i);
            const float sk = ui_.Animate("hv-" + bgId, swHover ? 1.0f : 0.0f);
            const float sp = ui_.Animate("ps-" + bgId, ui_.Held(bgId) && swHover ? 1.0f : 0.0f, 32.0f);
            nui::Rect swBox{sw.x, sw.y - sk + 2.0f * sp, sw.w, sw.h};
            float r0, g0, b0; hexToRgb(kPresets[i][0], r0, g0, b0); gfx_.Fill(swBox, nui::Rgb((static_cast<unsigned>(r0 * 255) << 16) | (static_cast<unsigned>(g0 * 255) << 8) | static_cast<unsigned>(b0 * 255)));
            float r1, g1, b1; hexToRgb(kPresets[i][1], r1, g1, b1); gfx_.Fill(nui::Rect{swBox.x, swBox.y + swBox.h / 3, swBox.w, swBox.h / 3}, nui::Rgb((static_cast<unsigned>(r1 * 255) << 16) | (static_cast<unsigned>(g1 * 255) << 8) | static_cast<unsigned>(b1 * 255)));
            gfx_.Frame(swBox, nui::Mix(theme_.lineStrong, theme_.text, sk), 1.0f + 0.5f * sk);
            if (ui_.ClickArea(bgId, sw)) {
                SaveSettings(Json{{gradKey, Json::array({kPresets[i][0], kPresets[i][1], kPresets[i][2]})}, {"bgFollowAccent", false}});
            }
        }
        nui::Rect rh = row(body, 4, "背景渐变（三色标）");
        {
            float startX = rh.Right() - 3 * 126 + 4;
            for (int i = 0; i < 3; ++i) {
                const std::string id = "num-bgHex" + std::to_string(i);
                nui::Rect box{startX + i * 126.0f, rh.y + 6, 78, 28};
                std::string display = shown[i];
                if (!ui_.Focused(id)) numberBuf_[id] = display;
                ui_.InputText(id, box, numberBuf_[id], "#rrggbb");
                float cr, cg, cb; hexToRgb(shown[i], cr, cg, cb);
                nui::Rect sw{box.Right() + 6, rh.y + 8, 24, 24};
                gfx_.Fill(sw, nui::Rgb((static_cast<unsigned>(cr * 255) << 16) | (static_cast<unsigned>(cg * 255) << 8) | static_cast<unsigned>(cb * 255)));
                gfx_.Frame(sw, theme_.lineStrong);
                if (ui_.Focused(id)) {
                    std::string parsed = validHex(numberBuf_[id]);
                    if (!parsed.empty() && parsed != shown[i]) {
                        Json ng = Json::array({shown[0], shown[1], shown[2]}); ng[i] = parsed;
                        SaveSettings(Json{{gradKey, ng}, {"bgFollowAccent", false}});
                    }
                }
            }
        }
        // HSV 三滑杆：实时调整第一色标，其余色标保持；用于快速调出想要的主背景色
        float rr = 0, gg = 0, bb = 0; hexToRgb(shown[0], rr, gg, bb);
        const float mx = std::max(rr, std::max(gg, bb)), mn = std::min(rr, std::min(gg, bb)); const float delta = mx - mn;
        float hh = 0.0f; if (delta > 0.0001f) { if (mx == rr) hh = 60.0f * std::fmod((gg - bb) / delta, 6.0f); else if (mx == gg) hh = 60.0f * ((bb - rr) / delta + 2.0f); else hh = 60.0f * ((rr - gg) / delta + 4.0f); } if (hh < 0) hh += 360.0f;
        float ss = mx <= 0.0001f ? 0.0f : delta / mx; float vv = mx;
        // M-3：灰/黑（S=0 或 V=0）的 RGB 不携带色相。若第一色标仍是上次滑杆写出的那个 hex，
        // 恢复保存的原始 HSV，而不是每帧从 RGB 反推把 H/S 归零。
        if (bgHsvValid_ && bgHsvHex_ == shown[0]) { hh = bgHsvH_; ss = bgHsvS_; vv = bgHsvV_; }
        int hInt = static_cast<int>(hh + 0.5f) % 360, sInt = static_cast<int>(ss * 100.0f + 0.5f), vInt = static_cast<int>(vv * 100.0f + 0.5f);
        bool hsvChanged = false;
        auto hsvRow = [&](int index, const std::string& label, const std::string& id, int value, int lo, int hi, const char* suffix) {
            nui::Rect r = row(body, index, label);
            const float sliderW = std::clamp(r.w * 0.42f, 150.0f, 320.0f);
            nui::Rect slider{r.x + 214, r.y + r.h / 2 - 8, sliderW, 16};
            int next = value;
            if (ui_.Slider("bg-" + id, slider, next, lo, hi, 1, false)) hsvChanged = true;
            gfx_.Text8(std::to_string(next) + suffix, nui::Rect{slider.Right() + 14, r.y, 100, r.h}, theme_.text, 10.0f);
            if (next != value) { if (id == "h") hInt = next; else if (id == "s") sInt = next; else vInt = next; }
        };
        hsvRow(5, "主色相 H", "h", hInt, 0, 359, "°");
        hsvRow(6, "饱和度 S", "s", sInt, 0, 100, "%");
        hsvRow(7, "明度 V", "v", vInt, 0, 100, "%");
        if (hsvChanged) {
            const float H = static_cast<float>(hInt), S = static_cast<float>(sInt) / 100.0f, V = static_cast<float>(vInt) / 100.0f;
            const float C = V * S; const float X = C * (1.0f - std::fabs(std::fmod(H / 60.0f, 2.0f) - 1.0f)); const float m = V - C;
            float nr = 0, ng = 0, nb = 0;
            if (H < 60) { nr = C; ng = X; } else if (H < 120) { nr = X; ng = C; } else if (H < 180) { ng = C; nb = X; } else if (H < 240) { ng = X; nb = C; } else if (H < 300) { nr = X; nb = C; } else { nr = C; nb = X; }
            std::string primary = rgbToHex(nr + m, ng + m, nb + m);
            bgHsvH_ = H; bgHsvS_ = S; bgHsvV_ = V; bgHsvHex_ = primary; bgHsvValid_ = true;
            Json ngrad = Json::array({primary, shown[1], shown[2]});
            SaveSettings(Json{{gradKey, ngrad}, {"bgFollowAccent", false}});
        }
        numberRow(body, 8, "方框透明度", opKey, static_cast<int>(JInt(settings_, opKey.c_str(), 100)), 20, 100, 5, 1, "%");
        numberRow(body, 9, "玻璃模糊（越大越糊）", "glassBlur", static_cast<int>(JInt(settings_, "glassBlur", 0)), 0, 40, 4, 1, "px");
        numberRow(body, 10, "玻璃染色", "glassTint", static_cast<int>(JInt(settings_, "glassTint", 0)), 0, 100, 5, 1, "%");
        numberRow(body, 11, "折射强度", "glassRefraction", static_cast<int>(JInt(settings_, "glassRefraction", 0)), 0, 100, 5, 1, "%");
        numberRow(body, 12, "边缘高光", "glassHighlight", static_cast<int>(JInt(settings_, "glassHighlight", 60)), 0, 100, 5, 1, "%");
        {
            nui::Rect r = row(body, 13, "性能模式（关闭模糊/折射，仅保留透明）");
            bool perf = JBool(settings_, "glassPerformanceMode", false);
            if (ui_.Check("set-glass-perf", nui::Rect{r.Right() - 240, r.y, 240, r.h}, perf, "开启性能模式")) {
                put("glassPerformanceMode", perf);
            }
        }
        // 白话提示：真模糊只作用于方框后的背景；要看到效果必须同时调低方框透明度
        gfx_.Text8("提示：玻璃模糊只作用于方框后的背景，文字、图标、按钮始终清晰；要看到模糊，请同时调低上方的「方框透明度」（越低越明显）。",
                   nui::Rect{body.x + 4, body.y + 4 + 44.0f * 14 + 4, body.w - 8, 16}, theme_.muted, 8.5f);
        gfx_.Text8("仅在窗口位于前台时计算；最小化、失焦或开启性能模式时不算模糊，自动回退为现有的半透明乳白玻璃。",
                   nui::Rect{body.x + 4, body.y + 4 + 44.0f * 14 + 22, body.w - 8, 16}, theme_.muted2, 8.5f);
        if (ui_.GhostButton("appearance-reset", nui::Rect{body.x + 4, body.y + 4 + 44.0f * 14 + 50, 158, 32}, "恢复默认外观")) {
            SaveSettings(Json{
                {"wallpaperModeLight", "off"}, {"wallpaperModeDark", "off"},
                {"wallpaperSceneLight", "morning"}, {"wallpaperSceneDark", "dusk"},
                {"animationSpeed", 100}, {"bgGradientLight", Json::array({"", "", ""})}, {"bgGradientDark", Json::array({"", "", ""})}, {"bgFollowAccent", true},
                {"glassBlur", 0}, {"glassTint", 0}, {"glassRefraction", 0}, {"glassHighlight", 60},
                {"glassOpacityLight", 100}, {"glassOpacityDark", 100}, {"glassPerformanceMode", false}
            });
            ShowToast("已恢复默认外观");
        }
    }
    y += heights[7] + gap;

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
    const float headH = PageHead(area, "SESSION CONSOLE", L"运行日志", "");
    float bx = area.Right() - 96;
    if (ui_.GhostButton("logs-game", nui::Rect{bx, area.y + 20, 96, 34}, "游戏日志", false,
                        nui::Icon::External)) {
        api_->Call("app_open_path", Json{{"target", "logs"}});
    }
    bx -= 104;
    if (ui_.GhostButton("logs-clear", nui::Rect{bx, area.y + 20, 84, 34}, "清空", false,
                        nui::Icon::Trash)) {
        logs_.clear();
        ++logsRevision_;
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
    // 每条日志完整折行显示（不省略、不截断）。解析与 MeasureWrapped8 开销大，
    // 结果按 logsRevision_ + 可用宽度缓存：只有新日志到来或窗口宽度变化才重新排版，
    // 动态壁纸/悬停动画重绘时直接复用，不再每帧测量全部日志。
    const float textW = std::max(40.0f, view.w - 120);
    if (logRowCacheRevision_ != logsRevision_ || logRowCacheWidth_ != textW ||
        logRowCache_.size() != logs_.size()) {
        logRowCache_.clear();
        logRowCache_.reserve(logs_.size());
        float totalH = 10.0f;
        for (const std::string& line : logs_) {
            LogRowCache row{};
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
            const float measured = gfx_.MeasureWrapped8(row.message, textW, 9.5f, true);
            row.h = std::max(lineH, measured + 6.0f);
            totalH += row.h;
            logRowCache_.push_back(std::move(row));
        }
        logRowCacheRevision_ = logsRevision_;
        logRowCacheWidth_ = textW;
        logRowCacheTotalH_ = totalH;
    }
    const std::vector<LogRowCache>& rows = logRowCache_;
    const float totalH = logRowCacheTotalH_;

    const float top = ui_.BeginScroll("logs-scroll", view, totalH);

    float ly = top + 4;

    for (size_t i = 0; i < rows.size(); ++i) {

        const LogRowCache& row = rows[i];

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

bool Shell::DrawCloseButton(const std::string& id, nui::Rect r, float iconInset) {
    const bool hover = r.In(input_.mx, input_.my);
    const bool held = ui_.Held(id) && hover;
    const float k = ui_.Animate("hv-" + id, hover ? 1.0f : 0.0f);
    const float p = ui_.Animate("ps-" + id, held ? 1.0f : 0.0f, 32.0f);
    nui::Rect box{r.x, r.y - k + 2.0f * p, r.w, r.h};
    if (k > 0.01f) gfx_.Fill(box, nui::WithAlpha(theme_.hover, k));
    nui::DrawIcon(gfx_, nui::Icon::Close, box.Deflate(iconInset), nui::Mix(theme_.muted, theme_.text, k), 1.6f);
    return ui_.ClickArea(id, r);
}

void Shell::DrawTasks(nui::Rect content) {
    if (tasks_.empty()) return;
    const int count = std::min<int>(5, static_cast<int>(tasks_.size()));
    const float rowH = 56;
    const float panelH = 34 + rowH * static_cast<float>(count) + 8;
    nui::Rect panel{content.Right() - 360, content.Bottom() - panelH - 16, 344, panelH};
    gfx_.Fill(panel, SolidSurface(theme_.panel));
    gfx_.Frame(panel, theme_.lineStrong);
    gfx_.Text8("下载任务", nui::Rect{panel.x + 14, panel.y + 8, 160, 18}, theme_.muted2, 8.5f, 0,
               false, false, true);
    // 右上角叉号：关掉任务面板（未完成的请求取消，已完成的直接移除）
    const nui::Rect closeBtn{panel.Right() - 30, panel.y + 5, 22, 22};
    if (DrawCloseButton("tasks-clear", closeBtn, 5.0f)) {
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
    gfx_.Fill(box, SolidSurface(theme_.panel));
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
    gfx_.Fill(box, SolidSurface(theme_.panel));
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
        std::string("GLASS  blur ") + (glassBackdropUsed_ ? "on  " : "off ") + std::to_string(glassBlurPx_) +
            "px  compute " + std::to_string(static_cast<int>(glassBlurMs_ + 0.5)) + " ms" +
            (glassFallbackLogged_ ? "  FALLBACK" : ""),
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


// ------------------------------------------------------------------ 首次启动协议弹层

void Shell::DrawAgreementModal(nui::Rect full) {
    struct Section {
        const char* title;
        const char* body;
    };
    static const Section sections[] = {
        {"一、协议适用",
         "Voxel Launcher 2 由 zhl2010 维护，采用 GNU General Public License v3.0 或更新版本（GPL-3.0-or-later）。本弹层用于告知许可与使用须知；继续使用即表示你已阅读 LICENSE 与 NOTICE.md 中的许可说明。GPL 赋予你的权利不因本提示而减少；如不同意，请选择“不同意并退出”。"},
        {"二、自由使用与商业使用",
         "在遵守 GPL 的前提下，你可以将本软件用于个人、学习、研究、公益或商业等任何目的，也可以研究、修改和分发本软件。商业使用无需向作者另行购买授权，但分发时仍须履行 GPL 规定的义务。"},
        {"三、分发与源码义务",
         "分发本软件、修改版或衍生作品时，必须提供对应的完整源码或 GPL 要求的源码获取方式，附带 GPL 许可证文本，保留版权与许可声明，标注自己修改过的文件，并确保衍生作品整体继续按 GPL 授权；不得附加限制接收者行使 GPL 权利的条款。"},
        {"四、非官方声明与第三方规则",
         "本软件是非官方 Minecraft 启动器，与 Mojang Studios、Microsoft 没有关联、合作或背书关系；Minecraft 是 Mojang Studios 的商标。下载、登录、安装模组或整合包以及启动游戏时，你还需要遵守游戏官方用户协议、第三方资源许可及适用法律。"},
        {"五、账户与本地数据",
         "离线账户的自定义皮肤仅保存在本机，只对离线账户生效。Microsoft 正版登录使用微软官方设备码流程，启动器不接触或保存你的微软密码；登录令牌、配置、皮肤与日志等数据保存在本机用户数据目录中，退出账户会清除本地登录凭据。"},
        {"六、使用风险",
         "请从官方仓库或可信来源获取本软件，并自行判断第三方整合包、模组、光影、镜像源与服务器内容的安全性；下载、安装、管理或启动第三方内容前，请自行核实其许可证与安全性。"},
        {"七、无担保与责任限制",
         "本软件按“现状”提供，不附带任何明示或默示的担保，包括适销性、特定用途适用性及不侵权担保。GPLv3 第 15、16 条对担保免责与责任限制作出规定，完整内容以随软件分发的 LICENSE 为准。"},
        {"八、许可文本的效力",
         "本弹层与 NOTICE.md 是便于理解的说明，不构成对 GPL 的修改或替代。若本说明与 LICENSE 中的 GPL 条款存在冲突，以 GPL 条款为准；你可以选择遵守 GNU GPL v3 或任何更新版本的条款。"},
    };

    // 全窗遮罩：只压暗背景，不替换底层内容，保证是“弹出协议”而不是切到新页面。
    gfx_.Fill(full, nui::Color{0.025f, 0.03f, 0.04f, theme_.dark ? 0.72f : 0.58f});
    const float cardW = std::min(820.0f, full.w - 72.0f);
    const float cardH = std::min(650.0f, full.h - 52.0f);
    nui::Rect card{(full.w - cardW) * 0.5f, (full.h - cardH) * 0.5f, cardW, cardH};
    // 协议正文必须清晰可读：玻璃主题下 theme_.panel 可能是半透明的，这里强制使用不透明实底，
    // 避免底层首页/侧栏文字透出来与条款叠在一起（遮罩只负责压暗背景）。
    nui::Color modalSurface = theme_.panel;
    modalSurface.a = 1.0f;
    gfx_.Fill(card, modalSurface);
    gfx_.Frame(card, theme_.lineStrong);

    // 标题区
    gfx_.Fill(nui::Rect{card.x + 24, card.y + 22, 4, 38}, theme_.accent);
    gfx_.Text8("用户协议与使用须知", nui::Rect{card.x + 40, card.y + 18, card.w - 80, 32},
               theme_.text, 19.0f, 0, true);
    gfx_.Text8("首次启动请阅读以下条款；点击“同意并继续”后进入启动器。",
               nui::Rect{card.x + 40, card.y + 51, card.w - 80, 16}, theme_.muted, 9.5f);
    gfx_.HLine(card.x + 24, card.Right() - 24, card.y + 80, theme_.line);

    const float footerH = 64.0f;
    nui::Rect view{card.x + 24, card.y + 88, card.w - 48, card.h - 88 - footerH};
    const float textW = std::max(120.0f, view.w - 24.0f);
    const int sectionCount = static_cast<int>(sizeof(sections) / sizeof(sections[0]));
    float contentH = 4.0f;
    for (int i = 0; i < sectionCount; ++i) {
        const float bodyH = gfx_.MeasureWrapped8(sections[i].body, textW, 9.8f);
        contentH += 22.0f + bodyH + 14.0f;
    }
    const float startY = ui_.BeginScroll("agreement-scroll", view, contentH);
    float textY = startY + 2.0f;
    for (int i = 0; i < sectionCount; ++i) {
        gfx_.Text8(sections[i].title, nui::Rect{view.x + 2, textY, textW, 18}, theme_.text, 11.5f, 0,
                   true);
        textY += 22.0f;
        const float bodyH = gfx_.MeasureWrapped8(sections[i].body, textW, 9.8f);
        gfx_.Text8(sections[i].body, nui::Rect{view.x + 2, textY, textW, bodyH + 4.0f},
                   theme_.textSoft, 9.8f, 0, false, true);
        textY += bodyH + 14.0f;
    }
    ui_.EndScroll();

    // 页脚：说明 + 两个明确选择
    const float footerY = card.Bottom() - footerH;
    gfx_.HLine(card.x + 24, card.Right() - 24, footerY, theme_.line);
    gfx_.Text8("滚轮可查看全部条款 · 同意状态仅保存在本机设置中",
               nui::Rect{card.x + 24, footerY + 14, card.w - 24 * 2 - 300, 34}, theme_.muted2, 8.5f,
               0, false, true);
    const float btnH = 34.0f;
    const float btnY = footerY + (footerH - btnH) * 0.5f;
    nui::Rect declineRect{card.Right() - 24 - 140 - 10 - 132, btnY, 132, btnH};
    nui::Rect agreeRect{card.Right() - 24 - 140, btnY, 140, btnH};
    const bool declined =
        ui_.GhostButton("agreement-decline", declineRect, "不同意并退出");
    const bool agreed = ui_.Primary("agreement-agree", agreeRect, "同意并继续");
    if (agreed) {
        agreementAccepted_ = true;
        SaveSetting("agreementAccepted", true);
        ShowToast("已同意用户协议");
    } else if (declined) {
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

// ------------------------------------------------------------------ 版本图标选择器

void Shell::ApplyVersionIcon(const std::string& versionId, const std::string& iconKey) {
    if (versionId.empty()) return;
    // 传给 versions_rename 的 icon 字段：空串表示恢复自动默认（普通版本草方块、加载器版本对应图）
    api_->Call("versions_rename", Json{{"versionId", versionId}, {"icon", iconKey}},
               [this, versionId, iconKey](bool ok, const Json& data, const std::string& error) {
        if (!ok) {
            ShowToast(error, true);
            return;
        }
        for (auto& row : versions_) {
            if (row.id == versionId) row.icon = iconKey;
        }
        iconPickerVersion_.clear();
        ShowToast(iconKey.empty() ? "已恢复默认图标" : "图标已更新");
        RefreshVersions(false);
        Invalidate();
    });
}

void Shell::DrawIconPicker(nui::Rect content) {
    struct Choice { const char* key; const char* label; int res; };
    const Choice choices[] = {
        {"images/grass", "草方块", 108}, {"images/dirt", "泥土", 109},
        {"images/cobblestone", "圆石", 110}, {"images/coal-ore", "煤矿石", 111},
        {"images/iron-ore", "铁矿石", 112}, {"images/diamond-ore", "钻石矿石", 113},
        {"images/copper-ore", "铜矿石", 114}, {"images/iron-block", "铁块", 115},
        {"images/gold-block", "金块", 116}, {"images/lapis-block", "青金石块", 117},
        {"images/emerald-block", "绿宝石块", 118}, {"images/ice", "冰", 119},
        {"images/netherite-block", "下界合金块", 120}, {"images/forge", "Forge", 121},
        {"images/neoforge", "NeoForge", 122}, {"images/fabric", "Fabric", 123},
        {"images/quilt", "Quilt", 124}, {"images/liteloader", "LiteLoader", 125},
    };
    const int total = static_cast<int>(sizeof(choices) / sizeof(choices[0]));
    // 模态遮罩 + 面板
    gfx_.Fill(content, nui::Color{0.05f, 0.06f, 0.055f, theme_.dark ? 0.62f : 0.45f});
    if (ui_.ClickArea("icon-picker-mask", content)) {
        iconPickerVersion_.clear();
        return;
    }
    const float cols = 6.0f;
    const float gap = 10.0f;
    const float cellW = 72.0f;
    const float cellH = 78.0f;
    const int rows = (total + 5) / 6;
    const float w = cols * cellW + (cols - 1) * gap + 36.0f;
    const float h = static_cast<float>(rows) * cellH + (rows - 1) * gap + 122.0f;
    nui::Rect card{content.x + (content.w - w) / 2, content.y + (content.h - h) / 2, w, h};
    gfx_.Fill(card, SolidSurface(theme_.panel));
    gfx_.Frame(card, theme_.lineStrong);
    gfx_.Text8("选择版本图标", nui::Rect{card.x + 18, card.y + 12, 260, 22}, theme_.text, 13.0f, 0, true);
    const nui::Rect close{card.Right() - 38, card.y + 10, 26, 26};
    if (DrawCloseButton("icon-picker-close", close)) {
        iconPickerVersion_.clear();
        return;
    }
    const std::string targetId = iconPickerVersion_;
    const std::string currentIcon = [&]() {
        for (const auto& row : versions_) {
            if (row.id == targetId) return row.icon;
        }
        return std::string();
    }();
    std::string pickedKey;
    bool pickedDefault = false;
    const float gridX = card.x + 18.0f;
    const float gridY = card.y + 50.0f;
    for (int i = 0; i < total; ++i) {
        const int col = i % 6, row = i / 6;
        nui::Rect cell{gridX + static_cast<float>(col) * (cellW + gap),
                       gridY + static_cast<float>(row) * (cellH + gap), cellW, cellH};
        const bool selected = currentIcon == choices[i].key;
        const bool hover = cell.In(input_.mx, input_.my);
        const std::string iconId = "icon-choice-" + std::to_string(i);
        const float k = ui_.Animate("hv-" + iconId, hover ? 1.0f : 0.0f);
        const float p = ui_.Animate("ps-" + iconId, ui_.Held(iconId) && hover ? 1.0f : 0.0f, 32.0f);
        nui::Rect drawCell{cell.x, cell.y - k + 2.0f * p, cell.w, cell.h};
        nui::Color cellFill = selected ? theme_.selected : nui::Mix(theme_.panelSoft, theme_.hover, k);
        gfx_.Fill(drawCell, cellFill);
        gfx_.Frame(drawCell, selected ? theme_.accent : nui::Mix(theme_.line, theme_.lineStrong, k));
        if (ID2D1Bitmap* bmp = gfx_.ResourceImage(choices[i].res)) {
            nui::Rect box{drawCell.x + 13, drawCell.y + 5, 46, 46};
            const D2D1_SIZE_F bs = bmp->GetSize();
            if (bs.width > 0 && bs.height > 0) {
                const float k = std::min(box.w / bs.width, box.h / bs.height);
                const float bw = bs.width * k, bh = bs.height * k;
                box = nui::Rect{box.x + (box.w - bw) / 2, box.y + (box.h - bh) / 2, bw, bh};
            }
            gfx_.Image(bmp, box);
        }
        gfx_.Text8(choices[i].label, nui::Rect{drawCell.x + 2, drawCell.y + 55, drawCell.w - 4, 18},
                   selected ? theme_.text : nui::Mix(theme_.textSoft, theme_.text, k), 9.0f, 1, selected);
        if (ui_.ClickArea(iconId, cell)) {
            pickedKey = choices[i].key;
        }
    }
    float footerY = gridY + static_cast<float>(rows) * cellH + static_cast<float>(rows - 1) * gap + 12.0f;
    if (ui_.GhostButton("icon-picker-default", nui::Rect{gridX, footerY, 132, 30},
                        currentIcon.empty() ? "当前：自动默认" : "恢复自动默认")) {
        pickedDefault = true;
    }
    if (ui_.GhostButton("icon-picker-upload", nui::Rect{gridX + 142, footerY, 130, 30}, "上传自定义 PNG")) {
        iconPickerVersion_.clear();
        api_->Call("versions_set_icon", Json{{"versionId", targetId}},
                   [this](bool ok, const Json& data, const std::string& error) {
            if (!ok) {
                ShowToast(error, true);
                return;
            }
            if (JBool(data, "cancelled")) return;
            ShowToast("图标已更新");
            RefreshVersions(false);
        });
        return;
    }
    gfx_.Text8("未选择时：普通版本为草方块，加载器版本为对应加载器图标",
               nui::Rect{gridX, footerY + 36, w - 36, 18}, theme_.muted2, 8.5f);
    if (pickedDefault) {
        ApplyVersionIcon(targetId, "");
    } else if (!pickedKey.empty()) {
        ApplyVersionIcon(targetId, pickedKey);
    }
}


void Shell::DrawLoaderVersionPicker(nui::Rect content) {
    const LoaderRow* loader = SelectedLoader();
    if (!loader) { loaderVersionPickerOpen_ = false; return; }
    gfx_.Fill(content, nui::Color{0.05f, 0.06f, 0.055f, theme_.dark ? 0.62f : 0.45f});
    const float w = std::min(440.0f, content.w - 60.0f);
    const float h = std::min(480.0f, content.h - 48.0f);
    nui::Rect card{content.x + (content.w - w) / 2, content.y + (content.h - h) / 2, w, h};
    bool closeByMask = false;
    const nui::Rect strips[] = {
        nui::Rect{content.x, content.y, content.w, card.y - content.y},
        nui::Rect{content.x, card.Bottom(), content.w, content.Bottom() - card.Bottom()},
        nui::Rect{content.x, card.y, card.x - content.x, card.h},
        nui::Rect{card.Right(), card.y, content.Right() - card.Right(), card.h},
    };
    for (int i = 0; i < 4; ++i) {
        if (strips[i].w > 0 && strips[i].h > 0 && ui_.ClickArea("lver-mask-" + std::to_string(i), strips[i])) closeByMask = true;
    }
    if (closeByMask) { loaderVersionPickerOpen_ = false; return; }
    gfx_.Fill(card, SolidSurface(theme_.panel));
    gfx_.Frame(card, theme_.lineStrong);
    gfx_.Text8("选择 " + loader->label + " 版本", nui::Rect{card.x + 18, card.y + 12, w - 80, 24},
               theme_.text, 13.0f, 0, true);
    const nui::Rect close{card.Right() - 40, card.y + 10, 28, 28};
    if (DrawCloseButton("lver-close", close, 8.0f)) { loaderVersionPickerOpen_ = false; return; }
    gfx_.Text8("未选择时默认使用最新稳定版", nui::Rect{card.x + 18, card.y + 36, w - 36, 16},
               theme_.muted2, 8.5f);
    nui::Rect view{card.x + 12, card.y + 58, w - 24, h - 70};
    const float rowH = 32.0f;
    const int count = 1 + static_cast<int>(loader->versions.size());
    const float top = ui_.BeginScroll("loader-version-list", view, rowH * static_cast<float>(count) + 4);
    std::string picked;
    bool pickedDefault = false;
    bool hasPick = false;
    for (int i = 0; i < count; ++i) {
        nui::Rect r{view.x, top + rowH * static_cast<float>(i), view.w - 8, rowH};
        const bool isDefault = i == 0;
        const std::string versionText = isDefault ? (loader->version.empty() ? std::string("最新版") : loader->version) : loader->versions[static_cast<size_t>(i - 1)];
        const bool selected = isDefault ? selectedLoaderVersion_.empty() : (!selectedLoaderVersion_.empty() && loader->versions[static_cast<size_t>(i - 1)] == selectedLoaderVersion_);
        const bool hover = r.In(input_.mx, input_.my);
        const std::string lvId = "lver-item-" + std::to_string(i);
        const float k = ui_.Animate("hv-" + lvId, hover ? 1.0f : 0.0f);
        const float p = ui_.Animate("ps-" + lvId, ui_.Held(lvId) && hover ? 1.0f : 0.0f, 32.0f);
        nui::Rect drawR{r.x, r.y - k + 2.0f * p, r.w, r.h};
        if (selected) gfx_.Fill(drawR, theme_.selected);
        else if (k > 0.01f) gfx_.Fill(drawR, nui::WithAlpha(theme_.hover, k));
        if (i > 0) gfx_.HLine(r.x, r.Right(), r.y, theme_.line);
        gfx_.Text8(isDefault ? "默认（最新版）  " + versionText : versionText,
                   nui::Rect{drawR.x + 10, drawR.y, drawR.w - 20, drawR.h}, selected ? theme_.text : nui::Mix(theme_.textSoft, theme_.text, k),
                   10.5f, 0, selected);
        if (selected) {
            nui::DrawIcon(gfx_, nui::Icon::Check, nui::Rect{drawR.Right() - 24, drawR.y + 9, 14, 14},
                          theme_.accent, 1.8f);
        }
        if (ui_.ClickArea(lvId, r)) {
            if (isDefault) pickedDefault = true;
            else { picked = versionText; }
            hasPick = true;
        }
    }
    ui_.EndScroll();
    if (hasPick) {
        selectedLoaderVersion_ = pickedDefault ? std::string() : picked;
        loaderVersionPickerOpen_ = false;
    }
}


void Shell::DrawModPicker(nui::Rect content) {
    if (!modPickerOpen_) return;
    gfx_.Fill(content, nui::Color{0.05f, 0.06f, 0.055f, theme_.dark ? 0.62f : 0.45f});
    const float w = std::min(720.0f, content.w - 70.0f);
    const float h = std::min(580.0f, content.h - 48.0f);
    nui::Rect card{content.x + (content.w - w) / 2, content.y + (content.h - h) / 2, w, h};
    bool maskClick = false;
    const nui::Rect strips[] = {
        nui::Rect{content.x, content.y, content.w, card.y - content.y},
        nui::Rect{content.x, card.Bottom(), content.w, content.Bottom() - card.Bottom()},
        nui::Rect{content.x, card.y, card.x - content.x, card.h},
        nui::Rect{card.Right(), card.y, content.Right() - card.Right(), card.h},
    };
    for (int i = 0; i < 4; ++i) {
        if (strips[i].w > 0 && strips[i].h > 0 && ui_.ClickArea("modpk-mask-" + std::to_string(i), strips[i])) maskClick = true;
    }
    if (maskClick) {
        modPickerOpen_ = false;
        modDepsConfirm_ = false;
        modPickerBack_.clear();
        ++modPickerRequest_;
        return;
    }
    gfx_.Fill(card, SolidSurface(theme_.panel));
    gfx_.Frame(card, theme_.lineStrong);
    int action = 0;
    SearchRow jumpRow;
    bool jumpRequested = false;
    const bool hasBack = !modPickerBack_.empty();
    if (hasBack &&
        ui_.GhostButton("modpk-back", nui::Rect{card.x + 18, card.y + 10, 68, 28}, "‹ 返回", false, nui::Icon::None, 9.5f)) {
        action = 1002;
    }
    const float titleX = hasBack ? card.x + 96 : card.x + 18;
    gfx_.Text8("选择 " + modPickerTitle_ + " 版本", nui::Rect{titleX, card.y + 12, card.Right() - 48 - titleX, 24},
               theme_.text, 13.0f, 0, true);
    const nui::Rect close{card.Right() - 40, card.y + 10, 28, 28};
    if (DrawCloseButton("modpk-close", close, 8.0f)) {
        modPickerOpen_ = false;
        modDepsConfirm_ = false;
        modPickerBack_.clear();
        ++modPickerRequest_;
        return;
    }
    if (!modPickerLoadingProject_.empty()) {
        gfx_.Text8("正在获取可用版本…", nui::Rect{card.x + 18, card.y + 70, w - 36, 24}, theme_.muted, 10.5f);
        if (action == 1002) {
            const SearchRow parent = modPickerBack_.back();
            modPickerBack_.pop_back();
            OpenModVersions(parent, true);
        }
        return;
    }
    if (modVersions_.empty()) {
        gfx_.Text8("没有找到适配当前筛选的版本", nui::Rect{card.x + 18, card.y + 70, w - 36, 24}, theme_.muted, 10.5f);
        if (ui_.GhostButton("modpk-cancel-empty", nui::Rect{card.Right() - 110, card.Bottom() - 44, 92, 30}, "关闭")) {
            modPickerOpen_ = false;
            modPickerBack_.clear();
            ++modPickerRequest_;
        }
        if (action == 1002) {
            const SearchRow parent = modPickerBack_.back();
            modPickerBack_.pop_back();
            OpenModVersions(parent, true);
        }
        return;
    }
    const ModVersionRow* selected = nullptr;
    for (const auto& v : modVersions_) {
        if (v.id == modSelectedVersion_) { selected = &v; break; }
    }
    if (!selected) selected = &modVersions_.front();
    auto depName = [](const Json& d) {
        std::string name = JStr(d, "projectName");
        if (name.empty()) name = JStr(d, "projectId");
        if (name.empty()) name = JStr(d, "versionId");
        return name.empty() ? std::string("未知前置模组") : name;
    };
    std::vector<const Json*> requiredDeps;   // 只包含尚未满足的必需前置
    std::vector<const Json*> satisfiedDeps;  // 已安装（按 jar 内真实 modId 判断）的必需前置
    std::vector<const Json*> optionalDeps;
    std::vector<const Json*> incompatibleDeps;
    if (selected->dependencies.is_array()) {
        for (const auto& d : selected->dependencies) {
            if (!d.is_object()) continue;
            const std::string depType = JStr(d, "dependencyType");
            if (depType == "required") {
                if (JBool(d, "installed", false)) satisfiedDeps.push_back(&d);
                else requiredDeps.push_back(&d);
            } else if (depType == "optional") optionalDeps.push_back(&d);
            else if (depType == "incompatible") incompatibleDeps.push_back(&d);
        }
    }
    {
        // 版本列表
        gfx_.Text8("版本（默认最新版）：", nui::Rect{card.x + 18, card.y + 36, w - 36, 16}, theme_.muted2, 8.5f);
        nui::Rect listView{card.x + 14, card.y + 54, w - 28, 200.0f};
        const float rowH = 42.0f;
        const float top = ui_.BeginScroll("modpk-list", listView, rowH * static_cast<float>(modVersions_.size()) + 4);
        for (size_t i = 0; i < modVersions_.size(); ++i) {
            const ModVersionRow& v = modVersions_[i];
            nui::Rect r{listView.x, top + rowH * static_cast<float>(i), listView.w - 8, rowH - 2};
            const bool sel = v.id == selected->id;
            const bool hov = r.In(input_.mx, input_.my);
            const std::string mvId = "modpk-ver-" + std::to_string(i);
            const float mk = ui_.Animate("hv-" + mvId, hov ? 1.0f : 0.0f);
            const float mp = ui_.Animate("ps-" + mvId, ui_.Held(mvId) && hov ? 1.0f : 0.0f, 32.0f);
            nui::Rect drawR{r.x, r.y - mk + 2.0f * mp, r.w, r.h};
            if (sel) gfx_.Fill(drawR, theme_.selected);
            else if (mk > 0.01f) gfx_.Fill(drawR, nui::WithAlpha(theme_.hover, mk));
            if (i > 0) gfx_.HLine(r.x, r.Right(), r.y, theme_.line);
            gfx_.Text8(v.versionNumber.empty() ? v.name : v.versionNumber,
                       nui::Rect{drawR.x + 10, drawR.y + 5, drawR.w - 260, 16}, theme_.text, 10.5f, 0, true);
            std::string meta = "MC " + v.gameVersions + " · " + v.loaders;
            if (!v.datePublished.empty()) meta += " · " + v.datePublished.substr(0, 10);
            gfx_.Text8(meta, nui::Rect{drawR.x + 10, drawR.y + 22, drawR.w - 260, 14}, theme_.muted, 8.5f);
            if (i == 0) gfx_.Text8("最新", nui::Rect{drawR.Right() - 48, drawR.y + 5, 38, 16}, theme_.accent, 8.5f, 2);
            if (sel) nui::DrawIcon(gfx_, nui::Icon::Check, nui::Rect{drawR.Right() - 30, drawR.y + 13, 14, 14},
                                   theme_.accent, 1.8f);
            if (ui_.ClickArea(mvId, r)) action = static_cast<int>(i) + 1;
        }
        ui_.EndScroll();
        // 已选版本信息 + 依赖列表
        float infoY = card.y + 264.0f;
        gfx_.HLine(card.x + 18, card.Right() - 18, infoY, theme_.line);
        infoY += 10;
        gfx_.Text8("已选版本：" + (selected->versionNumber.empty() ? selected->name : selected->versionNumber),
                   nui::Rect{card.x + 18, infoY, w - 36, 20}, theme_.text, 11.0f, 0, true);
        infoY += 24;
        if (!requiredDeps.empty()) {
            gfx_.Text8("这个版本缺少以下必需前置（不会自动安装，点击右侧「跳转」前往安装）：",
                       nui::Rect{card.x + 18, infoY, w - 36, 18}, theme_.textSoft, 10.0f, 0, true);
            infoY += 22;
            size_t shownRequired = 0;
            for (size_t di = 0; di < requiredDeps.size(); ++di) {
                if (infoY > card.Bottom() - 100) break;
                const Json* dep = requiredDeps[di];
                ui_.Dot(card.x + 25, infoY + 9, 3.0f, theme_.accent);
                gfx_.Text8(depName(*dep), nui::Rect{card.x + 36, infoY, w - 160, 20}, theme_.text, 10.0f, 0, true);
                const std::string depProject = JStr(*dep, "projectId");
                if (!depProject.empty()) {
                    if (ui_.MiniButton("modpk-dep-jump-" + std::to_string(di),
                                       nui::Rect{card.Right() - 100, infoY, 76, 20}, "跳转 ›", false, 1.0f, 9.0f)) {
                        jumpRow = SearchRow{};
                        jumpRow.projectId = depProject;
                        jumpRow.slug = JStr(*dep, "projectSlug");
                        jumpRow.title = JStr(*dep, "projectName");
                        if (jumpRow.title.empty()) jumpRow.title = jumpRow.slug.empty() ? depProject : jumpRow.slug;
                        jumpRow.projectType = "mod";
                        jumpRow.source = modPickerRow_.source.empty() ? std::string("modrinth") : modPickerRow_.source;
                        jumpRequested = true;
                    }
                } else {
                    gfx_.Text8("版本依赖", nui::Rect{card.Right() - 100, infoY, 76, 20}, theme_.muted, 8.5f, 2);
                }
                ++shownRequired;
                infoY += 24;
            }
            if (shownRequired < requiredDeps.size()) {
                gfx_.Text8("还有 " + std::to_string(requiredDeps.size() - shownRequired) +
                               " 个必需前置未显示，请选择更合适的游戏版本/加载器或先安装这些前置。",
                           nui::Rect{card.x + 18, infoY, w - 36, 16}, theme_.muted, 8.5f);
                infoY += 18;
            }
        } else {
            gfx_.Text8("这个版本没有缺少的必需前置，可以直接安装。", nui::Rect{card.x + 18, infoY, w - 36, 18},
                       theme_.muted, 9.5f);
            infoY += 20;
        }
        if (!satisfiedDeps.empty() && infoY <= card.Bottom() - 96) {
            std::string note = "已安装、无需重复安装的前置：";
            for (size_t di = 0; di < satisfiedDeps.size(); ++di) {
                note += (di ? "、" : "") + depName(*satisfiedDeps[di]);
            }
            gfx_.Text8(note, nui::Rect{card.x + 18, infoY, w - 36, 16}, theme_.muted, 8.5f);
            infoY += 18;
        }
        if (!optionalDeps.empty() && infoY <= card.Bottom() - 96) {
            std::string note = "可选前置（不会自动安装）：";
            for (size_t di = 0; di < optionalDeps.size(); ++di) {
                note += (di ? "、" : "") + depName(*optionalDeps[di]);
            }
            gfx_.Text8(note, nui::Rect{card.x + 18, infoY, w - 36, 16}, theme_.muted2, 8.5f);
            infoY += 18;
        }
        if (!incompatibleDeps.empty() && infoY <= card.Bottom() - 96) {
            std::string note = "不兼容项（请勿同时安装）：";
            for (size_t di = 0; di < incompatibleDeps.size(); ++di) {
                note += (di ? "、" : "") + depName(*incompatibleDeps[di]);
            }
            gfx_.Text8(note, nui::Rect{card.x + 18, infoY, w - 36, 16}, theme_.danger, 8.5f);
        }
        const bool blockedByDeps = !requiredDeps.empty();
        if (!blockedByDeps &&
            ui_.Primary("modpk-install", nui::Rect{card.Right() - 206, card.Bottom() - 44, 188, 32}, "安装")) {
            action = 1000;
        }
        if (blockedByDeps) {
            ui_.Primary("modpk-install-blocked", nui::Rect{card.Right() - 206, card.Bottom() - 44, 188, 32},
                        "请先安装缺少的前置", true);
        }
        if (ui_.GhostButton("modpk-cancel", nui::Rect{card.Right() - 282, card.Bottom() - 44, 82, 32}, "取消")) {
            action = 1001;
        }
    }
    if (action >= 1 && action <= static_cast<int>(modVersions_.size())) {
        modSelectedVersion_ = modVersions_[static_cast<size_t>(action - 1)].id;
        modDepsConfirm_ = false;
    } else if (action == 1000) {
        StartModInstall();
    } else if (action == 1001) {
        modPickerOpen_ = false;
        modDepsConfirm_ = false;
        modPickerBack_.clear();
        ++modPickerRequest_;
    } else if (action == 1002) {
        const SearchRow parent = modPickerBack_.back();
        modPickerBack_.pop_back();
        OpenModVersions(parent, true);
    }
    if (jumpRequested) {
        modPickerBack_.push_back(modPickerRow_);
        OpenModVersions(jumpRow, true);
    }
}


// ------------------------------------------------------------------ 实例内容管理弹层（模组 / 资源包 / 光影）

void Shell::DrawContentManager(nui::Rect content) {
    if (!contentManagerOpen_) return;
    gfx_.Fill(content, nui::Color{0.05f, 0.06f, 0.055f, theme_.dark ? 0.62f : 0.45f});
    const float w = std::min(920.0f, content.w - 80.0f);
    const float h = std::min(620.0f, content.h - 48.0f);
    nui::Rect card{content.x + (content.w - w) / 2, content.y + (content.h - h) / 2, w, h};
    bool maskClick = false;
    const nui::Rect strips[] = {
        nui::Rect{content.x, content.y, content.w, card.y - content.y},
        nui::Rect{content.x, card.Bottom(), content.w, content.Bottom() - card.Bottom()},
        nui::Rect{content.x, card.y, card.x - content.x, card.h},
        nui::Rect{card.Right(), card.y, content.Right() - card.Right(), card.h},
    };
    for (int i = 0; i < 4; ++i) {
        if (strips[i].w > 0 && strips[i].h > 0 && ui_.ClickArea("cm-mask-" + std::to_string(i), strips[i])) maskClick = true;
    }
    if (maskClick) { contentManagerOpen_ = false; ++managedContentRequest_; return; }
    gfx_.Fill(card, SolidSurface(theme_.panel));
    gfx_.Frame(card, theme_.lineStrong);

    const char* tabLabels[] = {"模组", "资源包", "光影包"};
    const char* tabKeys[] = {"mod", "resourcepack", "shader"};
    const int activeTab = contentManagerTab_ == "resourcepack" ? 1 : (contentManagerTab_ == "shader" ? 2 : 0);
    const std::string title = std::string(tabLabels[activeTab]) + "管理 · " + contentManagerVersion_;
    gfx_.Text8(title, nui::Rect{card.x + 20, card.y + 12, w - 84, 24}, theme_.text, 14.0f, 0, true);
    gfx_.Text8("仅管理这个已安装实例里的文件：可单独启用、禁用或删除，不影响下载页搜索。",
               nui::Rect{card.x + 20, card.y + 38, w - 84, 16}, theme_.muted, 9.0f);
    const nui::Rect close{card.Right() - 40, card.y + 10, 28, 28};
    if (DrawCloseButton("cm-close", close, 8.0f)) { contentManagerOpen_ = false; ++managedContentRequest_; return; }

    // 类型标签：默认模组，也可切到资源包/光影包管理该实例的对应文件
    float tabX = card.x + 20;
    for (int i = 0; i < 3; ++i) {
        nui::Rect tab{tabX, card.y + 62, 92, 30};
        if (ui_.Tab(std::string("cm-tab-") + tabKeys[i], tab, tabLabels[i], i == activeTab)) {
            if (i != activeTab) {
                contentManagerTab_ = tabKeys[i];
                managedContent_.clear();
                managedContentLoading_ = true;
                RefreshManagedContent();
            }
        }
        tabX += 100;
    }
    gfx_.Text8(managedContentLoading_ ? "读取中…" : std::to_string(managedContent_.size()) + " 个文件",
               nui::Rect{card.Right() - 160, card.y + 68, 140, 18}, theme_.muted2, 9.0f, 2, false, false, true);
    gfx_.HLine(card.x + 20, card.Right() - 20, card.y + 100, theme_.line);

    nui::Rect view{card.x + 18, card.y + 110, card.w - 36, card.h - 128};
    if (managedContentLoading_ && managedContent_.empty()) {
        gfx_.Text8("正在读取该实例已安装的" + std::string(tabLabels[activeTab]) + "…",
                   nui::Rect{view.x + 8, view.y + 10, view.w - 16, 20}, theme_.muted, 10.0f);
        return;
    }
    if (managedContent_.empty()) {
        gfx_.Text8("这个实例还没有安装任何" + std::string(tabLabels[activeTab]),
                   nui::Rect{view.x + 8, view.y + 10, view.w - 16, 20}, theme_.muted, 10.0f);
        gfx_.Text8("去「下载」页搜索并安装后，会出现在这里统一管理。",
                   nui::Rect{view.x + 8, view.y + 32, view.w - 16, 18}, theme_.muted2, 9.0f);
        return;
    }

    constexpr int kCols = 2;
    const float gap = 12.0f;
    const float cellW = (view.w - 12.0f - gap) / static_cast<float>(kCols);
    const float cellH = 86.0f;
    const float stepY = cellH + 10.0f;
    const int rows = (static_cast<int>(managedContent_.size()) + kCols - 1) / kCols;
    const float top = ui_.BeginScroll("content-manager-list", view, stepY * static_cast<float>(rows) + 4.0f);
    int toggleIndex = -1;
    int removeIndex = -1;
    for (size_t i = 0; i < managedContent_.size(); ++i) {
        const ContentRow& row = managedContent_[i];
        const int col = static_cast<int>(i) % kCols;
        const int gridRow = static_cast<int>(i) / kCols;
        nui::Rect r{view.x + static_cast<float>(col) * (cellW + gap), top + static_cast<float>(gridRow) * stepY, cellW, cellH};
        const bool hover = r.In(input_.mx, input_.my);
        const float cmK = ui_.Animate("cm-hover-" + std::to_string(i), hover ? 1.0f : 0.0f);
        gfx_.Fill(r, nui::Mix(theme_.panelSoft, theme_.hover, cmK));
        gfx_.Frame(r, nui::Mix(theme_.line, theme_.lineStrong, cmK));
        if (row.enabled) gfx_.Fill(nui::Rect{r.x, r.y + 1, 3, r.h - 2}, theme_.accent);
        gfx_.Text8(row.fileName, nui::Rect{r.x + 13, r.y + 8, r.w - 26, 19},
                   row.enabled ? theme_.text : theme_.muted, 11.0f, 0, true);
        std::string meta = row.scope == "shared" ? "公共目录" : "实例目录";
        if (!row.loader.empty()) meta += " · " + LoaderLabel(row.loader);
        meta += " · " + FormatBytes(row.size);
        if (!row.enabled) meta += " · 已禁用";
        gfx_.Text8(meta, nui::Rect{r.x + 13, r.y + 28, r.w - 26, 15}, theme_.muted, 8.5f);
        const float hovK = ui_.Animate("cm-act-" + std::to_string(i), hover ? 1.0f : 0.55f, 20.0f);
        if (ui_.MiniButton("cm-toggle-" + std::to_string(i), nui::Rect{r.x + 13, r.y + 51, 74, 26},
                           row.enabled ? "禁用" : "启用", false, hovK, 9.5f)) {
            toggleIndex = static_cast<int>(i);
        }
        if (ui_.MiniButton("cm-remove-" + std::to_string(i), nui::Rect{r.x + 95, r.y + 51, 64, 26},
                           "删除", true, hovK, 9.5f)) {
            removeIndex = static_cast<int>(i);
        }
    }
    ui_.EndScroll();
    if (toggleIndex >= 0 && toggleIndex < static_cast<int>(managedContent_.size())) {
        const ContentRow row = managedContent_[static_cast<size_t>(toggleIndex)];
        ToggleManagedItem(row, !row.enabled);
    } else if (removeIndex >= 0 && removeIndex < static_cast<int>(managedContent_.size())) {
        const ContentRow row = managedContent_[static_cast<size_t>(removeIndex)];
        RemoveManagedItem(row);
    }
}

// ------------------------------------------------------------------ 纯色/渐变背景与液态玻璃主题参数
void Shell::ApplyGlassTheme() {
    theme_ = nui::MakeTheme(theme_.dark, JStr(settings_, "accentColor"));
    const bool dark = theme_.dark;
    auto liveNum = [&](const std::string& key, int fallback) {
        return pendingNumKey_ == key ? pendingNumValue_ : static_cast<int>(JInt(settings_, key.c_str(), fallback));
    };
    const float opacity = static_cast<float>(std::clamp(liveNum(dark ? "glassOpacityDark" : "glassOpacityLight", 100), 20, 100)) / 100.0f;
    const float tint = static_cast<float>(std::clamp(liveNum("glassTint", 0), 0, 100)) / 100.0f;
    const float highlight = static_cast<float>(std::clamp(liveNum("glassHighlight", 60), 0, 100)) / 100.0f;
    const int blurPx = std::clamp(liveNum("glassBlur", 0), 0, 40);
    const int refractPct = std::clamp(liveNum("glassRefraction", 0), 0, 100);
    const bool performance = JBool(settings_, "glassPerformanceMode", false);
    // 供 Paint 判断是否启用真模糊：只有强度 >0 且方框确实半透明（能透出背景）时才有意义
    glassBlurPx_ = blurPx;
    glassTranslucent_ = opacity < 0.999f;
    // L-3：性能模式只应关闭模糊/折射（以及原有的乳白/染色附加效果），本身不能把默认原版配色换成玻璃底色。
    // 性能模式下 tint/blur/refraction 都不生效，因此它们也不能触发“已切换液态玻璃主题”的判定；
    // 只有透明度<100%、边缘高光偏离默认，或在非性能模式下调过染色/模糊/折射时才走玻璃配色。
    const bool glassLookChanged = opacity < 0.999f || std::fabs(highlight - 0.60f) >= 0.001f ||
                                  (!performance && (tint > 0.0001f || blurPx > 0 || refractPct > 0));
    if (!glassLookChanged) return;
    // 玻璃底色：浅色为暖白，深色为深靛紫；tint 越高越多地混入当前主题强调色
    nui::Color base = dark ? nui::Color{0.075f, 0.060f, 0.125f, 1.0f} : nui::Color{1.0f, 0.992f, 0.978f, 1.0f};
    nui::Color acc = theme_.accent;
    // 模糊越高玻璃越偏磨砂（底色更乳白），反射/折射越强边缘越透亮；性能模式关闭额外乳白与染色
    const float mixAmount = performance ? 0.0f : tint * 0.22f + (blurPx / 40.0f) * 0.06f;
    auto tinted = [&](float channel, float accChannel) { return channel + (accChannel - channel) * mixAmount; };
    nui::Color panel{tinted(base.r, acc.r), tinted(base.g, acc.g), tinted(base.b, acc.b), opacity};
    theme_.panel = panel;
    const float softA = std::clamp(opacity * (dark ? 0.80f : 0.78f), 0.12f, 0.96f);
    theme_.panelSoft = nui::Color{panel.r, panel.g, panel.b, softA};
    theme_.side = nui::Color{panel.r, panel.g, panel.b, std::clamp(opacity * 0.76f, 0.15f, 0.92f)};
    theme_.sideCard = nui::Color{panel.r, panel.g, panel.b, std::clamp(opacity * 0.72f, 0.12f, 0.90f)};
    theme_.chrome = nui::Color{panel.r, panel.g, panel.b, std::clamp(opacity * 0.72f, 0.15f, 0.90f)};
    // 高光越强，玻璃边缘越亮；性能模式只保留细线
    const float edge = dark ? 0.22f + 0.38f * highlight : 0.20f + 0.34f * highlight;
    theme_.lineStrong = dark ? nui::Color{1.0f, 0.94f, 0.99f, edge} : nui::Color{1.0f, 1.0f, 1.0f, std::clamp(edge + 0.18f, 0.22f, 0.92f)};
    theme_.line = dark ? nui::Color{1.0f, 0.9f, 0.98f, 0.14f + 0.12f * highlight} : nui::Color{0.34f, 0.24f, 0.38f, 0.12f + 0.10f * highlight};
    theme_.hover = dark ? nui::Color{0.72f, 0.60f, 0.88f, 0.16f + tint * 0.16f} : nui::Color{0.48f, 0.32f, 0.56f, 0.10f + tint * 0.12f};
    theme_.selected = dark ? nui::Color{0.86f, 0.74f, 0.96f, 0.20f + tint * 0.18f} : nui::Color{0.48f, 0.32f, 0.56f, 0.16f + tint * 0.12f};
}

void Shell::DrawPlainBackground() {
    const float W = static_cast<float>(width_), H = static_cast<float>(height_);
    if (W < 4.0f || H < 4.0f) return;
    const bool dark = theme_.dark;
    auto parseHex = [](const Json& value, unsigned* out) -> bool {
        if (!value.is_string()) return false;
        std::string t = value.get<std::string>();
        if (!t.empty() && t[0] == '#') t.erase(t.begin());
        if (t.size() != 6) return false;
        unsigned v = 0;
        for (char ch : t) {
            int n = -1;
            if (ch >= '0' && ch <= '9') n = ch - '0';
            else if (ch >= 'a' && ch <= 'f') n = ch - 'a' + 10;
            else if (ch >= 'A' && ch <= 'F') n = ch - 'A' + 10;
            if (n < 0) return false;
            v = (v << 4) | static_cast<unsigned>(n);
        }
        *out = v; return true;
    };
    auto toHex = [](nui::Color c) -> unsigned {
        auto ch = [](float v) -> unsigned { return static_cast<unsigned>(std::max(0.0f, std::min(1.0f, v)) * 255.0f + 0.5f); };
        return (ch(c.r) << 16) | (ch(c.g) << 8) | ch(c.b);
    };
    auto mix = [](unsigned a, unsigned b, double t) -> unsigned {
        t = std::max(0.0, std::min(1.0, t)); unsigned out = 0;
        for (int sh : {16, 8, 0}) {
            const double x = static_cast<double>((a >> sh) & 255), y = static_cast<double>((b >> sh) & 255);
            out |= static_cast<unsigned>(static_cast<long long>(x + (y - x) * t) & 255) << sh;
        }
        return out;
    };
    unsigned stops[3]{};
    bool custom = false;
    const std::string key = dark ? "bgGradientDark" : "bgGradientLight";
    const Json arr = JArr(settings_, key.c_str());
    if (arr.size() >= 3) {
        custom = parseHex(arr[0], &stops[0]) && parseHex(arr[1], &stops[1]) && parseHex(arr[2], &stops[2]);
    }
    const bool originalDefault = !custom && JStr(settings_, "accentColor", "#eef0ea") == "#eef0ea";
    if (originalDefault) {
        // 未自定义任何外观：完全复刻加入背景/玻璃前的原版纯色 + 细网格底纹
        gfx_.Fill(nui::Rect{0.0f, 0.0f, W, H}, theme_.bg);
        const float step = 36.0f;
        const nui::Color grid = dark ? nui::Color{0.933f, 0.941f, 0.918f, 0.035f} : nui::Color{0.067f, 0.082f, 0.067f, 0.052f};
        gfx_.Grid(nui::Rect{228.0f, 46.0f, W - 228.0f, H - 46.0f}, step, grid);
        return;
    }
    if (!custom) {
        // 默认背景色随主题强调色：与设置页预览共用 DefaultBackgroundStops 的三段色标
        const auto palette = DefaultBackgroundStops(theme_);
        stops[0] = ColorHex(palette[0]);
        stops[1] = ColorHex(palette[1]);
        stops[2] = ColorHex(palette[2]);
    }
    auto rgb = [&](unsigned hex, float a = 1.0f) { return nui::Rgb(hex, a); };
    // 垂直方向三段线性渐变
    const int bands = 80;
    for (int i = 0; i < bands; ++i) {
        const double t = (i + 0.5) / bands; // 0..1
        unsigned c;
        if (t < 0.5) c = mix(stops[0], stops[1], t * 2.0); else c = mix(stops[1], stops[2], (t - 0.5) * 2.0);
        const float y = static_cast<float>(i) * H / bands;
        gfx_.Fill(nui::Rect{0.0f, y, W, H / bands + 1.0f}, rgb(c));
    }
    // 原版的细腻方格纹理叠在纯色/渐变之上，透明度按明暗自动降低保证文字可读
    const float lineA = dark ? 0.045f : 0.035f;
    const float step = 36.0f;
    for (float x = step; x < W; x += step) gfx_.Fill(nui::Rect{x, 0, 1, H}, dark ? nui::Color{1, 1, 1, lineA} : nui::Color{0.15f, 0.1f, 0.2f, lineA});
    for (float y = step; y < H; y += step) gfx_.Fill(nui::Rect{0, y, W, 1}, dark ? nui::Color{1, 1, 1, lineA} : nui::Color{0.15f, 0.1f, 0.2f, lineA});
}

// ------------------------------------------------------------------ Horizon 风格像素日落背景
// 参考 horizon-rust/horizon 的 launcher/scenery：渐变暮色天空 + 分带落日 + 星点 + 像素云
// + 三层带边缘受光的山脊与树剪影 + 萤火虫。以固定种子在逻辑坐标下程序化绘制，
// 无需图片资源；轻/深色主题各自取清晨/暮色调色板。
// M-2：动态壁纸的动画时钟只在「前台 + 可见 + 未最小化 + 当前主题 dynamic + 系统允许动画」
// 时累计真实经过的毫秒；失焦/最小化/减少动画时停止累计并保留最后时刻，恢复后从原处继续。
void Shell::AdvanceSceneryClock() {
    const std::string suffix = theme_.dark ? "Dark" : "Light";
    const std::string mode = JStr(settings_, ("wallpaperMode" + suffix).c_str(), "dynamic");
    bool allowed = mode == "dynamic" && hwnd_ && GetForegroundWindow() == hwnd_ &&
                   IsWindowVisible(hwnd_) && !IsIconic(hwnd_);
    if (allowed) {
        BOOL sysAnim = TRUE;
        if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &sysAnim, 0) && !sysAnim) allowed = false;
    }
    const ULONGLONG now = GetTickCount64();
    if (allowed) {
        if (!sceneryClockRunning_) {
            // 从暂停恢复：不把暂停期间的墙上时间补进来，只从当前时刻继续走
            sceneryClockRunning_ = true;
            sceneryLastTick_ = now;
        } else {
            ULONGLONG elapsed = now - sceneryLastTick_;
            sceneryLastTick_ = now;
            // 系统睡眠唤醒/极端卡顿后不要瞬间跳过整段动画；最多推进 250ms（约 7 帧）
            if (elapsed > 250) elapsed = 250;
            sceneryTimeMs_ += elapsed;
        }
    } else {
        sceneryClockRunning_ = false;
    }
    if (debug_ && sceneryAnimating_ != allowed) {
        voxel::native::DebugLog("wallpaper animation %s at clock=%llums",
                                allowed ? "resumed" : "frozen", sceneryTimeMs_);
    }
    sceneryAnimating_ = allowed;
}

void Shell::OnWindowActivationChanged() {
    AdvanceSceneryClock();
    Invalidate();
}

void Shell::DrawScenery(bool forGlassBase) {
    const float W = static_cast<float>(width_);
    const float H = static_cast<float>(height_);
    if (W < 10.0f || H < 10.0f) return;
    const std::string suffix = theme_.dark ? "Dark" : "Light";
    const std::string mode = JStr(settings_, ("wallpaperMode" + suffix).c_str(), "dynamic");
    if (mode == "off") { sceneryShiftPx_ = 0.0f; gfx_.SetTranslate(0.0f, 0.0f); DrawPlainBackground(); return; }
    const std::string scene = JStr(settings_, ("wallpaperScene" + suffix).c_str(), theme_.dark ? "dusk" : "morning");
    const bool animate = mode == "dynamic";
    const int speedPercent = std::clamp(static_cast<int>(JInt(settings_, "animationSpeed", 100)), 50, 200);
    if (!animate || forGlassBase) {
        // 静态壁纸或玻璃模糊底图基准：不滚动；模糊底图使用静态场景（不含云/雨/落日的时序动画）
        sceneryShiftPx_ = 0.0f;
        DrawSceneryScene(scene, 0.0f, animate && !forGlassBase, speedPercent);
        gfx_.SetTranslate(0.0f, 0.0f);
        return;
    }

    // 单页走马灯：同一个场景整幅画面连续向左滚动，首尾无缝相接，不切换场景。
    // 走完一个窗口宽度所需时间随“动态速度”缩放（100% 时约 60 秒）。
    const double speedFactor = static_cast<double>(speedPercent) / 100.0;
    const double periodMs = 60000.0 / speedFactor;
    const double shift = std::fmod(static_cast<double>(sceneryTimeMs_ % 100000000ULL) / periodMs, 1.0) *
                         static_cast<double>(W);
    sceneryShiftPx_ = static_cast<float>(shift);
    DrawSceneryScene(scene, -static_cast<float>(shift), true, speedPercent);
    DrawSceneryScene(scene, static_cast<float>(W - shift), true, speedPercent);
    gfx_.SetTranslate(0.0f, 0.0f);
}

void Shell::DrawSceneryScene(const std::string& scene, float offsetX, bool animate, int speedPercent) {
    const float W = static_cast<float>(width_);
    const float H = static_cast<float>(height_);
    if (W < 10.0f || H < 10.0f) return;
    const bool dark = theme_.dark;
    const bool night = scene == "night";
    const bool rain = scene == "rain";
    static const char* kSceneKeys[4] = {"morning", "dusk", "night", "rain"};
    int sceneIdx = 0;
    for (int i = 0; i < 4; ++i) {
        if (scene == kSceneKeys[i]) { sceneIdx = i; break; }
    }
    gfx_.SetTranslate(offsetX, 0.0f);
    // 走马灯两份场景只绘制各自落在窗口内的那一半，避免整幅提交后在窗口外被裁掉
    const float minVisibleX = -offsetX;
    const float maxVisibleX = W - offsetX;
    auto xVisible = [&](float x, float width) { return x + width > minVisibleX && x < maxVisibleX; };

    struct Rng {
        unsigned int state;
        explicit Rng(unsigned int seed) : state(seed) {}
        double next() {
            state += 0x6d2b79f5u;
            unsigned int t = state;
            t = (t ^ (t >> 15)) * (1u | t);
            t = (t + ((t ^ (t >> 7)) * (61u | t))) ^ t;
            return static_cast<double>((t ^ (t >> 14))) / 4294967296.0;
        }
    };
    struct Noise {
        float v[256]{};
        explicit Noise(unsigned int seed) {
            Rng rng(seed);
            for (int i = 0; i < 256; ++i) v[i] = static_cast<float>(rng.next());
        }
        double at(double x) const {
            double value = 0.0, amp = 0.5, freq = 1.0, norm = 0.0;
            for (int o = 0; o < 4; ++o) {
                const double p = x * freq;
                const double fl = std::floor(p);
                const double frac = p - fl;
                const long long i = static_cast<long long>(fl);
                const double a = v[static_cast<size_t>(i & 255)];
                const double b = v[static_cast<size_t>((i + 1) & 255)];
                value += (a + (b - a) * frac * frac * (3.0 - 2.0 * frac)) * amp;
                norm += amp;
                amp *= 0.5;
                freq *= 2.1;
            }
            return value / norm;
        }
    };
    auto clampd = [](double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); };
    auto mixHex = [](unsigned a, unsigned b, double t) -> unsigned {
        t = std::max(0.0, std::min(1.0, t));
        unsigned out = 0;
        for (int shift : {16, 8, 0}) {
            const double x = static_cast<double>((a >> shift) & 255);
            const double y = static_cast<double>((b >> shift) & 255);
            const unsigned c = static_cast<unsigned>(static_cast<long long>(x + (y - x) * t) & 255);
            out |= c << shift;
        }
        return out;
    };
    auto col = [&](unsigned hex, float alpha = 1.0f) -> nui::Color {
        if (!dark && alpha >= 0.999f) {
            // 清晨色调偏亮，降低过饱和让深色文字保持可读
            const unsigned r = (hex >> 16) & 255, g = (hex >> 8) & 255, b = hex & 255;
            const unsigned lr = static_cast<unsigned>(r * 0.88f + 255 * 0.12f);
            const unsigned lg = static_cast<unsigned>(g * 0.86f + 255 * 0.14f);
            const unsigned lb = static_cast<unsigned>(b * 0.86f + 255 * 0.14f);
            return nui::Rgb((lr << 16) | (lg << 8) | lb, alpha);
        }
        return nui::Rgb(hex, alpha);
    };

    static const unsigned kSkyDusk[15] = {0x0a0919,0x0f0c28,0x151136,0x1d1444,0x281850,0x361b5b,0x481e66,0x5d236e,0x752873,0x902f76,0xab3a75,0xc64a71,0xde5f6a,0xef7c63,0xf89d62};
    static const unsigned kSkyDawn[15] = {0x7d8fd4,0x8e9ae0,0xa6a0e6,0xc1a7e6,0xdaafde,0xedb8cf,0xf6bfc1,0xfbc7b3,0xffd0a8,0xffd8a2,0xffdf9f,0xffe2a4,0xffe6ab,0xffe9b2,0xffeeB8};
    static const unsigned kSkyDuskLight[15] = {0x8d86cf,0xa08cd8,0xb892da,0xcf9bd7,0xe3a5cc,0xf1afbe,0xf9b9af,0xffc4a2,0xffcf98,0xffd790,0xffdd91,0xffe296,0xffe69c,0xffeaa4,0xffefad};
    static const unsigned kSkyNightDark[15] = {0x040713,0x060a1c,0x080e26,0x0a1330,0x0d193b,0x101f47,0x142653,0x182e60,0x1d376e,0x23417c,0x2a4c8a,0x325997,0x3c67a4,0x4876b0,0x5786b8};
    static const unsigned kSkyNightLight[15] = {0x6674bc,0x7482ca,0x8794d7,0x9da7e2,0xb2b8ea,0xc4c8ee,0xd3d5f1,0xe0def2,0xe9e3ef,0xf0e5e6,0xf5e8dc,0xf9ebd3,0xfceecd,0xfff1c8,0xfff4c4};
    static const unsigned kSkyRainDark[15] = {0x070e1a,0x0a1322,0x0e1a2c,0x132337,0x182c43,0x1e374f,0x25435c,0x2d506a,0x365e78,0x406e87,0x4b7f96,0x5890a5,0x67a2b3,0x78b4c1,0x8cc5cd};
    static const unsigned kSkyRainLight[15] = {0x778ca9,0x879db8,0x99aec7,0xacbfd3,0xbfd0df,0xd0dee8,0xdfe9ef,0xeaf1f4,0xf2f6f7,0xf8faf9,0xfcfcf9,0xfefdf8,0xfffdf7,0xfffef6,0xfffff5};
    static const unsigned kMoonDark[7] = {0xffffff,0xf3f5ff,0xe7ebff,0xd9e0ff,0xc8d1fa,0xb7c2f2,0xa7b4ea};
    static const unsigned kMoonLight[7] = {0xffffff,0xfbfbff,0xf4f3ff,0xeeeefa,0xe8e4f2,0xe2ddea,0xdcd6e2};
    // 落日调色：暗色为炽热橙红，浅色为柔金桃色
    static const unsigned kSunDusk[7] = {0xfff5d2,0xffe4a0,0xffca78,0xffac5f,0xff8c58,0xfb6c62,0xee5277};
    static const unsigned kSunDawn[7] = {0xfffbe8,0xfff3d0,0xffe4b0,0xffd6a0,0xffc89a,0xffb69a,0xffa6a0};

    const double landHeight = clampd(H * 0.30, 180.0, 320.0);
    const double texel = clampd(std::round(W / 340.0), 3.0, 6.0);
    const int w = static_cast<int>(std::ceil(W / texel));
    const int h = static_cast<int>(std::ceil(H / texel));
    const double land = landHeight / texel;
    const int horizon = static_cast<int>(std::round(static_cast<double>(h) - land * 0.55));
    const int rSun = static_cast<int>(std::round(land * 0.40 * 1.1));
    const int sunX = static_cast<int>(std::round(w * 0.72));
    const int sunY = static_cast<int>(std::round(static_cast<double>(horizon) - rSun * (0.45 + 0.10)));
    const int fogTop = static_cast<int>(std::round(static_cast<double>(horizon) - land * 0.18));
    const double skyHeight = horizon * texel;

    auto skyAt = [&](double y) -> unsigned {
        const double f = std::pow(clampd(y / static_cast<double>(std::max(1, horizon)), 0.0, 1.0), 2.3) * 11.0;
        const int i = static_cast<int>(std::floor(f));
        const unsigned* pal = dark ? kSkyDusk : kSkyDawn;
        if (night) pal = dark ? kSkyNightDark : kSkyNightLight;
        else if (rain) pal = dark ? kSkyRainDark : kSkyRainLight;
        else if (scene == "dusk") pal = dark ? kSkyDusk : kSkyDuskLight;
        else if (scene == "morning") pal = dark ? kSkyDusk : kSkyDawn;
        return mixHex(pal[std::max(0, std::min(10, i))], pal[std::max(0, std::min(14, i + 1))], f - i);
    };
    auto glowAt = [&](int x) -> double {
        const double d = static_cast<double>(x - sunX) / (static_cast<double>(w) * 0.3);
        return std::exp(-d * d);
    };
    // 单页走马灯需要场景在水平方向上首尾相接，光晕距离也按周期 W 环绕计算
    auto glowWrap = [&](int x) -> double {
        int xm = x % w;
        if (xm < 0) xm += w;
        const double dxs = std::abs(static_cast<double>(xm) - sunX);
        const double pd = std::min(dxs, static_cast<double>(w) - dxs);
        const double d = pd / (static_cast<double>(w) * 0.3);
        return std::exp(-d * d);
    };

    // 1) 暮色天空：按 texel 行绘制渐变，再叠加落日周围椭圆暖光晕
    for (int y = 0; y <= horizon; ++y) {
        const unsigned c = skyAt(static_cast<double>(y));
        gfx_.Fill(nui::Rect{std::max(0.0f, minVisibleX), static_cast<float>(y) * static_cast<float>(texel),
                            std::max(0.0f, std::min(W, maxVisibleX) - std::max(0.0f, minVisibleX)),
                            static_cast<float>(texel) + 1.0f}, col(c));
    }
    for (int y = std::max(0, sunY - 5 * rSun); y <= horizon; ++y) {
        const double g = glowAt(w / 2) * 0.0 + 1.0; (void)g;
        const double dy = (static_cast<double>(y) - sunY) / (static_cast<double>(rSun) * 3.6);
        const double band = std::exp(-dy * dy) * 0.10;
        if (band > 0.004) {
            gfx_.Fill(nui::Rect{std::max(0.0f, minVisibleX), static_cast<float>(y) * static_cast<float>(texel),
                                std::max(0.0f, std::min(W, maxVisibleX) - std::max(0.0f, minVisibleX)),
                                static_cast<float>(texel) + 1.0f},
                      col(dark ? 0xff8d6a : 0xffe6b0, static_cast<float>(band)));
        }
    }
    // M-4 静态层缓存：尺寸/明暗/场景不变时，星空、云 mask、山脊、树剪影、萤火虫只在首帧生成。
    // 走马灯切换期间会同时绘制两幅场景，静态层缓存必须按场景分别保存
    static bool sceneryCacheReady[4] = {};
    static int cachedW[4] = {-1, -1, -1, -1};
    static int cachedH[4] = {-1, -1, -1, -1};
    static bool cachedDark[4] = {};
    static std::string cachedScene[4];
    const bool rebuildScenery = !sceneryCacheReady[sceneIdx] || cachedW[sceneIdx] != width_ ||
                                cachedH[sceneIdx] != height_ || cachedDark[sceneIdx] != dark ||
                                cachedScene[sceneIdx] != scene;
    if (rebuildScenery) {
        cachedW[sceneIdx] = width_; cachedH[sceneIdx] = height_;
        cachedDark[sceneIdx] = dark; cachedScene[sceneIdx] = scene;
        sceneryCacheReady[sceneIdx] = true;
    }
    // 2) 星星（固定种子与 Horizon 场景一致），只在天空上方区域；闪烁相位是固定值，同样可静态缓存
    Rng rng(7u);
    struct StarFill { nui::Rect rect; nui::Color color; };
    static std::vector<StarFill> starFills[4];
    if (rebuildScenery) {
        starFills[sceneIdx].clear();
        const int starCount = static_cast<int>(std::round(W * skyHeight / 5200.0));
        for (int i = 0; i < starCount; ++i) {
            const double sx = rng.next() * W;
            const double sy = 2.0 + std::pow(rng.next(), 1.8) * skyHeight * 0.75;
            const double size = rng.next() < 0.15 ? 1.8 : 1.0 + rng.next() * 0.4;
            const double b = rng.next() < 0.1 ? 0.8 + rng.next() * 0.2 : 0.25 + rng.next() * 0.4;
            const double phase = rng.next() * 6.283185307;
            const double speed = 0.5 + rng.next() * 2.0;
            const bool sparkle = rng.next() < 0.06;
            const bool cool = rng.next() < 0.35;
            (void)speed;
            if (rain) continue;
            if (!dark && !night && i % 3 != 0) continue;
            const float twinkle = static_cast<float>(0.72 + 0.28 * std::sin(phase));
            const float alpha = static_cast<float>(b) * twinkle * (dark ? 1.0f : (night ? 0.9f : 0.55f));
            const unsigned starHex = cool ? 0xd2c8ffu : 0xfff3e4u;
            starFills[sceneIdx].push_back({nui::Rect{static_cast<float>(sx), static_cast<float>(sy),
                                           static_cast<float>(size), static_cast<float>(size)},
                                 col(starHex, alpha)});
            if (sparkle && dark) {
                starFills[sceneIdx].push_back({nui::Rect{static_cast<float>(sx - 3), static_cast<float>(sy + size / 2 - 0.5), 7.0f, 1.0f}, col(0xfff3e4, alpha * 0.5f)});
                starFills[sceneIdx].push_back({nui::Rect{static_cast<float>(sx + size / 2 - 0.5), static_cast<float>(sy - 3), 1.0f, 7.0f}, col(0xfff3e4, alpha * 0.5f)});
            }
        }
    }
    for (const auto& star : starFills[sceneIdx]) {
        if (!xVisible(star.rect.x, star.rect.w)) continue;
        gfx_.Fill(star.rect, star.color);
    }
    // 3) 像素云：与 Horizon 相同的随机序列和体素轮廓算法
    struct Cloud { double x0; int y, w, h; std::vector<unsigned char> mask; double speed, depth; unsigned body; double rimBase; };
    static std::vector<Cloud> clouds[4];
    if (rebuildScenery) {
    clouds[sceneIdx].clear();
    auto makeCloud = [&](int cw, int ch) -> std::vector<unsigned char> {
        std::vector<unsigned char> mask(static_cast<size_t>(std::max(0, cw * ch)), 0);
        auto lobe = [&](int from, int to) {
            int left = from, right = to, y = ch;
            while (y > 0 && right - left > 3) {
                int k = std::min(y, 1 + static_cast<int>(std::floor(rng.next() * 2.0)));
                while (k > 0) {
                    y -= 1;
                    for (int x = left; x < right; ++x) mask[static_cast<size_t>(y * cw + x)] = 1;
                    k -= 1;
                }
                const double span = static_cast<double>(right - left);
                left += static_cast<int>(std::max(1.0, std::round(span * (0.06 + rng.next() * 0.2))));
                right -= static_cast<int>(std::max(1.0, std::round(span * (0.06 + rng.next() * 0.2))));
            }
        };
        lobe(0, cw);
        if (cw > 24 && rng.next() < 0.75) {
            const int a = static_cast<int>(std::round(cw * (0.1 + rng.next() * 0.4)));
            const int to = std::min(cw, a + static_cast<int>(std::round(cw * (0.35 + rng.next() * 0.2))));
            lobe(a, to);
        }
        for (int i = 0; i < cw * ch; ++i) {
            if (mask[static_cast<size_t>(i)] == 0) continue;
            if (i >= (ch - 1) * cw) mask[static_cast<size_t>(i)] = 2;
            else if (i < cw || mask[static_cast<size_t>(i - cw)] == 0) mask[static_cast<size_t>(i)] = 3;
        }
        return mask;
    };
    auto addCloud = [&](double y, double cw, double ch, double speed, double depth) {
        const double t = clampd((y - horizon * 0.45) / (horizon * 0.55), 0.0, 1.0);
        const double x0 = rng.next() * (w + cw);
        const int icw = static_cast<int>(std::round(cw)), ich = static_cast<int>(std::round(ch));
        Cloud c;
        c.x0 = x0; c.y = static_cast<int>(std::round(y)); c.w = icw; c.h = ich;
        c.mask = makeCloud(icw, ich); c.speed = speed; c.depth = depth;
        const unsigned cloudHigh = night ? (dark ? 0x343a72 : 0xf4f1ff) : rain ? (dark ? 0x232e45 : 0xf0f4f8) : (dark ? 0x5f2c7c : 0xffffff);
        const unsigned cloudLow = night ? (dark ? 0x6d6dab : 0xfff8f0) : rain ? (dark ? 0x3e5069 : 0xffffff) : (dark ? 0xc95985 : 0xfff0dc);
        const unsigned cloudMix = mixHex(cloudHigh, cloudLow, t * t);
        unsigned bodyHex = mixHex(skyAt(y), cloudMix, 0.55);
        if (dark) bodyHex = mixHex(skyAt(y), cloudMix, 0.55); else bodyHex = mixHex(skyAt(y), cloudMix, 0.72);
        c.body = bodyHex; c.rimBase = 0.25 + t * 0.45;
        clouds[sceneIdx].push_back(std::move(c));
    };
    for (int i = 0; i < 3; ++i) {
        const double cw = (120.0 + rng.next() * 140.0) / texel;
        const double y = horizon - land * (0.45 + rng.next() * 0.25);
        const double ch = cw * (0.2 + rng.next() * 0.06);
        const double speed = 0.5 + rng.next() * 0.8;
        addCloud(y, cw, ch, speed, 0.4);
    }
    for (int i = 0; i < 5; ++i) {
        const double y = horizon - 5.0 - rng.next() * land * 0.4;
        const double cw = w * (0.08 + rng.next() * 0.12);
        const double ch = 3.0 + rng.next() * 3.0;
        const double speed = 1.0 + rng.next() * 1.6;
        addCloud(y, cw, ch, speed, 0.8);
    }
    }  // rebuildScenery: clouds
    // M-2：不再每帧直接读系统时间跳帧；使用 Paint 每帧推进/冻结的动画时钟。
    const double rawTime = static_cast<double>(sceneryTimeMs_ % 100000000ULL) * 0.001;
    const double time = animate ? rawTime * static_cast<double>(speedPercent) / 100.0 : 0.0;
    for (const auto& c : clouds[sceneIdx]) {
        const double span = static_cast<double>(w + c.w + 16);
        double shifted = std::fmod(c.x0 + c.speed * time, span);
        if (shifted < 0) shifted += span;
        const int left = static_cast<int>(std::round(shifted)) - c.w - 8;
        for (int cy = 0; cy < c.h; ++cy) {
            const int y = c.y + cy;
            if (y < 0 || y >= h) continue;
            int runStart = -1; int runColor = 0;
            auto flush = [&](int end) {
                if (runStart < 0 || end <= runStart) return;
                const float yy = static_cast<float>(y) * static_cast<float>(texel);
                const int len = end - runStart;
                int start = runStart % w;
                if (start < 0) start += w;
                const int first = std::min(len, w - start);
                const nui::Color rc = col(static_cast<unsigned>(runColor), dark ? 0.92f : 0.80f);
                // 单页走马灯：云在场景左右边界处首尾环绕，避免整幅滚动时出现断口
                const float sx0 = static_cast<float>(start) * static_cast<float>(texel);
                const float sw0 = static_cast<float>(first) * static_cast<float>(texel) + 0.5f;
                if (xVisible(sx0, sw0))
                    gfx_.Fill(nui::Rect{sx0, yy, sw0, static_cast<float>(texel) + 0.5f}, rc);
                if (len > first) {
                    const float sw1 = static_cast<float>(len - first) * static_cast<float>(texel) + 0.5f;
                    if (xVisible(0.0f, sw1))
                        gfx_.Fill(nui::Rect{0.0f, yy, sw1, static_cast<float>(texel) + 0.5f}, rc);
                }
                runStart = -1;
            };
            for (int cx = 0; cx < c.w; ++cx) {
                const int x = left + cx;
                const unsigned char m = c.mask[static_cast<size_t>(cy * c.w + cx)];
                if (m == 0) { flush(x); continue; }
                unsigned color;
                if (dark) {
                    if (m == 2) color = mixHex(c.body, 0xffb27c, c.rimBase + 0.5 * glowWrap(x));
                    else if (m == 3) color = mixHex(c.body, 0xf3a6bd, 0.14);
                    else color = c.body;
                } else {
                    if (m == 2) color = mixHex(c.body, 0xffc2a8, c.rimBase + 0.4 * glowWrap(x));
                    else if (m == 3) color = mixHex(c.body, 0xffffff, 0.30);
                    else color = c.body;
                }
                const int ic = static_cast<int>(color);
                if (runStart < 0) { runStart = x; runColor = ic; }
                else if (ic != runColor) { flush(x); runStart = x; runColor = ic; }
            }
            flush(left + c.w);
        }
    }
    // 4) 落日：圆盘切成一段段向下漂移的横条，越靠近底部缝隙越宽
    const int stripe = std::max(4, static_cast<int>(std::round(rSun / 5.0)));
    const double sunPhase = time * 2.2;
    const int first = static_cast<int>(std::ceil(sunY - rSun));
    const int last = std::min(h - 1, static_cast<int>(std::floor(sunY + rSun)));
    const unsigned* sunPal = night ? (dark ? kMoonDark : kMoonLight) : (dark ? kSunDusk : kSunDawn);
    for (int y = first; rain ? false : y <= last; ++y) {
        if (y < 0) continue;
        const double dy = static_cast<double>(y) + 0.5 - sunY;
        const double halfSq = static_cast<double>(rSun) * rSun - dy * dy;
        if (halfSq <= 1e-9) continue;
        const double half = std::sqrt(halfSq);
        const double v = (dy + rSun) / (2.0 * rSun);
        if (v > 0.38) {
            const double gap = 1.0 + (v - 0.38) / (1.0 - 0.38) * stripe * 0.6;
            double rem = std::fmod(static_cast<double>(y) - sunY - sunPhase, static_cast<double>(stripe));
            if (rem < 0) rem += stripe;
            if (rem < gap) continue;
        }
        const double f = v * 6.0;
        const int i = std::max(0, std::min(5, static_cast<int>(std::floor(f))));
        const unsigned c = mixHex(sunPal[i], sunPal[i + 1], f - i);
        const int from = static_cast<int>(std::round(sunX - half));
        const int to = static_cast<int>(std::round(sunX + half));
        const int len = to - from;
        if (len > 0) {
            int start = from % w;
            if (start < 0) start += w;
            const int firstLen = std::min(len, w - start);
            const nui::Color sc = col(c, dark ? 1.0f : 0.96f);
            const float yy = static_cast<float>(y) * static_cast<float>(texel);
            const float sx0 = static_cast<float>(start) * static_cast<float>(texel);
            const float sw0 = static_cast<float>(firstLen) * static_cast<float>(texel) + 0.5f;
            if (xVisible(sx0, sw0))
                gfx_.Fill(nui::Rect{sx0, yy, sw0, static_cast<float>(texel) + 0.5f}, sc);
            if (len > firstLen) {
                const float sw1 = static_cast<float>(len - firstLen) * static_cast<float>(texel) + 0.5f;
                if (xVisible(0.0f, sw1))
                    gfx_.Fill(nui::Rect{0.0f, yy, sw1, static_cast<float>(texel) + 0.5f}, sc);
            }
        }
    }
    (void)fogTop;
    // 5) 三层山脊：远/中/近，每层用噪声生成阶梯状轮廓，朝向太阳的受光面加暖色轮廓光
    // M-4：噪声/阶梯轮廓/轮廓色/树剪影/萤火虫随机位置全部属于静态层，只生成一次并缓存为绘制指令；
    // 每帧只需提交这些已算好的矩形，不再重建 Noise、遍历云 mask 生成树或重新做随机采样。
    const int cols = w + 40;
    // seed/baseAmpMul/ampMul 决定每层山体的基准线与起伏幅度；feature 越小峰谷越密，valley 是太阳附近的低谷保留比例。
    struct RidgeDef { unsigned seed; double baseAmpMul; double ampMul; int block; double feature; double valley; unsigned color; unsigned rim; double rimStrength; };
    const unsigned farColor = dark ? (night ? 0x1c2248 : rain ? 0x1d2b40 : 0x3f1f5c) : (night ? 0x9fa4d4 : rain ? 0x97a9bc : 0xb594c9);
    const unsigned farRim = dark ? (night ? 0x7685cc : rain ? 0x57748c : 0xc45a7f) : (night ? 0xe9ecff : rain ? 0xeef6ff : 0xffd9c2);
    const unsigned midColor = dark ? (night ? 0x111631 : rain ? 0x131e30 : 0x25123e) : (night ? 0x7e84bb : rain ? 0x778ca3 : 0x8e72b0);
    const unsigned midRim = dark ? (night ? 0x495495 : rain ? 0x39546c : 0x7a3068) : (night ? 0xc7cdf2 : rain ? 0xd4e2ee : 0xf3b5be);
    const unsigned nearColor = dark ? (night ? 0x080b19 : rain ? 0x0a1320 : 0x100a1f) : (night ? 0x565b94 : rain ? 0x51657e : 0x6a4b8e);
    const unsigned nearRim = dark ? (night ? 0x2f3766 : rain ? 0x21364a : 0x2c1640) : (night ? 0x9ea4d0 : rain ? 0xaebfd0 : 0xd7a0bb);
    // 三层都提高起伏幅度并缩小 feature：远山是连绵高峰，中景丘陵错落，近景山脊高低落差最大；
    // 仍保留太阳附近的低谷，确保落日与暖色轮廓光可见。原来是 land*0.30/0.36/0.38，轮廓接近一条平线。
    const RidgeDef rdefs[3] = {
        {11u, 0.00, 0.72, 2, 112.0, 0.16, farColor, farRim, 1.0},
        {23u, 0.26, 0.88, 3, 78.0, 0.20, midColor, midRim, 0.8},
        {37u, 0.54, 1.04, 4, 54.0, 0.26, nearColor, nearRim, 0.6},
    };
    struct SceneryFill { nui::Rect rect; nui::Color color; };
    static std::vector<SceneryFill> ridgeFills[4];
    struct FlyFill {
        float x, y;
        nui::Color halo, core, sparkColor;
        nui::Rect spark;
    };
    static std::vector<FlyFill> fireflies[4];
    if (rebuildScenery) {
        ridgeFills[sceneIdx].clear();
        fireflies[sceneIdx].clear();
        std::vector<int> nearTop;
        for (int layer = 0; layer < 3; ++layer) {
            const RidgeDef& rd = rdefs[layer];
            const double amp = land * rd.ampMul;
            const double base = static_cast<double>(horizon) + land * rd.baseAmpMul;
            Noise noise(rd.seed);
            // 山脊高度按场景宽度 w 周期性生成，保证单页走马灯首尾无缝相接
            std::vector<int> heightAt(static_cast<size_t>(w), 0);
            for (int i = 0; i < w; i += rd.block) {
                const double x = static_cast<double>(i) + rd.block / 2.0;
                const double dxs = std::abs(x - sunX);
                const double d = std::min(dxs, static_cast<double>(w) - dxs) / (w * 0.5);
                const double env = rd.valley + (1.0 - rd.valley) * std::min(1.0, d * d * 1.8);
                const double v = clampd((noise.at(x * texel / rd.feature) - 0.2) / 0.6, 0.0, 1.0);
                const int y = static_cast<int>(std::round((base - amp * env * v) / rd.block)) * rd.block;
                for (int k = 0; k < rd.block; ++k) heightAt[static_cast<size_t>((i + k) % w)] = y;
            }
            std::vector<int> top(static_cast<size_t>(cols), 0);
            for (int c = 0; c < cols; ++c) {
                int sceneCol = (c - 20) % w;
                if (sceneCol < 0) sceneCol += w;
                top[static_cast<size_t>(c)] = heightAt[static_cast<size_t>(sceneCol)];
            }
            if (layer == 2) nearTop = heightAt;
            const float bottom = (static_cast<float>(h) + 1.0f) * static_cast<float>(texel);
            auto rimAt = [&](int c, int t, int& rowsOut) -> unsigned {
                const int left = top[static_cast<size_t>(std::max(0, c - 1))];
                const int right = top[static_cast<size_t>(std::min(cols - 1, c + 1))];
                rowsOut = std::max(0, std::max(left, right) - t) + 1;
                // 光晕量化到 20 档，让相邻列可以合并成更宽的绘制矩形，显著减少每帧 Fill 提交数量
                const double glow = std::round(glowWrap(c - 20) * 20.0) / 20.0;
                return mixHex(rd.color, rd.rim, glow * rd.rimStrength);
            };
            // 把同一高度的连续列合并成整块（每层从每列 2 次 Fill 降为每段高原 1 次主体 + 少量 rim 条）
            int c = 0;
            while (c < cols) {
                const int t = top[static_cast<size_t>(c)];
                const int start = c;
                while (c < cols && top[static_cast<size_t>(c)] == t) ++c;
                const float y0 = static_cast<float>(t) * static_cast<float>(texel);
                const float x0 = static_cast<float>(start - 20) * static_cast<float>(texel);
                const float runW = static_cast<float>(c - start) * static_cast<float>(texel) + 0.6f;
                ridgeFills[sceneIdx].push_back({nui::Rect{x0, y0, runW, bottom - y0}, col(rd.color)});
                int k = start;
                while (k < c) {
                    int rows = 0;
                    const unsigned rimHex = rimAt(k, t, rows);
                    const int k0 = k;
                    ++k;
                    while (k < c) {
                        int rows2 = 0;
                        const unsigned rim2 = rimAt(k, t, rows2);
                        if (rows2 != rows || rim2 != rimHex) break;
                        ++k;
                    }
                    const float rx = static_cast<float>(k0 - 20) * static_cast<float>(texel);
                    const float rw = static_cast<float>(k - k0) * static_cast<float>(texel) + 0.6f;
                    ridgeFills[sceneIdx].push_back({nui::Rect{rx, y0, rw, static_cast<float>(rows) * static_cast<float>(texel) + 0.4f},
                                                   col(rimHex, dark ? 0.95f : 0.90f)});
                }
            }
            if (layer == 2) {
                // 近景山脊上的树剪影：随机列 + 三种像素树形
                static const char* kTrees[3][9] = {
                    {"..###..", ".#####.", "#######", "#######", ".#####.", "...#...", "...#...", nullptr, nullptr},
                    {"..#..", "..#..", ".###.", "..#..", ".###.", "#####", "..#..", "..#..", nullptr},
                    {".###.", "#####", "#####", "..#..", "..#..", nullptr, nullptr, nullptr, nullptr}
                };
                static const int kTreeRows[3] = {7, 8, 5};
                int col0 = static_cast<int>(std::floor(rng.next() * 12.0));
                while (col0 < w - 4) {
                    const int sprite = static_cast<int>(std::floor(rng.next() * 3.0));
                    const int rowsT = kTreeRows[sprite];
                    const int ground = nearTop[static_cast<size_t>(col0)];
                    int trunk = 0; bool found = false;
                    for (int k = 0; k < 8; ++k) { if (kTrees[sprite][rowsT - 1][k] == '#') { trunk = k; found = true; break; } }
                    if (found) {
                        for (int ty = 0; ty < rowsT; ++ty) {
                            const char* row = kTrees[sprite][ty];
                            for (int tx = 0; tx < 7 && row[tx]; ++tx) {
                                if (row[tx] != '#') continue;
                                int sceneCol = (col0 - trunk + tx) % w;
                                if (sceneCol < 0) sceneCol += w;
                                const int c = 20 + sceneCol;
                                const int yT = ground - rowsT + ty;
                                ridgeFills[sceneIdx].push_back({nui::Rect{static_cast<float>(c - 20) * static_cast<float>(texel),
                                                                          static_cast<float>(yT) * static_cast<float>(texel),
                                                                          static_cast<float>(texel) + 0.6f, static_cast<float>(texel) + 0.6f},
                                                               col(rd.color)});
                            }
                        }
                    }
                    col0 += 14 + static_cast<int>(std::floor(rng.next() * 30.0));
                }
            }
        }
        // 6) 山间萤火虫：位置/相位/颜色同样只由固定 RNG 决定，与动态时间无关，缓存为光晕/光点命令
        const int flyCount = static_cast<int>(std::round(static_cast<double>(w) / 36.0));
        for (int i = 0; i < flyCount; ++i) {
            const double fx = rng.next() * w;
            const double fy = horizon + land * (0.3 + rng.next() * 0.6);
            const double phase = rng.next() * 6.283185307;
            const double blink = 0.6 + rng.next() * 0.9;
            const double pulse = 0.45 + 0.55 * (0.5 + 0.5 * std::sin(time * blink + phase));
            (void)pulse;
            const float px = static_cast<float>(fx * texel);
            const float py = static_cast<float>(fy * texel);
            fireflies[sceneIdx].push_back({px, py, col(0xffd98c, dark ? 0.12f : 0.16f), col(0xffe4a8, dark ? 0.72f : 0.6f),
                                          col(0xfff6d4, dark ? 0.95f : 0.8f), nui::Rect{px - 1, py - 1, 2, 2}});
        }
    }
    for (const auto& fill : ridgeFills[sceneIdx]) {
        if (!xVisible(fill.rect.x, fill.rect.w)) continue;
        gfx_.Fill(fill.rect, fill.color);
    }
    // 6) 山间萤火虫：暖黄小光点 + 光晕（位置与颜色来自缓存）
    for (const auto& fly : fireflies[sceneIdx]) {
        if (!xVisible(fly.x - 5.0f, 10.0f)) continue;
        gfx_.FillCircle(fly.x, fly.y, 5.0f, fly.halo);
        gfx_.FillCircle(fly.x, fly.y, 2.0f, fly.core);
        gfx_.Fill(fly.spark, fly.sparkColor);
    }
    // 7) 雨天场景：三层深度的细雨（近处快而亮长，远处慢而淡短），带霓虹蓝/粉/青色调
    if (rain) {
        struct Drop { double x, speed, len, alpha; int depth; unsigned hue; };
        static std::vector<Drop> drops;
        if (drops.empty()) {
            Rng rr(1337u);
            for (int i = 0; i < 130; ++i) {
                Drop d;
                d.x = rr.next(); d.depth = i % 3; rr.next();
                d.speed = (d.depth == 0 ? 0.42 : d.depth == 1 ? 0.72 : 1.12) * (0.85 + rr.next() * 0.3);
                d.len = d.depth == 0 ? 7.0 + rr.next() * 5.0 : d.depth == 1 ? 14.0 + rr.next() * 8.0 : 26.0 + rr.next() * 14.0;
                d.alpha = d.depth == 0 ? 0.22 + rr.next() * 0.10 : d.depth == 1 ? 0.34 + rr.next() * 0.14 : 0.50 + rr.next() * 0.22;
                const double pick = rr.next();
                d.hue = pick < 0.42 ? 0x8ab6ff : pick < 0.78 ? 0xff8fe0 : 0x8ef0ff;
                drops.push_back(d);
            }
        }
        const double rainTime = animate ? rawTime * static_cast<double>(speedPercent) / 100.0 : 0.0;
        const float rainAlpha = dark ? 1.0f : 0.55f;
        for (const auto& d : drops) {
            const double span = H + d.len + 40.0;
            double yy = std::fmod(rainTime * d.speed * 240.0 + d.x * span * 3.7, span);
            if (yy < 0) yy += span;
            const float x = static_cast<float>(d.x) * W + static_cast<float>(rainTime * d.speed * 32.0);
            const float wrappedX = static_cast<float>(std::fmod(static_cast<double>(x), static_cast<double>(W)));
            const float y = static_cast<float>(yy) - static_cast<float>(d.len);
            const float thick = d.depth == 0 ? 1.0f : d.depth == 1 ? 1.3f : 1.8f;
            if (xVisible(wrappedX, thick))
                gfx_.Fill(nui::Rect{wrappedX, y, thick, static_cast<float>(d.len)}, col(d.hue, static_cast<float>(d.alpha) * rainAlpha));
            if (d.depth == 2) {
                if (xVisible(static_cast<float>(wrappedX + d.len * 0.12), thick * 0.8f))
                    gfx_.Fill(nui::Rect{static_cast<float>(wrappedX + d.len * 0.12), y + static_cast<float>(d.len), thick * 0.8f, 5.0f}, col(d.hue, static_cast<float>(d.alpha * 0.45) * rainAlpha));
            }
        }
    }
}

}  // namespace voxel::native
