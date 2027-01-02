# 版权与许可说明

## 版权声明

Voxel Launcher 2（本仓库及其源码、文档、界面与相关素材）由 **zhl2010** 维护。

- 版权人：zhl2010
- 版权年份：2026
- 项目地址：<https://github.com/zhl2010/Voxel-MC-Launcher2>

## 许可证

本项目采用 **GNU General Public License v3.0 或更新版本（GPL-3.0-or-later）**，SPDX 标识为 `GPL-3.0-or-later`。

- 完整许可证文本：[LICENSE](LICENSE)
- 官方许可证说明：<https://www.gnu.org/licenses/gpl-3.0.html>

GPL 是 OSI 认可的自由／开源软件许可证。本项目允许按照 GPL 的条款使用、研究、修改、分发软件，包括商业用途；商业使用不需要向作者另行申请授权，但分发时必须履行 GPL 规定的义务。

## 你可以做什么

在遵守 GPLv3 或后续适用版本的前提下，你可以：

- 运行本软件，用于个人、教育、研究、公益或商业等目的；
- 阅读、研究、调试和修改源码；
- 制作衍生作品并分发本软件、修改版或衍生作品；
- 按 GPL 的条款收取分发费用或提供商业服务（但不得据此限制接收者依据 GPL 获得的权利）。

## 分发时必须遵守的 GPL 义务

分发本软件、修改版或衍生作品时，至少需要：

- 附带完整的对应源码，或提供 GPL 要求的有效源码获取方式；
- 附带本许可证文本，并保留原有版权声明、许可声明与免责声明；
- 明确标注修改过的文件及修改日期；
- 对基于本软件的衍生作品整体按 GPL 要求授权，不得附加限制接收者行使 GPL 权利的条款；
- 不删除、隐藏或篡改版权、作者署名与许可证声明。

以上为便于理解的摘要，不构成对 GPL 的替代；具体权利义务以 [LICENSE](LICENSE) 原文为准。

## 无担保声明

本软件按“现状”提供，不附带任何明示或默示的担保，包括适销性、特定用途适用性及不侵权担保。有关免责与责任限制的完整条款见 [LICENSE](LICENSE) 中 GPLv3 第 15、16 条。

## 作者承诺

**Voxel Launcher 2 作者 zhl2010 承诺：官方主线源码持续公开，并按 GPL-3.0-or-later 授权。**

- 官方主线不会转为闭源或改为专有许可；
- 任何人可以按照 GPL 的条款获取、研究、修改和分发官方源码；
- 作者不会要求个人用户或商业使用者另行购买“商业授权”才能行使 GPL 赋予的权利。

## 第三方组件

- `third_party/nlohmann/json.hpp`：nlohmann/json，保留其自身的 MIT 许可证与版权声明。
- 其余第三方组件（如存档的 WebView2 SDK）保留各自原有许可；若未来加入新依赖，以对应依赖的许可证为准。

### Android 运行层组件（GPL 合规集成）

Android 版在用户明确授权后集成以下开源运行组件，其许可证独立于本项目，并继续适用各自原许可证：

- **Fold Craft Launcher（FCL）1.3.5.6**：<https://github.com/FCL-Team/FoldCraftLauncher/tree/1.3.5.6>，GPL-3.0。Android 版复用了其打包的 Android JRE 资产（JRE 17/21/25，来源于 Android OpenJDK 构建）、修改版 LWJGL 3.4.1、GL4ES、OpenAL、JNA 以及 `libpojavexec` / `libfcl` 等原生启动与图形适配库，并对桥接类做了精简适配。完整许可证见 `LICENSE-FCL-GPLv3.txt` 与 APK 内 `assets/licenses/FCL-GPLv3.txt`。
- **OpenJDK**：随 JRE 分发的 OpenJDK 运行时按 GPLv2 with Classpath Exception 授权，许可文本见 APK 内 `assets/licenses/OpenJDK-GPLv2-CPE.txt`。
- **LWJGL / OpenAL / ShaderC / SPIRV-Cross / SDL2-compat / SDL3 / MobileGlues** 等：许可文本见 APK 内 `assets/licenses/` 下对应文件。

Android 运行层相关二进制与资产按 GPL-3.0-or-later 项目的分发要求随 APK 提供；本项目源码与 FCL 源代码均可从上述公开仓库获取。

## 贡献与 AI 辅助说明

本项目由作者提出需求、设计、审查、修改并持续维护；开发过程中有 AI 辅助编写部分代码。作者保留对项目整体、人工创作与修改部分的署名与许可权利，并持续人工审查和改进代码。贡献者提交的贡献，除非另有明确说明，均按本项目的 GPL-3.0-or-later 许可证提供。

## 联系

许可证问题、缺陷反馈或改进建议请通过 GitHub 联系维护者：[@zhl2010](https://github.com/zhl2010)。
