package com.voxel.launcher.runtime

import android.content.Context
import android.os.Build
import android.system.Os
import org.apache.commons.compress.archivers.tar.TarArchiveInputStream
import org.apache.commons.compress.compressors.xz.XZCompressorInputStream
import java.io.File
import java.io.FileOutputStream
import java.io.IOException

/**
 * Android 端 JRE 解压与修补。JRE 资产来自 GPLv3 兼容的 Fold Craft Launcher 1.3.5.6
 * （Android OpenJDK 构建），许可证与来源记录在 assets/licenses 与 NOTICE.md。
 */
class AndroidRuntimeManager(private val context: Context) {
    fun runtimeRoot(): File = File(context.filesDir, "runtime")
    fun javaHome(version: Int): File = File(runtimeRoot(), "java/jre" + version)
    fun javaBinary(version: Int): File = File(javaHome(version), "bin/java")
    fun isInstalled(version: Int): Boolean = javaBinary(version).isFile && File(javaHome(version), "release").isFile

    fun installedVersions(): List<Int> = listOf(8, 17, 21, 25).filter { isInstalled(it) }

    private fun assetVersion(version: Int): String {
        return context.assets.open("app_runtime/java/jre" + version + "/version").bufferedReader().use { it.readText() }.trim()
    }

    private fun jreAssetArch(): String {
        val abi = Build.SUPPORTED_ABIS.firstOrNull().orEmpty()
        return when {
            abi.startsWith("arm64") -> "arm64"
            abi.startsWith("armeabi") -> "arm"
            abi == "x86_64" -> "x86_64"
            else -> "x86"
        }
    }

    private fun javaLibDir(home: File): File {
        val release = File(home, "release")
        val arch = if (release.isFile) {
            release.readLines().firstOrNull { it.startsWith("OS_ARCH=") }?.substringAfter("=")?.trim()?.trim('"').orEmpty()
        } else ""
        for (candidate in arch.split('/')) {
            if (candidate.isEmpty()) continue
            val dir = File(home, "lib/" + candidate)
            if (dir.isDirectory) return dir
        }
        return File(home, "lib")
    }

    private fun deleteTree(file: File) {
        if (!file.exists()) return
        if (file.isDirectory) file.listFiles()?.forEach { deleteTree(it) }
        file.delete()
    }

    private fun extractTarXz(assetPath: String, dest: File, onEntry: (String) -> Unit, cancelled: () -> Boolean) {
        context.assets.open(assetPath).use { raw ->
            XZCompressorInputStream(raw).use { xz ->
                TarArchiveInputStream(xz).use { tar ->
                    while (true) {
                        if (cancelled()) throw IOException("已取消解压运行时")
                        val entry = tar.nextEntry ?: break
                        val name = entry.name.replace('\\', '/').trimStart('/').removePrefix("./")
                        if (name.isEmpty() || name == ".") continue
                        val target = File(dest, name)
                        val base = dest.canonicalFile
                        val canonical = target.canonicalFile
                        if (canonical != base && !canonical.path.startsWith(base.path + File.separator)) {
                            throw IOException("JRE 压缩包路径越界：" + entry.name)
                        }
                        if (entry.isSymbolicLink) {
                            canonical.parentFile?.mkdirs()
                            try {
                                if (canonical.exists()) canonical.delete()
                                Os.symlink(entry.linkName, canonical.absolutePath)
                            } catch (_: Throwable) {
                                // Android 某些文件系统不允许符号链接；继续解压其余文件。
                            }
                            continue
                        }
                        if (entry.isDirectory) {
                            canonical.mkdirs()
                            canonical.setExecutable(true)
                            continue
                        }
                        canonical.parentFile?.mkdirs()
                        FileOutputStream(canonical).use { output ->
                            val buffer = ByteArray(64 * 1024)
                            while (true) {
                                if (cancelled()) throw IOException("已取消解压运行时")
                                val n = tar.read(buffer)
                                if (n < 0) break
                                output.write(buffer, 0, n)
                            }
                        }
                        if (name.startsWith("bin/") || name == "lib/jexec" || name == "lib/jspawnhelper") {
                            canonical.setExecutable(true)
                        }
                        onEntry(name)
                    }
                }
            }
        }
    }

    fun ensureRuntime(
        version: Int,
        onProgress: (String, Int, String) -> Unit,
        cancelled: () -> Boolean,
    ): File {
        val home = javaHome(version)
        val versionAsset = "app_runtime/java/jre" + version
        val wantedVersion = runCatching { assetVersion(version) }.getOrDefault("")
        val currentVersion = File(home, "version").takeIf { it.isFile }?.readText()?.trim().orEmpty()
        if (javaBinary(version).isFile && File(home, "release").isFile && wantedVersion.isNotEmpty() && currentVersion == wantedVersion) {
            onProgress("运行时已就绪", 100, "JRE " + version)
            return home
        }
        if (wantedVersion.isEmpty()) throw IOException("APK 未内置 JRE " + version + " 资产")
        onProgress("清理旧运行时", 0, "JRE " + version)
        deleteTree(home)
        if (!home.mkdirs()) throw IOException("无法创建运行时目录：" + home.absolutePath)

        var entries = 0
        val listener: (String) -> Unit = { name ->
            entries++
            if (entries % 24 == 0) {
                onProgress("解压 " + versionAsset, 5 + (entries % 60), name.substringAfterLast('/'))
            }
        }
        onProgress("解压通用运行时组件", 3, "universal.tar.xz")
        extractTarXz(versionAsset + "/universal.tar.xz", home, listener, cancelled)
        val binName = "bin-" + jreAssetArch() + ".tar.xz"
        onProgress("解压设备架构运行时组件", 55, binName)
        extractTarXz(versionAsset + "/" + binName, home, listener, cancelled)

        // FCL 对 Android 的 JRE 兼容修补：替换 libawt_xawt、libjsound，处理 libfreetype 命名。
        val nativeDir = File(context.applicationInfo.nativeLibraryDir)
        val libDir = javaLibDir(home)
        if (libDir.isDirectory) {
            val freetype6 = File(libDir, "libfreetype.so.6")
            val freetype = File(libDir, "libfreetype.so")
            if (freetype6.isFile && (!freetype.exists() || freetype.length() != freetype6.length())) {
                freetype6.renameTo(freetype)
            }
            for (name in listOf("libawt_xawt.so", "libjsound.so")) {
                val src = File(nativeDir, name)
                if (src.isFile) {
                    val dst = File(libDir, name)
                    dst.delete()
                    src.copyTo(dst, overwrite = true)
                }
            }
        }
        File(home, "version").writeText(wantedVersion, Charsets.UTF_8)
        onProgress("运行时安装完成", 100, "JRE " + version)
        return home
    }
}
