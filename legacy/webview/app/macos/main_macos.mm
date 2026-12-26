// Voxel MC Launcher 2 —— macOS（Cocoa + WKWebView）桌面宿主入口。
//
// 与 Linux GTK 宿主使用同一套内嵌前端（legacy/webview/src）、同一套 Bridge/Commands 与内核。
// 为什么 macOS 不直接用 GTK3：Homebrew 的 gtk+3 只提供 arm64 瓶装，webkitgtk 只有 Linux
// 瓶装；在 macOS 上使用系统自带的 WKWebView 才是零额外运行时依赖的原生方案。
//
// 线程模型：页面 -> 宿主通过 WKScriptMessageHandler（window.webkit.messageHandlers.voxel），
// 宿主 -> 页面通过 evaluateJavaScript 调 window.__voxelReceive(...)；所有 UI 操作切回主队列。

#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>

#include "app/bridge.h"
#include "app/commands.h"
#include "core/dirs.h"
#include "core/fs.h"
#include "core/util.h"
#include "launch/launch.h"
#include "platform/os.h"
#include "../assets.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

const char* kBootstrapScript =
    "(function(){"
    "var queue=[];"
    "window.__voxelReceive=function(text){"
    "  if(window.__voxelDispatch){window.__voxelDispatch(text);}else{queue.push(text);}"
    "};"
    "window.__voxelFlush=function(fn){"
    "  window.__voxelDispatch=fn;"
    "  while(queue.length){fn(queue.shift());}"
    "};"
    "})();";

bool SafeRelative(const std::string& name) {
    if (name.empty()) return false;
    if (name.find("..") != std::string::npos) return false;
    if (name.front() == '/') return false;
    return true;
}

std::string StdString(NSString* text) {
    if (!text) return std::string();
    const char* utf8 = [text UTF8String];
    return utf8 ? std::string(utf8) : std::string();
}

NSString* NativeString(const std::string& text) {
    NSString* value = [[NSString alloc] initWithBytes:text.data()
                                               length:text.size()
                                             encoding:NSUTF8StringEncoding];
    return value ? value : @"";
}

}  // namespace

// ------------------------------------------------------------------ voxel:// 内嵌资源

@interface VoxelSchemeHandler : NSObject <WKURLSchemeHandler>
@end

@implementation VoxelSchemeHandler
- (void)webView:(WKWebView*)webView
    startURLSchemeTask:(id<WKURLSchemeTask>)task {
    (void)webView;
    NSURL* url = task.request.URL;
    NSString* path = url.path ?: @"";
    while ([path hasPrefix:@"/"]) path = [path substringFromIndex:1];
    NSString* decoded = [path stringByRemovingPercentEncoding] ?: path;
    if (decoded.length == 0) decoded = @"index.html";
    const std::string name = StdString(decoded);
    if (!SafeRelative(name)) {
        NSError* error = [NSError errorWithDomain:@"io.voxel.launcher"
                                             code:400
                                         userInfo:@{NSLocalizedDescriptionKey : @"非法资源路径"}];
        [task didFailWithError:error];
        return;
    }
    std::vector<unsigned char> data;
    std::wstring wideMime;
    if (!EmbeddedAsset(voxel::Utf8ToWide(name), data, wideMime)) {
        NSError* error = [NSError errorWithDomain:@"io.voxel.launcher"
                                             code:404
                                         userInfo:@{NSLocalizedDescriptionKey : @"资源不存在"}];
        [task didFailWithError:error];
        return;
    }
    NSData* body = data.empty() ? [NSData data]
                                : [NSData dataWithBytes:data.data() length:data.size()];
    NSString* mime = NativeString(voxel::WideToUtf8(wideMime));
    NSString* encoding = nil;
    if ([mime hasPrefix:@"text/"] || [mime rangeOfString:@"javascript"].location != NSNotFound) {
        encoding = @"utf-8";
    }
    NSURLResponse* response = [[NSURLResponse alloc] initWithURL:url
                                                        MIMEType:mime
                                           expectedContentLength:(NSInteger)data.size()
                                                textEncodingName:encoding];
    [task didReceiveResponse:response];
    [task didReceiveData:body];
    [task didFinish];
}

- (void)webView:(WKWebView*)webView
    stopURLSchemeTask:(id<WKURLSchemeTask>)task {
    (void)webView;
    (void)task;
}
@end

// ------------------------------------------------------------------ 页面传输层

class MacTransport;

@interface VoxelMessageHandler : NSObject <WKScriptMessageHandler>
{
    MacTransport* _owner;
}
- (instancetype)initWithOwner:(MacTransport*)owner;
@end

class MacTransport : public Transport {
  public:
    MacTransport(WKWebView* view, Bridge* bridge) : view_(view), bridge_(bridge) {}
    ~MacTransport() override { Detach(); }

    bool Attach() {
        if (!view_ || !bridge_) return false;
        WKUserContentController* ucc = [[view_ configuration] userContentController];
        if (!ucc) return false;
        handler_ = [[VoxelMessageHandler alloc] initWithOwner:this];
        [ucc addScriptMessageHandler:handler_ name:@"voxel"];
        attached_.store(true);
        return true;
    }

    void Detach() {
        attached_.store(false);
        if (handler_) {
            if (view_) {
                WKUserContentController* ucc = [[view_ configuration] userContentController];
                [ucc removeScriptMessageHandlerForName:@"voxel"];
            }
            handler_ = nil;
        }
        bridge_ = nullptr;
        view_ = nil;
    }

    // 任意线程可调用：切回主队列，在主线程持有的一次强引用 view 上执行 JS
    void SendJson(const std::string& json) override {
        if (!attached_.load()) return;
        WKWebView* view = view_;
        if (!view) return;
        const std::string script = "window.__voxelReceive(" + json + ");";
        dispatch_async(dispatch_get_main_queue(), ^{
            if (!attached_.load()) return;
            NSString* code = [[NSString alloc] initWithBytes:script.data()
                                                      length:script.size()
                                                    encoding:NSUTF8StringEncoding];
            if (!code) return;
            [view evaluateJavaScript:code completionHandler:nil];
        });
    }

    void PostToUi(std::function<void()> task) override {
        dispatch_async(dispatch_get_main_queue(), ^{
            try {
                task();
            } catch (...) {
            }
        });
    }

    void OnMessage(NSString* text) {
        if (!bridge_ || !text) return;
        const std::string utf8 = StdString(text);
        if (g_getenv("VOXEL_MAC_TRACE")) {
            std::fprintf(stderr, "[voxel-mac] page->host %.*s\n", 180, utf8.c_str());
            std::fflush(stderr);
        }
        nlohmann::json message = nlohmann::json::parse(utf8, nullptr, false);
        if (!message.is_discarded() && message.is_object()) bridge_->Dispatch(message);
    }

  private:
    WKWebView* __strong view_ = nil;
    VoxelMessageHandler* __strong handler_ = nil;
    Bridge* bridge_ = nullptr;
    std::atomic<bool> attached_{false};
};

@implementation VoxelMessageHandler
- (instancetype)initWithOwner:(MacTransport*)owner {
    self = [super init];
    if (self) _owner = owner;
    return self;
}
- (void)userContentController:(WKUserContentController*)userContentController
      didReceiveScriptMessage:(WKScriptMessage*)message {
    (void)userContentController;
    if (!_owner || !message) return;
    id body = message.body;
    if ([body isKindOfClass:[NSString class]]) {
        _owner->OnMessage((NSString*)body);
        return;
    }
    // WKWebView 会把页面 postMessage 的 JS 对象桥接为 NSDictionary / NSArray
    if (body && [NSJSONSerialization isValidJSONObject:body]) {
        NSError* error = nil;
        NSData* data = [NSJSONSerialization dataWithJSONObject:body options:0 error:&error];
        if (data && !error) {
            NSString* text = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
            _owner->OnMessage(text);
        }
    }
}
@end

// ------------------------------------------------------------------ 原生 Host 接口

class MacHost : public voxel::app::Host {
  public:
    MacHost(NSWindow* window, WKWebView* webview) : window_(window), webview_(webview) {}

    voxel::platform::WindowHandle Window() override { return (__bridge void*)window_; }
    const char* Platform() const override { return "macos"; }
    const char* Arch() const override {
#if defined(__arm64__) || defined(__aarch64__)
        return "arm64";
#else
        return "x64";
#endif
    }

    void ApplyZoom(int percent) override {
        if (!webview_) return;
        const int clamped = percent < 50 ? 50 : (percent > 200 ? 200 : percent);
        [webview_ setPageZoom:static_cast<CGFloat>(clamped) / 100.0];
    }

    void Minimize() override {
        if (window_) [window_ miniaturize:nil];
    }
    bool ToggleMaximize() override {
        if (!window_) return false;
        const bool zoomed = [window_ isZoomed];
        [window_ zoom:nil];
        return !zoomed;
    }
    void Close() override {
        if (window_) [window_ close];
    }
    bool ToggleFullscreen() override {
        if (!window_) return false;
        [window_ toggleFullScreen:nil];
        return ([window_ styleMask] & NSWindowStyleMaskFullScreen) != 0;
    }
    void BeginDrag(int button, double xRoot, double yRoot) override {
        (void)button;
        (void)xRoot;
        (void)yRoot;
        if (!window_) return;
        NSEvent* event = [NSApp currentEvent];
        if (event) [window_ performWindowDragWithEvent:event];
    }
    void OpenUrl(const std::wstring& url) override {
        NSString* text = NativeString(voxel::WideToUtf8(url));
        NSURL* nsurl = [NSURL URLWithString:text];
        if (nsurl) [[NSWorkspace sharedWorkspace] openURL:nsurl];
    }
    void OpenDirectory(const std::wstring& path) override {
        NSString* text = NativeString(voxel::WideToUtf8(path));
        NSURL* nsurl = [NSURL fileURLWithPath:text];
        if (nsurl) [[NSWorkspace sharedWorkspace] openURL:nsurl];
    }

  private:
    NSWindow* __strong window_ = nil;
    WKWebView* __strong webview_ = nil;
};

namespace {

std::wstring MacPickFile(voxel::platform::WindowHandle owner, const std::wstring& initial, int kind) {
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = kind != 0;
        panel.canChooseDirectories = kind == 0;
        panel.allowsMultipleSelection = NO;
        panel.canCreateDirectories = NO;
        panel.prompt = kind == 0 ? @"选择文件夹" : @"选择";
        if (kind == 1) {
            panel.message = @"选择 Java 可执行文件";
        } else if (kind == 2) {
            panel.message = @"选择 PNG 图片";
        } else {
            panel.message = @"选择文件夹";
        }
        if (!initial.empty() && voxel::fs::IsDirectory(initial)) {
            NSString* dir = NativeString(voxel::WideToUtf8(initial));
            panel.directoryURL = [NSURL fileURLWithPath:dir];
        }
        if ([panel runModal] == NSModalResponseOK) {
            NSURL* url = panel.URL;
            if (url && url.path) return voxel::Utf8ToWide(StdString(url.path));
        }
        return std::wstring();
    }
}

}  // namespace

// ------------------------------------------------------------------ 应用委托

@interface VoxelAppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate, WKUIDelegate, WKNavigationDelegate>
- (BOOL)start;
@end

@implementation VoxelAppDelegate {
    NSWindow* __strong _window;
    WKWebView* __strong _webView;
    VoxelSchemeHandler* __strong _scheme;
    MacHost* _host;
    std::shared_ptr<Bridge> _bridge;
    std::unique_ptr<MacTransport> _transport;
    std::unique_ptr<voxel::app::Commands> _commands;
    BOOL _stopped;
}

- (void)buildMenu {
    NSMenu* mainMenu = [[NSMenu alloc] init];
    NSMenuItem* appItem = [[NSMenuItem alloc] init];
    [mainMenu addItem:appItem];
    NSMenu* appMenu = [[NSMenu alloc] initWithTitle:@"Voxel Launcher"];
    [appMenu addItemWithTitle:@"关于 Voxel Launcher"
                       action:@selector(orderFrontStandardAboutPanel:)
                keyEquivalent:@""];
    [appMenu addItem:[NSMenuItem separatorItem]];
    [appMenu addItemWithTitle:@"隐藏 Voxel Launcher" action:@selector(hide:) keyEquivalent:@"h"];
    [appMenu addItemWithTitle:@"退出 Voxel Launcher" action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = appMenu;

    NSMenuItem* editItem = [[NSMenuItem alloc] init];
    [mainMenu addItem:editItem];
    NSMenu* editMenu = [[NSMenu alloc] initWithTitle:@"编辑"];
    [editMenu addItemWithTitle:@"撤销" action:@selector(undo:) keyEquivalent:@"z"];
    [editMenu addItem:[NSMenuItem separatorItem]];
    [editMenu addItemWithTitle:@"剪切" action:@selector(cut:) keyEquivalent:@"x"];
    [editMenu addItemWithTitle:@"复制" action:@selector(copy:) keyEquivalent:@"c"];
    [editMenu addItemWithTitle:@"粘贴" action:@selector(paste:) keyEquivalent:@"v"];
    [editMenu addItemWithTitle:@"全选" action:@selector(selectAll:) keyEquivalent:@"a"];
    editItem.submenu = editMenu;
    [NSApp setMainMenu:mainMenu];
}

- (BOOL)start {
    _stopped = NO;
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    [self buildMenu];

    const NSWindowStyleMask mask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                   NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1240, 800)
                                         styleMask:mask
                                           backing:NSBackingStoreBuffered
                                             defer:NO];
    if (!_window) return NO;
    _window.title = @"Voxel Launcher";
    _window.delegate = self;
    _window.releasedWhenClosed = NO;
    [_window setMinSize:NSMakeSize(1020, 680)];
    [_window center];

    WKWebViewConfiguration* configuration = [[WKWebViewConfiguration alloc] init];
    WKUserContentController* controller = [[WKUserContentController alloc] init];
    NSString* bootstrapSource = [NSString stringWithUTF8String:kBootstrapScript];
    WKUserScript* bootstrap = [[WKUserScript alloc] initWithSource:bootstrapSource
                                                       injectionTime:WKUserScriptInjectionTimeAtDocumentStart
                                                    forMainFrameOnly:NO];
    [controller addUserScript:bootstrap];
    configuration.userContentController = controller;
    _scheme = [[VoxelSchemeHandler alloc] init];
    [configuration setURLSchemeHandler:_scheme forURLScheme:@"voxel"];

    _webView = [[WKWebView alloc] initWithFrame:[[_window contentView] bounds] configuration:configuration];
    if (!_webView) return NO;
    _webView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    _webView.navigationDelegate = self;
    _webView.UIDelegate = self;
    [_window.contentView addSubview:_webView];

    _host = new MacHost(_window, _webView);
    _bridge = std::make_shared<Bridge>();
    _transport = std::make_unique<MacTransport>(_webView, _bridge.get());
    if (!_transport->Attach()) return NO;
    _bridge->Attach(_transport.get());
    _commands = std::make_unique<voxel::app::Commands>(_bridge, *_host);
    _commands->Register();
    _host->ApplyZoom(_commands->Settings().value("uiScale", 100));

    [_window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    [_webView loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@"voxel://app/index.html"]]];
    return YES;
}

- (void)stop {
    if (_stopped) return;
    _stopped = YES;
    voxel::Launcher::Instance().Shutdown();
    if (_bridge) _bridge->Detach();
    _commands.reset();
    if (_transport) _transport->Detach();
    _transport.reset();
    _bridge.reset();
    delete _host;
    _host = nullptr;
    _webView = nil;
    _window = nil;
    _scheme = nil;
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
    (void)sender;
    return YES;
}
- (void)applicationWillTerminate:(NSNotification*)notification {
    (void)notification;
    [self stop];
}
- (void)windowWillClose:(NSNotification*)notification {
    (void)notification;
    [self stop];
}

- (void)webView:(WKWebView*)webView
    decidePolicyForNavigationAction:(WKNavigationAction*)navigationAction
                    decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler {
    (void)webView;
    NSURL* url = navigationAction.request.URL;
    NSString* scheme = url.scheme.lowercaseString ?: @"";
    if ([scheme isEqualToString:@"voxel"] || [scheme isEqualToString:@"about"]) {
        decisionHandler(WKNavigationActionPolicyAllow);
        return;
    }
    if (url && ([scheme isEqualToString:@"http"] || [scheme isEqualToString:@"https"] ||
                [scheme isEqualToString:@"mailto"])) {
        [[NSWorkspace sharedWorkspace] openURL:url];
    }
    decisionHandler(WKNavigationActionPolicyCancel);
}

- (WKWebView*)webView:(WKWebView*)webView
    createWebViewWithConfiguration:(WKWebViewConfiguration*)configuration
               forNavigationAction:(WKNavigationAction*)navigationAction
                    windowFeatures:(WKWindowFeatures*)windowFeatures {
    (void)webView;
    (void)configuration;
    (void)windowFeatures;
    NSURL* url = navigationAction.request.URL;
    NSString* scheme = url.scheme.lowercaseString ?: @"";
    if (url && ([scheme isEqualToString:@"http"] || [scheme isEqualToString:@"https"] ||
                [scheme isEqualToString:@"mailto"])) {
        [[NSWorkspace sharedWorkspace] openURL:url];
    }
    return nil;
}
@end

// ------------------------------------------------------------------ 入口

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    @autoreleasepool {
        VoxelAppDelegate* delegate = [[VoxelAppDelegate alloc] init];
        [NSApplication sharedApplication];
        NSApp.delegate = delegate;
        if (![delegate start]) return 1;
        voxel::detail::SetFilePickerHook(&MacPickFile);
        [NSApp run];
    }
    return 0;
}
