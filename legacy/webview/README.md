# legacy/webview —— 共享 Web 前端与 Linux GTK3 桌面宿主

本目录早期是旧版 WebView GUI。Windows 的 WebView2 宿主已经停止使用（Windows 当前是 `app/native/` 的 Direct2D 原生界面）；这里的内嵌 HTML/CSS/JS 前端与命令桥仍被 **Linux GTK3 桌面版**复用，因此目录整体保留在 `legacy/webview/` 路径下。

| 路径 | 状态与说明 |
| --- | --- |
| `src/`（`index.html`、`styles.css`、`app.js`、`voxel-api.js`） | Linux 桌面版共享的旧版 Web 前端；构建时由 `tools/gen_assets.cmake` 生成为 C++ 字节数组并编进二进制。风格较旧，不包含 Windows 原生后续新增的像素动态壁纸、液态玻璃、H-1a 真模糊。 |
| `app/linux/` | **受支持的 Linux 桌面宿主**：GTK3 + WebKit2GTK 4.1/4.0。`main_linux.cpp` 直接 `gtk_init → gtk_main`；`window_gtk.*` 无边框窗口；`webview_webkit.*` 自定义 `voxel://` 内嵌资源；`bridge_gtk.*` 页面脚本消息 ↔ Bridge；`dialogs_gtk.*` 原生文件选择器；`assets_linux.cpp` 资源查表。 |
| `app/webview.*`、`app/bridge_win.*`、`app/assets.*`、`app/assets.cpp` | 旧 Windows WebView2 宿主/共用资源接口，仅存档；Windows 不再构建。 |
| `main.cpp` | 旧 Windows WebView2 入口，仅存档。 |
| `tools/gen_assets.cmake` | 生成内嵌前端资源；Linux 目标使用。 |

## macOS 暂不提供桌面版

试验性的 Cocoa/WKWebView 宿主未经 Mac 编译验证，已按决定从主线移除，可在提交 `52e8a9a` 的历史中找回。Homebrew 的 `webkitgtk` 只有 Linux 瓶装，macOS 上不宜把 GTK3 + WebKitGTK 作为成品路线。macOS 目前仅使用 `voxel-cli` 命令行版。

## Linux 构建与调试

```bash
# Debian/Ubuntu 依赖 libgtk-3-dev libwebkit2gtk-4.1-dev libcurl4-openssl-dev libssl-dev
./build-linux-gtk.sh
VOXEL_GTK_TRACE=1 ./build/linux-gtk/voxel-2.6.1-linux-x64     # 可选：打印宿主启动阶段与桥消息摘要
```

前端开发可用 `VOXEL_DEV=1` 或 `--dev` 读取磁盘上的 `src/` 并启用 WebKit 开发者工具。

## 桥协议

- 页面 → 宿主：`window.webkit.messageHandlers.voxel.postMessage({id, cmd, args})`（JS 对象，不是字符串）。
- 宿主 → 页面：`window.__voxelReceive(JSON文本)`；文档开始前注入的 bootstrap 会先排队，等 `voxel-api.js` 调用 `window.__voxelFlush` 后按序交付。
- Linux WebKitGTK 的 `script-message-received` 回调参数是 `WebKitJavascriptResult*`，取出的 `JSCValue` 必须用 `jsc_value_to_json` 序列化对象；不要用 `jsc_value_to_string`（对象只会得到 `"[object Object]"`）。
- 宿主最终调用 `Bridge::Dispatch` 与 `voxel::app::Commands`，不依赖任何 Windows/WebView2 代码。
