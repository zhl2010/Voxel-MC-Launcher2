package com.voxel.launcher.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Download
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Refresh
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.voxel.launcher.LauncherViewModel
import com.voxel.launcher.data.ContentItem
import com.voxel.launcher.data.ContentType
import com.voxel.launcher.data.MinecraftVersion

@Composable
fun VersionsScreen(vm: LauncherViewModel) {
    var tab by rememberSaveable { mutableStateOf(0) }
    Column(Modifier.fillMaxSize()) {
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 20.dp, vertical = 14.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            listOf("版本下载", "已安装", "内容").forEachIndexed { index, label ->
                val active = tab == index
                Box(
                    Modifier
                        .clip(RoundedCornerShape(10.dp))
                        .background(if (active) VoxelColors.Accent else VoxelColors.Panel)
                        .border(1.dp, if (active) VoxelColors.Accent else VoxelColors.Line, RoundedCornerShape(10.dp))
                        .clickable { tab = index }
                        .padding(horizontal = 16.dp, vertical = 9.dp),
                ) {
                    Text(
                        label,
                        color = if (active) VoxelColors.AccentInk else VoxelColors.TextSoft,
                        fontSize = 13.sp,
                        fontWeight = if (active) FontWeight.Bold else FontWeight.Medium,
                    )
                }
            }
        }
        when (tab) {
            0 -> VersionDownloadTab(vm)
            1 -> InstalledTab(vm)
            else -> ContentTab(vm)
        }
    }
}

@Composable
private fun VersionDownloadTab(vm: LauncherViewModel) {
    var filter by rememberSaveable { mutableStateOf("release") }
    var versionQuery by rememberSaveable { mutableStateOf("") }
    val filtered = remember(vm.versions, filter, versionQuery) {
        val base = when (filter) {
            "release" -> vm.versions.filter { it.type == "release" }
            "snapshot" -> vm.versions.filter { it.type == "snapshot" }
            else -> vm.versions
        }
        val q = versionQuery.trim()
        if (q.isEmpty()) base else base.filter { it.id.contains(q, ignoreCase = true) }
    }
    Column(Modifier.fillMaxSize()) {
        OutlinedTextField(
            value = versionQuery,
            onValueChange = { versionQuery = it },
            modifier = Modifier.fillMaxWidth().padding(horizontal = 20.dp, vertical = 8.dp),
            singleLine = true,
            placeholder = { Text("搜索版本号，例如 1.21.4（Android GL4ES 推荐 GLFW 版本）", color = VoxelColors.Muted2, fontSize = 12.sp) },
            leadingIcon = { Icon(Icons.Rounded.Search, null, tint = VoxelColors.Muted, modifier = Modifier.size(18.dp)) },
            shape = RoundedCornerShape(12.dp),
            colors = OutlinedTextFieldDefaults.colors(
                focusedBorderColor = VoxelColors.Accent,
                unfocusedBorderColor = VoxelColors.LineStrong,
                focusedTextColor = VoxelColors.Text,
                unfocusedTextColor = VoxelColors.Text,
                cursorColor = VoxelColors.Accent,
                focusedContainerColor = VoxelColors.Panel,
                unfocusedContainerColor = VoxelColors.Panel,
            ),
        )
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 20.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            listOf("release" to "正式版", "snapshot" to "快照", "all" to "全部").forEach { (key, label) ->
                val active = filter == key
                Box(
                    Modifier
                        .clip(RoundedCornerShape(8.dp))
                        .background(if (active) VoxelColors.PanelSoft else Color.Transparent)
                        .clickable { filter = key }
                        .padding(horizontal = 11.dp, vertical = 6.dp),
                ) {
                    Text(label, color = if (active) VoxelColors.Text else VoxelColors.Muted, fontSize = 12.sp)
                }
            }
            Spacer(Modifier.weight(1f))
            Text(
                if (vm.versionsLoading) "正在同步…" else filtered.size.toString() + " 个版本",
                color = VoxelColors.Muted,
                fontSize = 12.sp,
            )
            IconButton(onClick = { vm.loadVersions() }, modifier = Modifier.size(34.dp), enabled = !vm.versionsLoading) {
                Icon(Icons.Rounded.Refresh, "刷新版本清单", tint = VoxelColors.TextSoft, modifier = Modifier.size(18.dp))
            }
        }
        if (vm.versionsLoading && vm.versions.isEmpty()) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    CircularProgressIndicator(color = VoxelColors.Accent, strokeWidth = 3.dp)
                    Text("正在从 Mojang 同步版本清单…", color = VoxelColors.Muted, fontSize = 13.sp)
                }
            }
        } else if (vm.versions.isEmpty()) {
            Column(Modifier.fillMaxSize().padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center) {
                Text("版本清单加载失败", color = VoxelColors.Text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(6.dp))
                Text(vm.versionsError ?: "请检查网络后重试", color = VoxelColors.Danger, fontSize = 13.sp)
                Spacer(Modifier.height(14.dp))
                AccentButton("重试", { vm.loadVersions() }, icon = Icons.Rounded.Refresh)
            }
        } else {
            LazyColumn(
                Modifier.fillMaxSize(),
                contentPadding = PaddingValues(horizontal = 20.dp, vertical = 12.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                item {
                    LoaderInstallCard(vm)
                }
                items(filtered, key = { it.id }) { version -> VersionRow(vm, version) }
                item { Spacer(Modifier.height(16.dp)) }
            }
        }
    }
}

@Composable
private fun LoaderInstallCard(vm: LauncherViewModel) {
    val mc = vm.selectedVersionId
    val baseInstalled = mc != null && mc in vm.installedVersions
    val busy = vm.loaderInstallRunning || vm.installRunning || vm.contentInstallRunning
    GlassCard(Modifier.fillMaxWidth(), padding = 14.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.SpaceBetween) {
                Column {
                    Eyebrow("MOD LOADERS")
                    Text("安装模组加载器", color = VoxelColors.Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                }
                StatusBadge(mc ?: "未选择版本", if (baseInstalled) VoxelColors.Accent else VoxelColors.Muted)
            }
            Text(
                if (mc == null) "先在下方选择一个 Minecraft 版本"
                else if (!baseInstalled) "请先安装 Minecraft " + mc + " 原版，再为它安装 Fabric 或 Quilt 加载器。"
                else "为 " + mc + " 创建独立的 Fabric / Quilt 实例，并下载官方 profile 所需的 Java 依赖库。",
                color = VoxelColors.Muted, fontSize = 12.sp, lineHeight = 18.sp,
            )
            if (vm.loaderInstallRunning) {
                Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(VoxelColors.PanelSoft).padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
                        Text(vm.loaderInstallStage + " · " + vm.loaderInstallDetail, modifier = Modifier.weight(1f), color = VoxelColors.TextSoft, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        Text(vm.loaderInstallProgress.toString() + "%", color = VoxelColors.Accent, fontSize = 12.sp, fontWeight = FontWeight.Bold)
                    }
                    Box(Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(3.dp)).background(VoxelColors.Line)) {
                        Box(Modifier.fillMaxWidth((vm.loaderInstallProgress.coerceIn(0, 100) / 100f).coerceAtLeast(0.01f)).height(6.dp).background(VoxelColors.Accent))
                    }
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                        OutlineAction("取消安装", { vm.cancelLoaderInstall() })
                    }
                }
            } else {
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                    OutlineAction("安装 Fabric", { vm.installLoader("fabric", mc.orEmpty()) }, enabled = !busy && baseInstalled)
                    OutlineAction("安装 Quilt", { vm.installLoader("quilt", mc.orEmpty()) }, enabled = !busy && baseInstalled)
                }
            }
        }
    }
}

@Composable
private fun VersionRow(vm: LauncherViewModel, version: MinecraftVersion) {
    val selected = vm.selectedVersionId == version.id
    val installed = version.id in vm.installedVersions
    GlassCard(Modifier.fillMaxWidth(), padding = 14.dp) {
        Column(verticalArrangement = Arrangement.spacedBy(9.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(7.dp)) {
                Text(version.id, color = VoxelColors.Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                StatusBadge(if (version.type == "release") "正式版" else "快照", if (version.type == "release") VoxelColors.Accent else VoxelColors.Warning)
                if (installed) StatusBadge("已安装", VoxelColors.Accent)
                if (selected) StatusBadge("当前", VoxelColors.TextSoft)
            }
            Text(
                "发布日期 " + version.releaseTime + (if (installed) " · 游戏目录中已存在该版本" else " · 尚未安装到本机"),
                color = VoxelColors.Muted,
                fontSize = 12.sp,
            )
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End, verticalAlignment = Alignment.CenterVertically) {
                if (selected) {
                    Text("已选择", color = VoxelColors.Accent, fontSize = 12.sp, fontWeight = FontWeight.Medium, modifier = Modifier.padding(end = 10.dp))
                } else {
                    OutlineAction("选择", { vm.selectVersion(version.id) })
                    Spacer(Modifier.width(8.dp))
                }
                AccentButton(
                    if (installed) "重新安装" else "安装",
                    { vm.installVersion(version) },
                    enabled = !vm.installRunning,
                    icon = Icons.Rounded.Download,
                )
            }
        }
    }
}

@Composable
private fun InstalledTab(vm: LauncherViewModel) {
    val installed = vm.installedVersions.sortedDescending()
    LazyColumn(
        Modifier.fillMaxSize(),
        contentPadding = PaddingValues(horizontal = 20.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        item {
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Eyebrow("INSTALLED VERSIONS")
                Text("已安装实例", color = VoxelColors.Text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
                if (installed.isEmpty()) {
                    EmptyHint("还没有已安装的版本。前往「版本下载」选择版本并点击安装；下载完成的实例会出现在这里。")
                }
            }
        }
        items(installed, key = { "ver-" + it }) { id ->
            val selected = vm.selectedVersionId == id
            GlassCard(Modifier.fillMaxWidth(), padding = 14.dp) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    Column(Modifier.weight(1f)) {
                        Text(id, color = VoxelColors.Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                        Text(if (selected) "当前选择的实例" else "已安装实例", color = VoxelColors.Muted, fontSize = 12.sp)
                    }
                    if (!selected) OutlineAction("选择", { vm.selectVersion(id) })
                    AccentButton("启动", {
                        vm.selectVersion(id)
                        vm.launchSelected()
                    }, icon = Icons.Rounded.PlayArrow)
                }
            }
        }
        item {
            Spacer(Modifier.height(8.dp))
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Eyebrow("MODPACK INSTANCES")
                Text("已安装整合包", color = VoxelColors.Text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
                Text("每个整合包使用独立的实例目录，包含下载文件和 overrides 覆盖文件", color = VoxelColors.Muted, fontSize = 12.sp)
            }
        }
        if (vm.installedModpacks.isEmpty()) {
            item { EmptyHint("尚未安装整合包。可在「内容」→「整合包」中选择版本安装 .mrpack。") }
        } else {
            items(vm.installedModpacks, key = { "pack-" + it.folder }) { modpack ->
                GlassCard(Modifier.fillMaxWidth(), padding = 14.dp) {
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                            Text(modpack.name, color = VoxelColors.Text, fontSize = 14.sp, fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis)
                            Text(
                                "Minecraft " + modpack.minecraftVersion.ifBlank { "未知" } + (if (modpack.loaderSummary.isBlank()) "" else " · " + modpack.loaderSummary),
                                color = VoxelColors.Muted, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis,
                            )
                            Text("已下载 " + modpack.fileCount + " 个文件 · 版本 ID " + modpack.versionId, color = VoxelColors.Muted2, fontSize = 10.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                        OutlineAction("删除", { vm.deleteInstalledModpack(modpack) })
                    }
                }
            }
        }
        item {
            Spacer(Modifier.height(8.dp))
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Eyebrow("LOCAL CONTENT")
                Text("本地内容", color = VoxelColors.Text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
                Text("安装在当前游戏目录中的模组、资源包与光影包", color = VoxelColors.Muted, fontSize = 12.sp)
            }
        }
        ContentType.entries.filter { it != ContentType.Modpack }.forEach { type ->
            val rows = vm.installedContent[type.key].orEmpty()
            item(key = "head-" + type.key) {
                Row(Modifier.fillMaxWidth().padding(top = 6.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.SpaceBetween) {
                    Text(type.label, color = VoxelColors.TextSoft, fontSize = 13.sp, fontWeight = FontWeight.Medium)
                    Text(rows.size.toString() + " 个", color = VoxelColors.Muted2, fontSize = 11.sp)
                }
            }
            if (rows.isEmpty()) {
                item(key = "empty-" + type.key) {
                    EmptyHint("尚未安装" + type.label)
                }
            } else {
                items(rows.size, key = { i -> type.key + "-" + rows[i].path }) { i ->
                    val row = rows[i]
                    GlassCard(Modifier.fillMaxWidth(), padding = 12.dp) {
                        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                                Text(row.name, color = VoxelColors.Text, fontSize = 13.sp, fontWeight = FontWeight.Medium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                Text(formatSize(row.size) + (if (row.enabled) " · 已启用" else " · 已禁用"), color = VoxelColors.Muted, fontSize = 11.sp)
                            }
                            OutlineAction("删除", { vm.deleteInstalledContent(type.key, row) })
                        }
                    }
                }
            }
        }
        item { Spacer(Modifier.height(18.dp)) }
    }
}

private fun formatSize(bytes: Long): String {
    return when {
        bytes >= 1024 * 1024 -> String.format("%.1f MB", bytes / (1024.0 * 1024.0))
        bytes >= 1024 -> String.format("%.1f KB", bytes / 1024.0)
        else -> bytes.toString() + " B"
    }
}

@Composable
private fun ContentTab(vm: LauncherViewModel) {
    Column(Modifier.fillMaxSize()) {
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 20.dp).horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            ContentType.entries.forEach { type ->
                val active = vm.contentType == type
                Box(
                    Modifier
                        .clip(RoundedCornerShape(8.dp))
                        .background(if (active) VoxelColors.Accent else VoxelColors.Panel)
                        .clickable { vm.selectContentType(type) }
                        .padding(horizontal = 14.dp, vertical = 8.dp),
                ) {
                    Text(type.label, color = if (active) VoxelColors.AccentInk else VoxelColors.TextSoft, fontSize = 13.sp, fontWeight = if (active) FontWeight.Bold else FontWeight.Medium)
                }
            }
        }
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 20.dp, vertical = 12.dp),
            horizontalArrangement = Arrangement.spacedBy(10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            OutlinedTextField(
                value = vm.contentQuery,
                onValueChange = { vm.contentQuery = it },
                modifier = Modifier.weight(1f),
                singleLine = true,
                placeholder = { Text("搜索 Modrinth 上的" + vm.contentType.label, color = VoxelColors.Muted2, fontSize = 13.sp) },
                leadingIcon = { Icon(Icons.Rounded.Search, null, tint = VoxelColors.Muted, modifier = Modifier.size(19.dp)) },
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
                keyboardActions = KeyboardActions(onSearch = { vm.submitContentSearch() }),
                shape = RoundedCornerShape(12.dp),
                colors = OutlinedTextFieldDefaults.colors(
                    focusedBorderColor = VoxelColors.Accent,
                    unfocusedBorderColor = VoxelColors.LineStrong,
                    focusedTextColor = VoxelColors.Text,
                    unfocusedTextColor = VoxelColors.Text,
                    cursorColor = VoxelColors.Accent,
                    focusedContainerColor = VoxelColors.Panel,
                    unfocusedContainerColor = VoxelColors.Panel,
                ),
            )
            AccentButton("搜索", { vm.submitContentSearch() })
        }
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 20.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text("搜索结果", color = VoxelColors.Muted, fontSize = 11.sp, letterSpacing = 1.sp)
            Text(
                if (vm.contentLoading) "正在查询 Modrinth…" else vm.contentTotal.toString() + " 条结果",
                color = VoxelColors.Muted,
                fontSize = 12.sp,
            )
        }
        if (vm.contentLoading && vm.contentItems.isEmpty()) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                CircularProgressIndicator(color = VoxelColors.Accent, strokeWidth = 3.dp)
            }
        } else if (vm.contentItems.isEmpty()) {
            Column(Modifier.fillMaxSize().padding(24.dp), verticalArrangement = Arrangement.Center, horizontalAlignment = Alignment.CenterHorizontally) {
                Text(if (vm.contentError != null) "搜索失败" else "没有找到匹配的" + vm.contentType.label, color = VoxelColors.Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(6.dp))
                Text(vm.contentError ?: "输入关键词后点击搜索，数据来自 Modrinth 官方 API", color = VoxelColors.Muted, fontSize = 13.sp)
            }
        } else {
            LazyColumn(
                Modifier.weight(1f),
                contentPadding = PaddingValues(horizontal = 20.dp, vertical = 10.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                items(vm.contentItems, key = { it.projectId }) { item -> ContentRow(vm, item) }
            }
            ContentPager(vm)
        }
    }
    if (vm.pickerItem != null) ContentInstallDialog(vm)
}

@Composable
private fun ContentRow(vm: LauncherViewModel, item: ContentItem) {
    GlassCard(Modifier.fillMaxWidth(), padding = 14.dp) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(5.dp)) {
                Text(item.title, color = VoxelColors.Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(
                    (if (item.author.isBlank()) "未知作者" else item.author) + " · " + formatCount(item.downloads) + " 次下载",
                    color = VoxelColors.Muted,
                    fontSize = 11.sp,
                )
                Text(item.description, color = VoxelColors.TextSoft, fontSize = 12.sp, maxLines = 2, overflow = TextOverflow.Ellipsis, lineHeight = 18.sp)
            }
            OutlineAction("安装", { vm.openContentPicker(item) }, icon = Icons.Rounded.Download)
        }
    }
}

@Composable
private fun ContentPager(vm: LauncherViewModel) {
    val pages = maxOf(1, (vm.contentTotal + LauncherViewModel.PAGE_SIZE - 1) / LauncherViewModel.PAGE_SIZE)
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 20.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.Center,
    ) {
        OutlineAction("‹ 上一页", { vm.prevContentPage() }, enabled = !vm.contentLoading && vm.contentPage > 1)
        Text(
            "第 " + vm.contentPage + " / " + pages + " 页 · 每页 " + LauncherViewModel.PAGE_SIZE + " 个",
            modifier = Modifier.padding(horizontal = 14.dp),
            color = VoxelColors.Muted,
            fontSize = 12.sp,
        )
        OutlineAction("下一页 ›", { vm.nextContentPage() }, enabled = !vm.contentLoading && vm.contentPage < pages)
    }
}

private fun formatCount(value: Long): String {
    return when {
        value >= 100_000_000 -> String.format("%.1f亿", value / 100_000_000.0)
        value >= 10_000 -> String.format("%.1f万", value / 10_000.0)
        else -> value.toString()
    }
}
