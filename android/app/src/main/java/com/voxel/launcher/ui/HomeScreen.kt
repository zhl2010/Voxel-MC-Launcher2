package com.voxel.launcher.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.ArrowForward
import androidx.compose.material.icons.rounded.CheckCircle
import androidx.compose.material.icons.rounded.Download
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Storage
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.voxel.launcher.LauncherViewModel
import com.voxel.launcher.data.AppPage
import com.voxel.launcher.data.MinecraftVersion

@Composable
fun HomeContent(vm: LauncherViewModel) {
    LazyColumn(
        modifier = Modifier.fillMaxWidth(),
        contentPadding = androidx.compose.foundation.layout.PaddingValues(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        item {
            BoxWithConstraints(Modifier.fillMaxWidth()) {
                val homeWidth = maxWidth
                val sideColumnWidth = if (homeWidth >= 760.dp) 300.dp else 220.dp
                val wide = homeWidth >= 560.dp
                if (wide) {
                    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                            HeroCard(vm)
                            StatsRow(vm)
                        }
                        Column(Modifier.width(sideColumnWidth), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                            LatestReleaseCard(vm)
                            RunningInstancesCard(vm)
                        }
                    }
                } else {
                    Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
                        HeroCard(vm)
                        LatestReleaseCard(vm)
                        RunningInstancesCard(vm)
                        StatsRow(vm)
                    }
                }
            }
        }
        item { RecentReleasesCard(vm) }
    }
}

@Composable
private fun HeroCard(vm: LauncherViewModel) {
    val selected = vm.selectedVersionId
    val selectedInstalled = selected != null && selected in vm.installedVersions
    GlassCard(Modifier.fillMaxWidth(), padding = 22.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Row(
                Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Eyebrow("VOXEL LAUNCHER 2")
                if (vm.versionsLoading) {
                    CircularProgressIndicator(
                        modifier = Modifier.size(16.dp),
                        strokeWidth = 2.dp,
                        color = VoxelColors.Accent,
                    )
                }
            }
            Text("开始新的冒险", color = VoxelColors.Text, fontSize = 26.sp, fontWeight = FontWeight.Bold)
            Text(
                if (selected == null) "选择一个 Minecraft Java 版实例开始游戏"
                else if (selectedInstalled) "当前实例：" + selected + " · 已安装"
                else "当前实例：" + selected + " · 尚未安装",
                color = VoxelColors.TextSoft,
                fontSize = 14.sp,
                lineHeight = 21.sp,
            )
            Spacer(Modifier.height(4.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
                AccentButton("开始游戏", { vm.launchSelected() }, icon = Icons.Rounded.PlayArrow)
                OutlineAction("选择版本", { vm.page = AppPage.Versions }, icon = Icons.Rounded.Download)
            }
            if (vm.installRunning) {
                Column(
                    Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(VoxelColors.PanelSoft).padding(12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                        Text("正在安装 " + (vm.installVersionId ?: "") + " · " + vm.installStage, color = VoxelColors.Text, fontSize = 12.sp, fontWeight = FontWeight.Medium)
                        Text(vm.installProgress.toString() + "%", color = VoxelColors.Accent, fontSize = 12.sp, fontWeight = FontWeight.Bold)
                    }
                    Box(Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(3.dp)).background(VoxelColors.Line)) {
                        Box(Modifier.fillMaxWidth((vm.installProgress.coerceIn(0, 100) / 100f).coerceAtLeast(0.01f)).height(6.dp).background(VoxelColors.Accent))
                    }
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                        Text(vm.installDetail, modifier = Modifier.weight(1f), color = VoxelColors.Muted, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        OutlineAction("取消安装", { vm.cancelInstall() })
                    }
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                Box(Modifier.size(7.dp).clip(CircleShape).background(VoxelColors.Accent))
                Text(
                    vm.account?.let { "已登录：" + it.username + "（" + (if (it.type == "msa") "Microsoft 正版" else "离线") + "）" } ?: "尚未登录，前往「账户」登录或使用离线账户",
                    color = VoxelColors.Muted,
                    fontSize = 12.sp,
                )
            }
        }
    }
}

@Composable
private fun StatsRow(vm: LauncherViewModel) {
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        GlassCard(Modifier.weight(1f), padding = 14.dp) {
            Column(verticalArrangement = Arrangement.spacedBy(5.dp)) {
                Eyebrow("INSTALLED")
                Text(vm.installedVersions.size.toString(), color = VoxelColors.Text, fontSize = 26.sp, fontWeight = FontWeight.Bold)
                Text("已安装实例", color = VoxelColors.Muted, fontSize = 12.sp)
            }
        }
        GlassCard(Modifier.weight(1f), padding = 14.dp) {
            Column(verticalArrangement = Arrangement.spacedBy(5.dp)) {
                Eyebrow("RELEASES")
                Text(vm.versions.count { it.type == "release" }.toString(), color = VoxelColors.Text, fontSize = 26.sp, fontWeight = FontWeight.Bold)
                Text("可用正式版", color = VoxelColors.Muted, fontSize = 12.sp)
            }
        }
    }
}

@Composable
private fun LatestReleaseCard(vm: LauncherViewModel) {
    val latest = vm.versions.firstOrNull { it.id == vm.latestRelease }
        ?: vm.versions.firstOrNull { it.type == "release" }
    GlassCard(Modifier.fillMaxWidth(), padding = 16.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Column {
                    Text("最新正式版", color = VoxelColors.Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                    Text("来自 MOJANG 版本清单", color = VoxelColors.Muted2, fontSize = 10.sp, letterSpacing = 0.5.sp)
                }
                IconButton(
                    onClick = { vm.page = AppPage.Versions },
                    modifier = Modifier.size(34.dp),
                ) {
                    Icon(Icons.Rounded.ArrowForward, contentDescription = "全部版本", tint = VoxelColors.TextSoft, modifier = Modifier.size(18.dp))
                }
            }
            if (latest == null) {
                if (vm.versionsLoading) EmptyHint("正在同步版本清单…")
                else {
                    EmptyHint(vm.versionsError ?: "暂无版本清单，可点击首页重试")
                    OutlineAction("重新加载", { vm.loadVersions() }, icon = Icons.Rounded.Refresh)
                }
            } else {
                Row(
                    Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Column(Modifier.weight(1f)) {
                        Text(latest.id, color = VoxelColors.Text, fontSize = 21.sp, fontWeight = FontWeight.Bold)
                        Text("正式版 · 发布于 " + latest.releaseTime, color = VoxelColors.Muted, fontSize = 12.sp)
                    }
                    if (latest.id == vm.selectedVersionId) {
                        StatusBadge("当前")
                    } else {
                        OutlineAction("选择", {
                            vm.selectVersion(latest.id)
                        })
                    }
                }
            }
        }
    }
}

@Composable
private fun RunningInstancesCard(vm: LauncherViewModel) {
    GlassCard(Modifier.fillMaxWidth(), padding = 16.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Column {
                    Text("正在运行的实例", color = VoxelColors.Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                    Text("不同实例可同时运行，同一实例仅允许一个会话", color = VoxelColors.Muted2, fontSize = 10.sp)
                }
                StatusBadge("0 个运行中", VoxelColors.Muted)
            }
            EmptyHint("当前没有正在运行的实例")
        }
    }
}

@Composable
private fun RecentReleasesCard(vm: LauncherViewModel) {
    val releases = vm.versions.filter { it.type == "release" }.take(6)
    GlassCard(Modifier.fillMaxWidth(), padding = 18.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.CenterVertically) {
                Column {
                    Text("正式版列表", color = VoxelColors.Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                    Text("最近发布的 Mojang 正式版本", color = VoxelColors.Muted, fontSize = 11.sp)
                }
                OutlineAction("全部", { vm.page = AppPage.Versions }, icon = Icons.Rounded.ArrowForward)
            }
            if (vm.versionsLoading && releases.isEmpty()) {
                EmptyHint("正在同步版本清单…")
            } else if (releases.isEmpty()) {
                EmptyHint(vm.versionsError ?: "暂无版本")
            } else {
                releases.forEach { version -> VersionQuickRow(vm, version) }
            }
        }
    }
}

@Composable
private fun VersionQuickRow(vm: LauncherViewModel, version: MinecraftVersion) {
    val selected = version.id == vm.selectedVersionId
    Row(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(10.dp))
            .background(if (selected) VoxelColors.Accent.copy(alpha = 0.08f) else Color.Transparent)
            .clickable { vm.selectVersion(version.id) }
            .padding(horizontal = 10.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Box(Modifier.size(6.dp).clip(CircleShape).background(if (selected) VoxelColors.Accent else VoxelColors.Muted2))
        Text(version.id, modifier = Modifier.weight(1f), color = VoxelColors.Text, fontSize = 14.sp, fontWeight = FontWeight.Medium)
        if (version.id in vm.installedVersions) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                Icon(Icons.Rounded.CheckCircle, null, tint = VoxelColors.Accent, modifier = Modifier.size(14.dp))
                Text("已安装", color = VoxelColors.Accent, fontSize = 11.sp)
            }
        }
        Text(version.releaseTime, color = VoxelColors.Muted2, fontSize = 11.sp)
    }
}
