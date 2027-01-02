package com.voxel.launcher.ui

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.voxel.launcher.LauncherViewModel
import com.voxel.launcher.data.LogRow

@Composable
fun LogsScreen(vm: LauncherViewModel) {
    Column(Modifier.fillMaxSize()) {
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 20.dp, vertical = 12.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text("最近 " + vm.logs.size + " 条日志", color = VoxelColors.Muted, fontSize = 12.sp)
            OutlineAction("清空日志", { vm.clearLogs() }, enabled = vm.logs.isNotEmpty())
        }
        if (vm.logs.isEmpty()) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                Text("暂无日志", color = VoxelColors.Muted, fontSize = 14.sp)
            }
        } else {
            LazyColumn(
                Modifier.fillMaxSize(),
                contentPadding = PaddingValues(horizontal = 20.dp, vertical = 4.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                items(vm.logs) { row -> LogItem(row) }
            }
        }
    }
}

@Composable
private fun LogItem(row: LogRow) {
    val color = when (row.level) {
        "ERROR" -> VoxelColors.Danger
        "WARN" -> VoxelColors.Warning
        else -> VoxelColors.Accent
    }
    GlassCard(Modifier.fillMaxWidth(), padding = 12.dp) {
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.Top) {
            Text(row.time, color = VoxelColors.Muted2, fontSize = 11.sp, fontFamily = FontFamily.Monospace)
            Text(row.level, color = color, fontSize = 11.sp, fontWeight = FontWeight.Bold, fontFamily = FontFamily.Monospace)
            Text(row.message, modifier = Modifier.weight(1f), color = VoxelColors.TextSoft, fontSize = 12.sp, lineHeight = 18.sp)
        }
    }
}
