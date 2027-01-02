package com.voxel.launcher.ui

import android.app.Activity
import android.widget.Toast
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.FileDownload
import androidx.compose.material.icons.rounded.Home
import androidx.compose.material.icons.rounded.Info
import androidx.compose.material.icons.rounded.Person
import androidx.compose.material.icons.rounded.Settings
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.voxel.launcher.LauncherViewModel
import com.voxel.launcher.data.AppPage

@Composable
fun VoxelApp(vm: LauncherViewModel) {
    val context = LocalContext.current
    LaunchedEffect(vm.notice) {
        vm.notice?.let {
            Toast.makeText(context, it, Toast.LENGTH_SHORT).show()
            vm.consumeNotice()
        }
    }
    Box(
        Modifier
            .fillMaxSize()
            .background(
                Brush.verticalGradient(
                    listOf(Color(0xFF0A1012), Color(0xFF080C0E), Color(0xFF060A0B))
                )
            )
            .windowInsetsPadding(WindowInsets.safeDrawing),
    ) {
        BoxWithConstraints(Modifier.fillMaxSize()) {
            // 手机横屏也采用 Windows 桌面版的左侧栏 + 顶栏布局；宽屏时侧栏略宽。
            val rootWidth = maxWidth
            val wide = rootWidth >= 600.dp
            val sidebarWidth = if (rootWidth >= 880.dp) 214.dp else 178.dp
            if (wide) {
                Row(Modifier.fillMaxSize()) {
                    Sidebar(vm, sidebarWidth)
                    Column(Modifier.weight(1f).fillMaxHeight()) {
                        TopBar(vm)
                        Box(Modifier.weight(1f).fillMaxWidth()) { PageBody(vm) }
                    }
                }
            } else {
                Column(Modifier.fillMaxSize()) {
                    TopBar(vm)
                    Box(Modifier.weight(1f).fillMaxWidth()) { PageBody(vm) }
                    BottomNav(vm)
                }
            }
        }
    }
    if (vm.showAgreement) AgreementDialog(vm)
}

@Composable
private fun PageBody(vm: LauncherViewModel) {
    when (vm.page) {
        AppPage.Home -> HomeContent(vm)
        AppPage.Versions -> VersionsScreen(vm)
        AppPage.Account -> AccountScreen(vm)
        AppPage.Settings -> SettingsScreen(vm)
        AppPage.Logs -> LogsScreen(vm)
    }
}

private fun pageIcon(page: AppPage): ImageVector = when (page) {
    AppPage.Home -> Icons.Rounded.Home
    AppPage.Versions -> Icons.Rounded.FileDownload
    AppPage.Account -> Icons.Rounded.Person
    AppPage.Settings -> Icons.Rounded.Settings
    AppPage.Logs -> Icons.Rounded.Info
}

@Composable
private fun Sidebar(vm: LauncherViewModel, width: Dp) {
    val compactHeight = LocalConfiguration.current.screenHeightDp < 380
    Column(
        Modifier
            .width(width)
            .fillMaxHeight()
            .background(Color(0xFF0D1417))
            .border(1.dp, VoxelColors.Line)
            .padding(horizontal = 10.dp, vertical = 8.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Box(
                Modifier.size(32.dp).clip(RoundedCornerShape(9.dp)).background(VoxelColors.Accent),
                contentAlignment = Alignment.Center,
            ) {
                Text("V", color = VoxelColors.AccentInk, fontSize = 17.sp, fontWeight = FontWeight.Black)
            }
            Column {
                Text("VOXEL", color = VoxelColors.Text, fontSize = 14.sp, fontWeight = FontWeight.Bold, letterSpacing = 1.sp)
                Text("LAUNCHER 2", color = VoxelColors.Muted2, fontSize = 8.sp, letterSpacing = 1.2.sp)
            }
        }
        Spacer(Modifier.height(12.dp))
        AppPage.entries.forEach { page ->
            val active = vm.page == page
            Row(
                Modifier
                    .fillMaxWidth()
                    .padding(vertical = 2.dp)
                    .clip(RoundedCornerShape(11.dp))
                    .background(if (active) VoxelColors.Accent.copy(alpha = 0.13f) else Color.Transparent)
                    .clickable { vm.page = page }
                    .padding(horizontal = 10.dp, vertical = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                Icon(pageIcon(page), null, tint = if (active) VoxelColors.Accent else VoxelColors.Muted, modifier = Modifier.size(18.dp))
                Text(
                    page.label,
                    color = if (active) VoxelColors.Text else VoxelColors.TextSoft,
                    fontSize = 12.5.sp,
                    fontWeight = if (active) FontWeight.SemiBold else FontWeight.Normal,
                )
            }
        }
        Spacer(Modifier.weight(1f))
        if (!compactHeight) {
            Column(
                Modifier.fillMaxWidth().clip(RoundedCornerShape(12.dp)).background(VoxelColors.Panel).padding(10.dp),
                verticalArrangement = Arrangement.spacedBy(3.dp),
            ) {
                Text("ANDROID / ARM64", color = VoxelColors.Muted2, fontSize = 8.sp, letterSpacing = 1.sp)
                Text("Voxel Launcher 2", color = VoxelColors.Accent, fontSize = 11.sp, fontWeight = FontWeight.SemiBold)
                Text("GPL-3.0-or-later", color = VoxelColors.Muted, fontSize = 9.sp)
            }
        }
    }
}

@Composable
private fun TopBar(vm: LauncherViewModel) {
    Row(
        Modifier
            .fillMaxWidth()
            .height(54.dp)
            .background(Color(0xFF0B1114))
            .border(1.dp, VoxelColors.Line)
            .padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Eyebrow(vm.page.eyebrow)
            Text(
                when (vm.page) {
                    AppPage.Home -> "首页"
                    AppPage.Versions -> "版本与内容"
                    AppPage.Account -> "账户中心"
                    AppPage.Settings -> "设置"
                    AppPage.Logs -> "运行日志"
                },
                color = VoxelColors.Text, fontSize = 18.sp, fontWeight = FontWeight.Bold,
            )
        }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            StatusBadge(vm.account?.username ?: "未登录", if (vm.account != null) VoxelColors.Accent else VoxelColors.Muted)
        }
    }
}

@Composable
private fun BottomNav(vm: LauncherViewModel) {
    NavigationBar(containerColor = Color(0xFF0D1417), tonalElevation = 0.dp) {
        AppPage.entries.forEach { page ->
            val active = vm.page == page
            NavigationBarItem(
                selected = active,
                onClick = { vm.page = page },
                icon = { Icon(pageIcon(page), page.label, modifier = Modifier.size(21.dp)) },
                label = { Text(page.label, fontSize = 10.sp) },
                colors = NavigationBarItemDefaults.colors(
                    selectedIconColor = VoxelColors.Accent,
                    selectedTextColor = VoxelColors.Accent,
                    indicatorColor = VoxelColors.Accent.copy(alpha = 0.14f),
                    unselectedIconColor = VoxelColors.Muted,
                    unselectedTextColor = VoxelColors.Muted,
                ),
            )
        }
    }
}

@Composable
private fun AgreementDialog(vm: LauncherViewModel) {
    val context = LocalContext.current
    val sections = listOf(
        "一、协议适用" to "Voxel Launcher 2 由 zhl2010 维护，采用 GNU General Public License v3.0 或更新版本（GPL-3.0-or-later）。继续使用即表示你已阅读 LICENSE 与 NOTICE.md 中的许可说明。GPL 赋予你的权利不因本提示而减少。",
        "二、自由使用与商业使用" to "在遵守 GPL 的前提下，你可以将本软件用于个人、学习、研究、公益或商业等任何目的，也可以研究、修改和分发本软件。商业使用无需向作者另行购买授权，但分发时仍须履行 GPL 义务。",
        "三、分发与源码义务" to "分发本软件、修改版或衍生作品时，必须提供对应的完整源码或 GPL 要求的源码获取方式，附带 GPL 许可证文本，保留版权与许可声明，标注修改，并确保衍生作品整体继续按 GPL 授权。",
        "四、非官方声明与第三方规则" to "本软件是非官方 Minecraft 启动器，与 Mojang Studios、Microsoft 没有关联、合作或背书关系；Minecraft 是 Mojang Studios 的商标。下载、登录、安装第三方内容时，还须遵守其许可与适用法律。",
        "五、无担保与责任限制" to "本软件按“现状”提供，不附带任何明示或默示的担保。GPLv3 第 15、16 条对担保免责与责任限制作出规定，完整内容以随软件分发的 LICENSE 为准。",
    )
    Dialog(
        onDismissRequest = {},
        properties = DialogProperties(usePlatformDefaultWidth = false, dismissOnBackPress = false, dismissOnClickOutside = false),
    ) {
        Box(
            Modifier.fillMaxSize().background(Color.Black.copy(alpha = 0.72f)).padding(20.dp),
            contentAlignment = Alignment.Center,
        ) {
            Card(
                Modifier.fillMaxWidth().widthIn(max = 660.dp),
                shape = RoundedCornerShape(20.dp),
                colors = CardDefaults.cardColors(containerColor = VoxelColors.Panel),
            ) {
                Column(Modifier.padding(22.dp)) {
                    Eyebrow("FIRST RUN · GPL-3.0-OR-LATER")
                    Spacer(Modifier.height(6.dp))
                    Text("许可与使用须知", color = VoxelColors.Text, fontSize = 22.sp, fontWeight = FontWeight.Bold)
                    Spacer(Modifier.height(4.dp))
                    Text("Copyright (C) 2026 zhl2010", color = VoxelColors.Muted, fontSize = 12.sp)
                    Spacer(Modifier.height(14.dp))
                    Column(
                        Modifier.fillMaxWidth().heightIn(max = 390.dp).verticalScroll(rememberScrollState()),
                        verticalArrangement = Arrangement.spacedBy(12.dp),
                    ) {
                        sections.forEach { (title, body) ->
                            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                                Text(title, color = VoxelColors.Text, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
                                Text(body, color = VoxelColors.TextSoft, fontSize = 12.sp, lineHeight = 19.sp)
                            }
                        }
                    }
                    Spacer(Modifier.height(16.dp))
                    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                        TextButton(onClick = { (context as? Activity)?.finish() }) {
                            Text("不同意并退出", color = VoxelColors.Muted, fontSize = 13.sp)
                        }
                        Spacer(Modifier.weight(1f))
                        AccentButton("同意并继续", { vm.acceptAgreement() })
                    }
                }
            }
        }
    }
}
