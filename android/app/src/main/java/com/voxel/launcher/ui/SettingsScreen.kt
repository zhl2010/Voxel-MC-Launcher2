package com.voxel.launcher.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.voxel.launcher.BuildConfig
import com.voxel.launcher.LauncherViewModel
import com.voxel.launcher.bridge.NativeBridge

@Composable
fun SettingsScreen(vm: LauncherViewModel) {
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 18.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        GlassCard(Modifier.fillMaxWidth(), padding = 20.dp) {
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Eyebrow("ABOUT")
                Text("Voxel Launcher " + BuildConfig.VERSION_NAME, color = VoxelColors.Text, fontSize = 20.sp, fontWeight = FontWeight.Bold)
                Text("Android 移植版 · arm64-v8a · Android 8.0+", color = VoxelColors.Muted, fontSize = 12.sp)
                Spacer(Modifier.height(8.dp))
                InfoRow("JNI 原生模块", NativeBridge.nativeVersion())
                InfoRow("C++ 核心", runCatching { NativeBridge.nativeCryptoVersion() }.getOrDefault("原生库不可用"))
                InfoRow("应用包名", BuildConfig.APPLICATION_ID)
                InfoRow("版本代码", BuildConfig.VERSION_CODE.toString())
            }
        }
        GlassCard(Modifier.fillMaxWidth(), padding = 20.dp) {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Eyebrow("STORAGE")
                Text("游戏目录与运行环境", color = VoxelColors.Text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
                InfoRow("游戏目录", vm.storagePath)
                InfoRow("运行环境目录", vm.runtimePath)
                InfoRow(
                    "Android Java 运行时",
                    if (vm.installedRuntimes.isEmpty()) "尚未解压" else "已安装 JRE " + vm.installedRuntimes.joinToString(" / "),
                    if (vm.installedRuntimes.isEmpty()) VoxelColors.Warning else VoxelColors.Accent,
                )
                Text("运行时从 APK 内置的 tar.xz 资产解压到应用私有目录，并自动修补 Android 所需的 AWT/JSound 本机库。最新 Minecraft 26.4.1 需要 JRE 25，并已接入 SDL3 窗口桥；较旧的 1.21.x 可使用 JRE 21 与 GLFW/GL4ES 路径。两者最终渲染都经 GL4ES/OpenGL ES。", color = VoxelColors.Muted, fontSize = 12.sp, lineHeight = 18.sp)
                if (vm.runtimeInstallRunning) {
                    Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(VoxelColors.PanelSoft).padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                            Text(vm.runtimeInstallStage + " · " + vm.runtimeInstallDetail, modifier = Modifier.weight(1f), color = VoxelColors.TextSoft, fontSize = 12.sp, maxLines = 1)
                            Text(vm.runtimeInstallProgress.toString() + "%", color = VoxelColors.Accent, fontSize = 12.sp, fontWeight = FontWeight.Bold)
                        }
                        Box(Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(3.dp)).background(VoxelColors.Line)) {
                            Box(Modifier.fillMaxWidth((vm.runtimeInstallProgress.coerceIn(0, 100) / 100f).coerceAtLeast(0.01f)).height(6.dp).background(VoxelColors.Accent))
                        }
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                            OutlineAction("取消安装", { vm.cancelRuntimeInstall() })
                        }
                    }
                } else {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                        OutlineAction("安装 JRE 17", { vm.installRuntime(17) })
                        OutlineAction("安装 JRE 21", { vm.installRuntime(21) })
                        OutlineAction("安装 JRE 25", { vm.installRuntime(25) })
                    }
                }
                Text("当前版本使用应用私有目录，不需要存储权限；下载的版本、模组与运行时都放在这里。", color = VoxelColors.Muted, fontSize = 12.sp, lineHeight = 18.sp)
                Spacer(Modifier.height(4.dp))
                OutlineAction("重新加载版本清单", { vm.loadVersions() })
            }
        }
        GlassCard(Modifier.fillMaxWidth(), padding = 20.dp) {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Eyebrow("LICENSE")
                Text("GNU GPL v3 或更新版本", color = VoxelColors.Text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
                Text("SPDX: GPL-3.0-or-later", color = VoxelColors.Accent, fontSize = 12.sp)
                Text("Copyright (C) 2026 zhl2010", color = VoxelColors.Muted, fontSize = 12.sp)
                Text("本项目允许按 GPL 条款使用、研究、修改和分发，包括商业用途。分发软件或修改版时须提供对应源码、保留版权与许可声明，并继续按 GPL 授权。", color = VoxelColors.TextSoft, fontSize = 12.sp, lineHeight = 18.sp)
                Text("Android 运行层集成 Fold Craft Launcher 1.3.5.6（GPLv3）的 JRE/LWJGL/GL4ES/pojavexec 组件，以及 OpenJDK、LWJGL、OpenAL、MobileGlues 等开源许可；完整声明位于 APK 的 assets/licenses 与仓库 LICENSE-FCL-GPLv3.txt。", color = VoxelColors.Muted, fontSize = 11.sp, lineHeight = 17.sp)
                Spacer(Modifier.height(4.dp))
                OutlineAction("重新查看许可与使用须知", { vm.showAgreement = true })
            }
        }
    }
}
