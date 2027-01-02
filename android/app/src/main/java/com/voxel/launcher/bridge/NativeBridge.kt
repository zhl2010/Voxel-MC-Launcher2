package com.voxel.launcher.bridge

object NativeBridge {
    init {
        System.loadLibrary("voxelbridge")
    }

    @JvmStatic
    external fun nativeVersion(): String

    @JvmStatic
    external fun nativeCryptoVersion(): String

    @JvmStatic
    external fun nativeOfflineUuid(name: String): String

    @JvmStatic
    external fun nativeSha1Hex(text: String): String

    @JvmStatic
    external fun nativeSha1FileHex(path: String): String

    @JvmStatic
    external fun nativeMd5Hex(text: String): String
}
