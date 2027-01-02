package com.voxel.launcher.bridge

import java.security.MessageDigest

/**
 * 优先调用仓库原有 C++ core/crypto.cpp（通过 JNI 编译进 libvoxelbridge.so），
 * 在纯 JVM 单元测试或无原生库环境下退回 Java 标准库实现。
 */
object CryptoBridge {
    val nativeAvailable: Boolean by lazy {
        runCatching {
            NativeBridge.nativeSha1Hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d"
        }.getOrDefault(false)
    }

    fun offlineUuid(name: String): String {
        if (nativeAvailable) {
            val native = runCatching { NativeBridge.nativeOfflineUuid(name) }.getOrNull()
            if (!native.isNullOrEmpty()) return native
        }
        return java.util.UUID.nameUUIDFromBytes(("OfflinePlayer:" + name).toByteArray(Charsets.UTF_8)).toString()
    }

    fun sha1Hex(text: String): String {
        if (nativeAvailable) {
            val native = runCatching { NativeBridge.nativeSha1Hex(text) }.getOrNull()
            if (!native.isNullOrEmpty()) return native
        }
        return digestHex(text.toByteArray(Charsets.UTF_8), "SHA-1")
    }

    fun sha1FileHex(path: String): String {
        if (nativeAvailable) {
            val native = runCatching { NativeBridge.nativeSha1FileHex(path) }.getOrNull()
            if (!native.isNullOrEmpty()) return native
        }
        val digest = MessageDigest.getInstance("SHA-1")
        java.io.File(path).inputStream().use { input ->
            val buffer = ByteArray(128 * 1024)
            while (true) {
                val n = input.read(buffer)
                if (n < 0) break
                digest.update(buffer, 0, n)
            }
        }
        return digest.digest().joinToString("") { "%02x".format(it) }
    }

    private fun digestHex(data: ByteArray, algorithm: String): String {
        val digest = MessageDigest.getInstance(algorithm)
        return digest.digest(data).joinToString("") { "%02x".format(it) }
    }
}
