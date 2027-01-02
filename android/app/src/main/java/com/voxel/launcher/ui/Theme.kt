package com.voxel.launcher.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

object VoxelColors {
    val Bg = Color(0xFF080C0E)
    val BgSoft = Color(0xFF0C1215)
    val Panel = Color(0xFF11191C)
    val PanelRaised = Color(0xFF162125)
    val PanelSoft = Color(0xFF1B282C)
    val Line = Color(0xFF243337)
    val LineStrong = Color(0xFF33484E)
    val Text = Color(0xFFE7F0EA)
    val TextSoft = Color(0xFFB6C6BF)
    val Muted = Color(0xFF7E928B)
    val Muted2 = Color(0xFF5E726C)
    val Accent = Color(0xFFB7F26D)
    val AccentInk = Color(0xFF11180D)
    val AccentDim = Color(0xFF6B9243)
    val Danger = Color(0xFFFF8274)
    val Warning = Color(0xFFFFC66D)
}

@Composable
fun VoxelTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = VoxelColors.Accent,
            onPrimary = VoxelColors.AccentInk,
            secondary = VoxelColors.TextSoft,
            background = VoxelColors.Bg,
            surface = VoxelColors.Panel,
            onSurface = VoxelColors.Text,
            onBackground = VoxelColors.Text,
            error = VoxelColors.Danger,
            outline = VoxelColors.LineStrong,
        ),
        content = content,
    )
}
