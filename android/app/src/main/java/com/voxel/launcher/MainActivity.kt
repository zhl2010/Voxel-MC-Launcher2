package com.voxel.launcher

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.viewModels
import com.voxel.launcher.ui.VoxelApp
import com.voxel.launcher.ui.VoxelTheme

class MainActivity : ComponentActivity() {
    private val viewModel: LauncherViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            VoxelTheme {
                VoxelApp(viewModel)
            }
        }
    }
}
