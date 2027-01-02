package com.voxel.launcher.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.voxel.launcher.LauncherViewModel
import com.voxel.launcher.data.ContentDependency
import com.voxel.launcher.data.ContentVersion

@Composable
fun ContentInstallDialog(vm: LauncherViewModel) {
    val item = vm.pickerItem ?: return
    val selected = vm.pickerVersions.firstOrNull { it.id == vm.pickerSelectedVersionId }
    val missing = vm.pickerDependencies.filter { it.dependencyType == "required" && !it.installed }
    val satisfied = vm.pickerDependencies.filter { it.dependencyType == "required" && it.installed }
    val optional = vm.pickerDependencies.filter { it.dependencyType == "optional" }
    val incompatible = vm.pickerDependencies.filter { it.dependencyType == "incompatible" }
    Dialog(
        onDismissRequest = { if (!vm.contentInstallRunning) vm.closeContentPicker() },
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnBackPress = !vm.contentInstallRunning, dismissOnClickOutside = false),
    ) {
        Box(
            Modifier.fillMaxSize().background(Color.Black.copy(alpha = 0.72f)).padding(14.dp),
            contentAlignment = Alignment.Center,
        ) {
            GlassCard(Modifier.fillMaxWidth().widthIn(max = 680.dp).heightIn(max = 720.dp), padding = 18.dp) {
                Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        if (vm.pickerCanGoBack) {
                            OutlineAction("‹ 返回", { vm.backContentPicker() }, enabled = !vm.contentInstallRunning && !vm.contentInstallRunning)
                            Spacer(Modifier.width(2.dp))
                        }
                        Column(Modifier.weight(1f)) {
                            Eyebrow("MODRINTH / " + item.projectType.uppercase())
                            Text(
                                "选择 " + item.title + " 版本",
                                color = VoxelColors.Text,
                                fontSize = 17.sp,
                                fontWeight = FontWeight.Bold,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                    if (vm.pickerVersionsLoading) {
                        Row(Modifier.fillMaxWidth().padding(vertical = 24.dp), horizontalArrangement = Arrangement.Center, verticalAlignment = Alignment.CenterVertically) {
                            CircularProgressIndicator(Modifier.size(22.dp), strokeWidth = 2.5.dp, color = VoxelColors.Accent)
                            Spacer(Modifier.width(10.dp))
                            Text("正在获取可用版本…", color = VoxelColors.Muted, fontSize = 13.sp)
                        }
                    } else if (vm.pickerVersions.isEmpty()) {
                        Text(vm.pickerVersionsError ?: "没有可安装的版本", color = VoxelColors.Danger, fontSize = 13.sp)
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                            OutlineAction("关闭", { vm.closeContentPicker() })
                        }
                    } else {
                        Text("版本（默认最新版）", color = VoxelColors.Muted2, fontSize = 11.sp)
                        LazyColumn(
                            Modifier.fillMaxWidth().heightIn(max = 186.dp).clip(RoundedCornerShape(12.dp)).border(1.dp, VoxelColors.Line, RoundedCornerShape(12.dp)),
                        ) {
                            items(vm.pickerVersions, key = { it.id }) { version ->
                                VersionChoiceRow(version, version.id == vm.pickerSelectedVersionId, !vm.contentInstallRunning && !vm.contentInstallRunning) {
                                    if (!vm.contentInstallRunning) vm.selectContentVersion(version)
                                }
                            }
                        }
                        val chosen = selected
                        Text(
                            "已选版本：" + (chosen?.versionNumber?.ifBlank { chosen.name } ?: "未选择"),
                            color = VoxelColors.Text,
                            fontSize = 13.sp,
                            fontWeight = FontWeight.SemiBold,
                        )
                        if (chosen != null) {
                            Text(
                                "支持游戏版本 " + chosen.gameVersions.joinToString(", ").ifBlank { "未知" } + " · " + chosen.loaders.joinToString(", ").ifBlank { "未知加载器" },
                                color = VoxelColors.Muted,
                                fontSize = 11.sp,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                        if (vm.pickerDepsLoading) {
                            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                CircularProgressIndicator(Modifier.size(15.dp), strokeWidth = 2.dp, color = VoxelColors.Accent)
                                Text("正在检查必需前置模组…", color = VoxelColors.Muted, fontSize = 12.sp)
                            }
                        } else if (item.projectType == "mod") {
                            if (missing.isNotEmpty()) {
                                Text("缺少以下必需前置（不会自动安装，点击右侧「跳转」前往安装）：", color = VoxelColors.TextSoft, fontSize = 12.sp, fontWeight = FontWeight.Medium)
                                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                                    missing.take(6).forEach { dep ->
                                        if (dep.projectId.isNotEmpty()) {
                                            DependencyRow(dep, !vm.contentInstallRunning) { vm.jumpToDependency(dep) }
                                        } else {
                                            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                                                Text("版本依赖：" + (dep.projectName.ifBlank { dep.versionId }), modifier = Modifier.weight(1f), color = VoxelColors.TextSoft, fontSize = 12.sp)
                                                Text("无法跳转", color = VoxelColors.Muted, fontSize = 11.sp)
                                            }
                                        }
                                    }
                                }
                                if (missing.size > 6) {
                                    Text("还有 " + (missing.size - 6) + " 个必需前置未显示", color = VoxelColors.Muted, fontSize = 11.sp)
                                }
                            } else {
                                Text("没有缺少的必需前置模组，可以直接安装。", color = VoxelColors.Muted, fontSize = 12.sp)
                            }
                            if (satisfied.isNotEmpty()) {
                                Text("已安装、无需重复安装的前置：" + satisfied.joinToString("、") { it.projectName.ifBlank { it.projectSlug.ifBlank { it.projectId } } }, color = VoxelColors.Muted, fontSize = 11.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                            }
                            if (optional.isNotEmpty()) {
                                Text("可选前置（不会自动安装）：" + optional.joinToString("、") { it.projectName.ifBlank { it.projectSlug.ifBlank { it.projectId } } }, color = VoxelColors.Muted2, fontSize = 11.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                            }
                            if (incompatible.isNotEmpty()) {
                                Text("不兼容项（请勿同时安装）：" + incompatible.joinToString("、") { it.projectName.ifBlank { it.projectSlug.ifBlank { it.projectId } } }, color = VoxelColors.Danger, fontSize = 11.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
                            }
                        }
                        if (vm.contentInstallRunning) {
                            Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(VoxelColors.PanelSoft).padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                                    Text(vm.contentInstallStage + " · " + vm.contentInstallDetail, modifier = Modifier.weight(1f), color = VoxelColors.TextSoft, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                    Text(vm.contentInstallProgress.toString() + "%", color = VoxelColors.Accent, fontSize = 12.sp, fontWeight = FontWeight.Bold)
                                }
                                Box(Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(3.dp)).background(VoxelColors.Line)) {
                                    Box(Modifier.fillMaxWidth((vm.contentInstallProgress.coerceIn(0, 100) / 100f).coerceAtLeast(0.01f)).height(6.dp).background(VoxelColors.Accent))
                                }
                            }
                        }
                        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.End) {
                            if (vm.contentInstallRunning) {
                                OutlineAction("取消安装", { vm.cancelContentInstall() })
                            } else {
                                OutlineAction("关闭", { vm.closeContentPicker() })
                                Spacer(Modifier.width(8.dp))
                                val blocked = missing.isNotEmpty() || vm.pickerDepsLoading || selected == null
                                AccentButton(
                                    if (missing.isNotEmpty()) "请先安装缺少的前置" else "安装",
                                    { vm.installSelectedContent() },
                                    enabled = !blocked,
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun VersionChoiceRow(version: ContentVersion, selected: Boolean, enabled: Boolean, onClick: () -> Unit) {
    Row(
        Modifier
            .fillMaxWidth()
            .background(if (selected) VoxelColors.Accent.copy(alpha = 0.12f) else Color.Transparent)
            .clickable(enabled = enabled, onClick = onClick)
            .padding(horizontal = 12.dp, vertical = 9.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Box(Modifier.size(7.dp).clip(RoundedCornerShape(50)).background(if (selected) VoxelColors.Accent else VoxelColors.Muted2))
        Column(Modifier.weight(1f)) {
            Text(version.versionNumber.ifBlank { version.name }, color = if (selected) VoxelColors.Text else VoxelColors.TextSoft, fontSize = 13.sp, fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text(
                version.loaders.joinToString("/").ifBlank { "未知加载器" } + " · " + version.gameVersions.take(4).joinToString(", "),
                color = VoxelColors.Muted,
                fontSize = 10.sp,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }
        if (selected) Text("已选", color = VoxelColors.Accent, fontSize = 11.sp, fontWeight = FontWeight.Medium)
    }
}

@Composable
private fun DependencyRow(dep: ContentDependency, enabled: Boolean, onJump: () -> Unit) {
    Row(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp)).background(VoxelColors.PanelSoft).padding(horizontal = 10.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Box(Modifier.size(6.dp).clip(RoundedCornerShape(50)).background(VoxelColors.Accent))
        Text(dep.projectName.ifBlank { dep.projectSlug.ifBlank { dep.projectId } }, modifier = Modifier.weight(1f), color = VoxelColors.Text, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        OutlineAction("跳转 ›", onJump, enabled = enabled)
    }
}
