// 原生界面外壳：标题栏 / 侧栏 / 七个页面 / 下载任务浮层。
//
// 界面完全用 Direct2D 自绘，数据全部走 app/commands.cpp 里那张命令表，
// 因此与 HTML 版共享同一套 core 逻辑（下载、校验、启动、账户、模组……）。
#pragma once

#include <windows.h>
#include <dwrite.h>

#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "app/commands.h"
#include "nui.h"

#include "api.h"
#include "local_transport.h"

class Bridge;

namespace voxel::native {

struct VersionRow {
    std::string id;
    std::string type;
    std::string releaseTime;
    std::string baseVersion;
    std::string loader;
    std::string loaderVersion;  // 实例实际使用的加载器版本（如 0.20.1）
    std::string isolation;
    std::string displayName;
    std::string icon;
    bool installed = false;
    bool local = false;
    bool isolated = false;
};

struct LoaderRow {
    std::string key;
    std::string label;
    std::string version;
    std::string detail;
    bool available = false;
    std::vector<std::string> versions;  // 可选的历史版本（含最新，从新到旧）
};

struct TaskRow {
    std::string taskId;
    std::string name;
    std::string detail;
    std::string error;
    double percent = 0;
    double speed = 0;
    bool finished = false;
    bool failed = false;
    ULONGLONG touchedAt = 0;
};

struct ContentRow {
    std::string name;
    std::string fileName;
    std::string loader;
    std::string scope;
    bool disabled = false;
    bool enabled = true;
    long long size = 0;
};

struct SearchRow {
    std::string projectId;
    std::string slug;
    std::string title;
    std::string description;
    std::string iconUrl;
    std::string author;
    std::string projectType;
    std::string source = "modrinth";  // modrinth / curseforge
    long long downloads = 0;
};

struct PackRow {
    std::string id;
    std::string name;
    std::string gameVersion;
    std::string loader;
    std::string source;
    int files = 0;
    bool fromManifest = false;
};

struct ModVersionRow {
    std::string id;
    std::string name;
    std::string versionNumber;
    std::string gameVersions;
    std::string loaders;
    std::string datePublished;
    Json dependencies = Json::array();
};
struct SessionRow {
    long long sessionId = 0;
    std::string id;  // 运行中的实例/版本 id（用于按实例判断，而不是全局阻塞）
    std::string name;
    std::string loader;
    std::string status;
};

class Shell {
  public:
    Shell(HWND hwnd, std::shared_ptr<Bridge> bridge, LocalTransport* transport);
    ~Shell();

    void Start();
    void Shutdown();

    void Paint();
    void Resize(int width, int height);
    void Mouse(UINT message, WPARAM wparam, LPARAM lparam);
    void Key(UINT message, WPARAM wparam, LPARAM lparam);
    void Characters(const std::wstring& text);
    void Ime(UINT message, WPARAM wparam, LPARAM lparam);
    void Tick();
    void Invalidate();
    void OnWindowActivationChanged();  // 失焦/恢复/最小化/还原时立即同步壁纸时钟并重绘

    // 诊断模式：启动时由宿主设置（--debug）。界面角落显示 DEBUG 胶囊，F12 开关调试叠层。
    void SetDebugMode(bool enabled);
    bool DebugMode() const { return debug_; }
    void ToggleDebugOverlay();

    bool InputBusy() const { return ui_.AnyFocus(); }
    void ClearInputFocus() { ui_.ClearFocus(); }

  private:
    enum class Page { Home, Versions, Content, Modpacks, Account, Settings, Logs };

    // ---- 数据加载
    void Bootstrap();
    void RefreshVersions(bool force);
    void RefreshLoaders();
    void RefreshInstalled();
    void RefreshModpacks();
    void RefreshSkin();
    void RefreshGameState();
    void SaveSettings(const Json& patch);
    void SaveSetting(const std::string& key, const Json& value);

    // ---- 动作
    void SelectVersion(const std::string& id);
    void Launch();
    void InstallSelected();
    void VerifySelected();
    void VerifyVersion(const std::string& id);
    void InstallLoader(const std::string& loaderKey);
    // 该版本是否正在下载、校验或安装加载器；进行期间禁止被选为当前版本或启动。
    bool IsVersionBusy(const std::string& id) const;
    const LoaderRow* SelectedLoader() const;
    void InstallProject(const SearchRow& row, const std::string& versionId = std::string());
    void OpenModVersions(const SearchRow& row, bool keepHistory = false);
    void ConfirmModDependencies();
    void StartModInstall();
    void ToggleLocalItem(const ContentRow& row, bool enabled);
    void RemoveLocalItem(const ContentRow& row);
    void ImportModpack(const std::string& path);
    void OpenContentManager(const std::string& versionId);
    void RefreshManagedContent();
    void ToggleManagedItem(const ContentRow& row, bool enabled);
    void RemoveManagedItem(const ContentRow& row);
    void LoginOffline();
    void LoginMicrosoft(bool useEmail = true);
    void LoginMicrosoftBrowser();
    void LoginExternal();
    void ShowToast(const std::string& message, bool error = false);

    // ---- 事件
    void OnEvent(const std::string& name, const Json& payload);
    void OnGameEvent(const std::string& type, const Json& data);
    // 在后台调用真正开始前先登记任务行：被同实例互斥锁/排队阻塞、尚未产出进度事件的下载也会立即显示。
    void BeginTask(const std::string& taskId, const std::string& detail = "等待下载…");
    void UpdateTask(const Json& data);
    void FinishTask(const std::string& taskId, bool ok, const std::string& error = std::string());
    void AddLog(const std::string& level, const std::string& message);

    // ---- 绘制
    void AdvanceSceneryClock();  // 仅在前台/未最小化/允许动画时推进壁纸时钟；暂停时冻结而非跳帧
    // forGlassBase=true 时按未滚动、静态的基准场景绘制，供玻璃模糊底图缓存
    void DrawScenery(bool forGlassBase = false);
    // 绘制单个壁纸场景；offsetX 为单页走马灯横向滚动偏移（逻辑像素）
    void DrawSceneryScene(const std::string& scene, float offsetX, bool animate, int speedPercent);
    void DrawPlainBackground();  // 关闭壁纸时的纯色/多段渐变背景（跟随强调色或手动色标）
    void ApplyGlassTheme();      // 按液态玻璃设置刷新主题面板的透明度/染色/描边高光  // Horizon 风格像素日落背景（渐变天空/落日/云/山脊/萤火虫）
    void DrawTitlebar(nui::Rect bar);
    void DrawSidebar(nui::Rect bar);
    void DrawSidebarTasks(nui::Rect area);
    void DrawTasks(nui::Rect content);
    void DrawToasts(nui::Rect content);
    void DrawBoot();
    // 首次启动的协议确认弹层：全窗模态，阻止底层控件响应，同意后持久化标记。
    void DrawAgreementModal(nui::Rect full);
    void DrawDebugOverlay(nui::Rect content);
    // 自绘小叉号/图标关闭按钮：统一悬停渐显、上浮 1px、按下下沉；返回是否点击
    bool DrawCloseButton(const std::string& id, nui::Rect r, float iconInset = 7.0f);
    void DrawIconPicker(nui::Rect content);
    void DrawLoaderVersionPicker(nui::Rect content);
    void DrawModPicker(nui::Rect content);
    void DrawContentManager(nui::Rect content);
    void ApplyVersionIcon(const std::string& versionId, const std::string& iconKey);

    void PageHome(nui::Rect area);
    void PageVersions(nui::Rect area);
    // 版本详情 / 编辑面板：下载页与已安装页共用；installedMode 下只给已安装实例相关的项
    void VersionPanel(nui::Rect panel, const VersionRow* row, bool installedMode);
    void PageContent(nui::Rect area);
    void PageModpacks(nui::Rect area);
    void PageAccount(nui::Rect area);
    void PageSettings(nui::Rect area);
    void PageLogs(nui::Rect area);

    // ---- 小工具
    // 网页版的 page-head：竖条 + 等宽大写字眉 + 大号粗标题（+ 说明），返回用掉的高度
    float PageHead(nui::Rect area, const std::string& eyebrow, const std::wstring& title,
                   const std::string& subtitle);
    nui::Rect Panel(nui::Rect area, float height);
    void SectionTitle(nui::Rect row, const std::string& title, const std::string& hint);
    const VersionRow* CurrentVersion() const;
    const VersionRow* FindVersion(const std::string& id) const;
    // 头像位图：本地上传皮肤 / 在线账户皮肤（Microsoft、Yggdrasil）/ 内置默认皮肤
    ID2D1Bitmap* AvatarBitmap();
    void DrawAvatarHead(nui::Rect dst);
    std::string CurrentVersionId() const;
    std::string CurrentGameVersion() const;
    std::string CurrentLoader() const;
    // 内容页的筛选与安装目标：留空时跟随当前版本
    std::string ContentGameVersion() const;
    std::string ContentLoader() const;
    std::string ContentTarget() const;
    std::string DisplayNameOf(const VersionRow& row) const;
    std::string FormatSpeed(double bytesPerSecond) const;
    std::string FormatBytes(long long bytes) const;
    void EnsureBooted();

    HWND hwnd_ = nullptr;
    std::shared_ptr<Bridge> bridge_;
    LocalTransport* transport_ = nullptr;
    std::unique_ptr<Api> api_;
    std::unique_ptr<voxel::app::Host> host_;
    std::unique_ptr<voxel::app::Commands> commands_;

    nui::Gfx gfx_;
    nui::Ui ui_;
    nui::Input input_;
    nui::Theme theme_;
    int width_ = 1240;
    int height_ = 800;

    Page page_ = Page::Home;
    Page paintedPage_ = Page::Home;      // 上一帧绘制的页面，用于检测切页方向
    ULONGLONG pageTransitionStart_ = 0;  // 切页缓动起点（0 = 无过渡）
    float pageTransitionDir_ = 1.0f;     // 目标页相对上一页的横向方向：+1 从右滑入，-1 从左滑入
    bool booted_ = false;
    bool booting_ = false;
    bool agreementAccepted_ = false;  // 来自 settings.agreementAccepted；false 时首次启动弹出协议
    std::string bootError_;
    std::string statusText_;

    Json settings_ = Json::object();
    unsigned settingsSaveRevision_ = 0;  // 乐观保存序号：只接受最后一次保存的服务端回包，避免旧回包把刚切的设置倒回去
    Json appInfo_ = Json::object();
    Json account_ = Json::object();
    Json gameState_ = Json::object();
    Json skin_ = Json::object();
    std::string onlineFace_;      // skin_face 返回的在线皮肤 data URL（Microsoft / Yggdrasil）
    unsigned skinRequest_ = 0;    // 防止旧账户的慢请求覆盖新账户的头像

    std::vector<VersionRow> versions_;
    std::vector<LoaderRow> loaders_;
    unsigned loaderRequest_ = 0;  // 丢弃过期的加载器清单响应（连续切换版本时防止旧结果覆盖）
    std::vector<TaskRow> tasks_;
    std::map<std::string, std::string> taskDisplayNames_;  // taskId -> 真实项目标题（不把远端 ID 直接显示给用户）
    std::set<std::string> dismissedTaskIds_;  // 用户点过「清除」的任务：忽略后续进度事件，直到重新发起同类任务
    std::vector<ContentRow> content_;
    // 实例内容管理（独立弹层，由已安装页的版本面板打开；与下载页搜索状态完全分离）
    bool contentManagerOpen_ = false;
    std::string contentManagerVersion_;
    std::string contentManagerTab_ = "mod";
    std::vector<ContentRow> managedContent_;
    bool managedContentLoading_ = false;
    unsigned managedContentRequest_ = 0;
    std::vector<SearchRow> search_;
    std::vector<PackRow> packs_;
    std::vector<SessionRow> sessions_;
    std::vector<std::string> logs_;
    // 运行日志页排版缓存：日志变动（revision 变化）或窗口可用宽度变化时才重新解析与测量折行
    struct LogRowCache {
        std::string clock;
        std::string level;
        std::string message;
        bool isError = false;
        float h = 0.0f;
    };
    std::vector<LogRowCache> logRowCache_;
    unsigned long long logsRevision_ = 1;
    unsigned long long logRowCacheRevision_ = 0;
    float logRowCacheWidth_ = -1.0f;
    float logRowCacheTotalH_ = 0.0f;
    // 诊断日志文件句柄：整个会话复用，避免每条日志都 fopen/fclose；缓冲后逐行 flush 保证崩溃时也能看到。
    std::FILE* nativeLogFile_ = nullptr;
    bool nativeLogOpened_ = false;
    std::map<std::string, std::string> iconCache_;   // iconUrl → dataURL
    std::set<std::string> iconPending_;

    int versionsTab_ = 0;              // 0 版本下载 / 1 已安装 / 2 内容
    std::string versionType_ = "release";  // 正式版 / 快照 / 远古 / 全部
    std::string contentGameVersion_;   // 内容页游戏版本筛选，空 = 跟随当前版本
    std::string contentLoader_;        // 内容页加载器筛选，空 = 跟随当前版本
    int contentField_ = -1;            // 内容页打开的下拉：0 游戏版本 1 加载器 2 实例
    nui::Rect popupRect_{};            // 上一帧下拉面板的位置，点外面收起
    nui::Rect fieldRects_[3]{};        // 上一帧三个字段的位置，判断点击是否落在字段上
    // 设置页数字项：输入框缓冲、已落盘的值、拖动中待保存的值
    std::map<std::string, std::string> numberBuf_;
    std::string accentColorInput_;        // 主题强调色自定义颜色代码输入框
    std::string accentColorInputSynced_;  // 上次同步到输入框的 accentColor
    std::map<std::string, int> appliedNum_;
    std::string pendingNumKey_;
    int pendingNumValue_ = 0;
    UINT timerMs_ = 1000;              // 当前重绘定时器间隔，避免每帧重启定时器
    std::string selectedVersion_;
    std::string selectedLoader_ = "vanilla";  // 下载页当前选中的加载器（选项卡片，点主按钮才开始安装）
    std::string selectedLoaderVersion_;  // 已选加载器具体版本；空 = 默认最新版
    bool loaderVersionPickerOpen_ = false;  // 加载器版本选择弹窗
    std::string loaderInstallPendingId_;  // 正在安装的加载器目标实例；非空时阻止重复点击并发安装
    // 正在下载/校验/安装加载器的版本 id。任务列表可被用户清除或标记取消，
    // 这份集合只在后台回调真正结束后才移除，避免取消尚未落盘时误允许启动或重复安装。
    std::set<std::string> busyVersions_;
    std::string installedSelected_;    // 已安装页右侧面板正在编辑的版本
    std::string panelBufferId_;        // 面板上次同步过的版本，用于刷新名字输入框
    std::string versionFilter_;
    std::string renameBuffer_;
    std::string contentTab_ = "mod";
    std::string contentSource_ = "modrinth";  // 内容搜索来源：Modrinth / CurseForge
    std::string contentQuery_;
    std::string contentTarget_;
    std::string contentLoadedKey_ = "\x01";  // 已加载搜索结果对应的 tab|gameVersion|loader 筛选键
    std::string contentLoadedQuery_;  // 已加载搜索对应关键词（空 = 默认热门）
    unsigned searchRequest_ = 0;
    int contentPage_ = 1;         // 内容搜索当前页（每页 20 条，服务端分页）
    int contentLoadedPage_ = 1;   // 已发起/已加载的页码
    int contentTotal_ = 0;        // 后端返回的匹配总数
    std::string packQuery_;
    std::string packLoadedQuery_ = "\x01";  // 整合包已加载搜索关键词（空 = 默认热门）
    unsigned packSearchRequest_ = 0;
    int packPage_ = 1;
    int packLoadedPage_ = 1;
    int packTotal_ = 0;
    std::string importName_;
    std::string pendingPackPath_;
    std::string offlineName_;
    std::string msEmail_;         // Microsoft 登录可选邮箱：仅作为 login_hint，不写入磁盘
    std::string extServer_ = "https://littleskin.cn/api/yggdrasil";
    std::string extUser_;
    std::string extPass_;
    std::string deviceUrl_;
    std::string deviceCode_;
    bool deviceUrlOpened_ = false;
    std::string launchPhase_;
    double launchProgress_ = 0.0;  // 启动进度 0..1，由阶段事件与启动下载任务进度共同推进
    std::string launchVersion_;    // 当前启动准备对应的实例 id
    std::string iconPickerVersion_;  // 正在选择图标的版本 id；空表示弹层关闭
    // Modrinth 模组版本选择与依赖确认弹窗
    bool modPickerOpen_ = false;
    std::string modPickerLoadingProject_;
    std::string modPickerTitle_;
    std::string modPickerTarget_;
    SearchRow modPickerRow_;
    std::vector<ModVersionRow> modVersions_;
    std::string modSelectedVersion_;
    bool modDepsConfirm_ = false;
    // 从前置跳转时的返回路径：back 栈保存上一个项目的版本弹窗，安装成功后逐层返回。
    std::vector<SearchRow> modPickerBack_;
    unsigned modPickerRequest_ = 0;  // 丢弃已关闭/已切换弹窗的过期版本列表回包
    std::string toast_;
    bool toastError_ = false;
    ULONGLONG toastAt_ = 0;
    bool versionsLoading_ = false;
    bool versionsReloadPending_ = false;  // 版本清单在途时又收到强制刷新（如删除当前版本），本轮结束后补刷一次
    bool installedReloadPending_ = false; // 本地内容列表同 key 请求在途时又发生启停/安装，完成后补拉一次
    bool modpacksLoading_ = false;
    bool modpacksReloadPending_ = false;  // 整合包列表在途时又发生导入/安装，完成后补拉一次
    std::string installedInFlightKey_;   // 同一个 版本+类型 的本地内容请求仍在执行时不重复发起
    unsigned installedRequest_ = 0;
    std::string loaderInFlightKey_;     // 同一个 mcVersion 的加载器列表请求仍在执行时不重复发起
    std::string loadersKey_;            // 当前 loaders_ 对应的 mcVersion，切版本时清空旧清单
    bool loadersLoading_ = false;       // 正在获取加载器清单（界面显示骨架并禁用主按钮）
    bool searchLoading_ = false;
    bool contentLoading_ = false;
    bool authPending_ = false;
    bool launchPending_ = false;
    bool dragTitlebar_ = false;
    bool debug_ = false;          // --debug / VOXEL_DEBUG=1
    bool debugOverlay_ = false;   // 调试叠层，F12 开关
    std::string debugPage_;       // 调试叠层显示的当前页 id（Paint 时更新，避免枚举跨文件暴露）
    ULONGLONG lastPaintAt_ = 0;   // 上一帧绘制结束时间，算帧间隔

    // 系统 CPU 占用采样（GetSystemTimes 差分，任务管理器风格的历史柱状图；每秒采样一次）
    void SampleCpuUsage();
    double cpuPercent_ = -1.0;            // <0 表示还没完成第一次差分
    ULONGLONG cpuLastSample_ = 0;
    unsigned long long cpuPrevIdle_ = 0;
    unsigned long long cpuPrevKernel_ = 0;
    unsigned long long cpuPrevUser_ = 0;
    std::vector<float> cpuHistory_;       // 最近若干次采样百分比（最多 48 个）

    // 硬件型号与 GPU 占用：型号在启动时读取一次；GPU 用 Windows 性能计数器 GPU Engine 采样。
    void InitHardwareInfo();
    void SampleGpuUsage();
    std::string cpuName_ = "未知处理器";
    std::string gpuName_ = "未检测到独立显卡";
    double gpuPercent_ = -1.0;            // <0 表示仍在等待第二个计数器样本
    ULONGLONG gpuLastSample_ = 0;
    std::vector<float> gpuHistory_;       // 最近若干次 GPU 利用率采样（最多 48 个）
    std::vector<unsigned char> gpuSampleBuffer_;  // 复用 PDH 计数器数组缓冲，避免每秒堆分配
    void* gpuQuery_ = nullptr;            // PDH_HQUERY（延迟创建，失败时保持为空并自动回退为不可用）
    void* gpuCounter_ = nullptr;          // PDH_HCOUNTER: \GPU Engine(*)\Utilization Percentage
    double frameMs_ = 0;          // 最近一次 Paint 耗时（毫秒）
    double frameIntervalMs_ = 0;  // 最近两次 Paint 的间隔（毫秒）
    // 液态玻璃真模糊（H-1a）：由 ApplyGlassTheme 按当前设置刷新，Paint 据此决定是否抓取背景
    int glassBlurPx_ = 0;          // 当前模糊强度 0..40（0=关闭）
    bool glassTranslucent_ = false; // 方框是否真的能透出背景（透明度 <100%）
    bool glassBackdropUsed_ = false; // 本帧是否用上了模糊底图（供 F12 诊断叠层显示）
    double glassBlurMs_ = 0;       // 最近一次背景抓取+模糊+上传耗时（毫秒）
    // 模糊底图缓存：静态壁纸只算一次；动态壁纸按约 50ms 节奏更新（15~20Hz），
    // 中间帧直接复用已有底图，避免每帧都做离屏重绘 + CPU 模糊造成卡顿。
    bool glassCacheValid_ = false;
    std::string glassCacheKey_;
    ULONGLONG glassCacheTime_ = 0;
    bool glassFallbackLogged_ = false; // 回退日志只写一次，避免每帧刷日志
    bool glassActiveLogged_ = false;   // 本进程首次真正启用真模糊时写一条诊断日志
    bool glassDiagLogged_ = false;     // --debug 下记录一次玻璃状态判定依据
    int glassPerfSamples_ = 0;         // --debug 下采样前几帧真实耗时（帧总耗时 / 其中玻璃计算）
    // 壁纸动画时钟（M-2）：只累计真正允许动画的帧间隔，暂停时冻结而不是继续读系统时间
    unsigned long long sceneryTimeMs_ = 0;
    float sceneryShiftPx_ = 0.0f;  // 单页走马灯当前横向滚动像素（供玻璃底图同步偏移）
    ULONGLONG sceneryLastTick_ = 0;
    bool sceneryClockRunning_ = false;
    bool sceneryAnimating_ = false;
    // 设置页 HSV 滑杆原始状态（M-3）：S=0 或 V=0 时 RGB 无法表示色相，保留用户拖过的 H/S/V
    float bgHsvH_ = 0.0f, bgHsvS_ = 0.0f, bgHsvV_ = 0.0f;
    std::string bgHsvHex_;
    bool bgHsvValid_ = false;
};

}  // namespace voxel::native
