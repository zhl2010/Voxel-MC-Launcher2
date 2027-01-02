package com.voxel.launcher.ui

import android.content.Intent
import android.net.Uri
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.voxel.launcher.LauncherViewModel

@Composable
fun AccountScreen(vm: LauncherViewModel) {
    var name by rememberSaveable { mutableStateOf(vm.account?.username.orEmpty()) }
    var email by rememberSaveable { mutableStateOf("") }
    val context = LocalContext.current
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 18.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        val current = vm.account
        if (current != null) {
            GlassCard(Modifier.fillMaxWidth(), padding = 20.dp) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                    Box(
                        Modifier.size(58.dp).clip(CircleShape).background(VoxelColors.Accent.copy(alpha = 0.16f)),
                        contentAlignment = Alignment.Center,
                    ) {
                        Text(current.username.take(1).uppercase(), color = VoxelColors.Accent, fontSize = 24.sp, fontWeight = FontWeight.Bold)
                    }
                    Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(5.dp)) {
                        Text(current.username, color = VoxelColors.Text, fontSize = 20.sp, fontWeight = FontWeight.Bold)
                        StatusBadge(if (current.type == "msa") "Microsoft 正版账户" else "离线账户")
                        Text(current.uuid, color = VoxelColors.Muted2, fontSize = 11.sp)
                    }
                }
                Spacer(Modifier.height(16.dp))
                Text(
                    if (current.type == "msa") "已通过微软官方设备码流程登录，并换取 Minecraft 正版档案。访问令牌与刷新令牌保存在应用私有设置中；后续将接入自动续期。"
                    else "离线账户仅用于离线游戏与本地皮肤，不能登录正版服务器。退出后可使用 Microsoft 正版账户登录。",
                    color = VoxelColors.Muted,
                    fontSize = 12.sp,
                    lineHeight = 18.sp,
                )
                Spacer(Modifier.height(14.dp))
                OutlineAction("退出账户", { vm.logout() })
            }
            GlassCard(Modifier.fillMaxWidth(), padding = 20.dp) {
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Eyebrow("ACCOUNT SECURITY")
                    Text("凭据保存在本机", color = VoxelColors.Text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
                    Text("启动器不接触也不保存 Microsoft 密码；设备码授权在微软官方页面完成。退出账户会清除本地保存的名称、UUID 与令牌。", color = VoxelColors.Muted, fontSize = 12.sp, lineHeight = 18.sp)
                }
            }
        } else {
            GlassCard(Modifier.fillMaxWidth(), padding = 20.dp) {
                Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Eyebrow("MICROSOFT")
                    Text("Microsoft 正版登录", color = VoxelColors.Text, fontSize = 19.sp, fontWeight = FontWeight.Bold)
                    Text("使用微软官方设备码流程登录，再经 Xbox Live、XSTS 与 Minecraft 服务换取正版档案。邮箱仅用作 login_hint，可留空。", color = VoxelColors.Muted, fontSize = 12.sp, lineHeight = 18.sp)
                    if (!vm.msLoginPending) {
                        OutlinedTextField(
                            value = email,
                            onValueChange = { email = it },
                            modifier = Modifier.fillMaxWidth(),
                            singleLine = true,
                            placeholder = { Text("Microsoft 账户邮箱（可选）", color = VoxelColors.Muted2) },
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
                        AccentButton("开始 Microsoft 登录", { vm.startMicrosoftLogin(email) })
                        vm.msError?.let { error ->
                            Text(error, color = VoxelColors.Danger, fontSize = 12.sp, lineHeight = 18.sp)
                        }
                        if (vm.msStatus.isNotEmpty() && vm.msError != null) {
                            Text(vm.msStatus, color = VoxelColors.Muted, fontSize = 11.sp)
                        }
                    } else {
                        Text(vm.msStatus, color = VoxelColors.TextSoft, fontSize = 13.sp)
                        if (vm.msUserCode.isNotEmpty()) {
                            Column(
                                Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(VoxelColors.PanelSoft).padding(16.dp),
                                horizontalAlignment = Alignment.CenterHorizontally,
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                Text("在浏览器中打开以下地址并输入设备码", color = VoxelColors.Muted, fontSize = 11.sp)
                                Text(vm.msUserCode, color = VoxelColors.Accent, fontSize = 30.sp, fontWeight = FontWeight.Black, fontFamily = FontFamily.Monospace, letterSpacing = 3.sp)
                                Text(vm.msVerifyUrl, color = VoxelColors.TextSoft, fontSize = 12.sp)
                                if (vm.msMessage.isNotBlank()) {
                                    Text(vm.msMessage, color = VoxelColors.Muted, fontSize = 11.sp, lineHeight = 17.sp)
                                }
                                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                    AccentButton("打开微软授权页", {
                                        if (vm.msVerifyUrl.isNotEmpty()) {
                                            runCatching {
                                                context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(vm.msVerifyUrl)))
                                            }.onFailure { vm.notice = "无法打开浏览器：" + (it.message ?: "未知错误") }
                                        }
                                    })
                                    OutlineAction("取消登录", { vm.cancelMicrosoftLogin() })
                                }
                            }
                        } else {
                            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                                androidx.compose.material3.CircularProgressIndicator(Modifier.size(18.dp), strokeWidth = 2.dp, color = VoxelColors.Accent)
                                Text("正在申请设备码…", color = VoxelColors.Muted, fontSize = 12.sp)
                            }
                        }
                    }
                }
            }
            GlassCard(Modifier.fillMaxWidth(), padding = 20.dp) {
                Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    Eyebrow("OFFLINE ACCOUNT")
                    Text("离线登录", color = VoxelColors.Text, fontSize = 19.sp, fontWeight = FontWeight.Bold)
                    Text("输入 3–16 位字母、数字或下划线。启动器会按 Minecraft 离线规则生成固定 UUID。", color = VoxelColors.Muted, fontSize = 12.sp, lineHeight = 18.sp)
                    OutlinedTextField(
                        value = name,
                        onValueChange = { name = it },
                        modifier = Modifier.fillMaxWidth(),
                        singleLine = true,
                        placeholder = { Text("离线用户名", color = VoxelColors.Muted2) },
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
                    AccentButton("离线登录", { if (vm.loginOffline(name)) name = name.trim() })
                }
            }
        }
    }
}
