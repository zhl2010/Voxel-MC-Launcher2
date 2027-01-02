package com.voxel.launcher.data

import com.voxel.launcher.bridge.CryptoBridge
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

/**
 * 自研 Android 加载器安装器：目前支持 Fabric 与 Quilt 的 profile/json 安装。
 * 复用桌面版做法：把官方 profile 重写为 <mc>-<loader>-<loaderVersion> 实例并下载其 Java 依赖库。
 * Forge / NeoForge 安装器需要 JVM 执行官方 installer，将在 Java 运行时接入后实现。
 */
class LoaderInstaller(private val root: File) {
    data class Summary(val instanceId: String, val loader: String, val loaderVersion: String, val libraryCount: Int)

    private fun readText(url: String): String {
        val connection = (URL(url).openConnection() as HttpURLConnection).apply {
            connectTimeout = 15_000
            readTimeout = 30_000
            setRequestProperty("Accept", "application/json")
            setRequestProperty("User-Agent", "VoxelLauncher-Android/2.6.1 (GPL-3.0-or-later)")
        }
        try {
            if (connection.responseCode !in 200..299) throw IOException("HTTP " + connection.responseCode)
            return connection.inputStream.bufferedReader(Charsets.UTF_8).use { it.readText() }
        } finally {
            connection.disconnect()
        }
    }

    private fun getJsonArray(url: String): JSONArray = JSONArray(readText(url))

    private fun fabricVersions(mc: String): List<Pair<String, Boolean>> {
        val url = "https://meta.fabricmc.net/v2/versions/loader/" + URLEncoder.encode(mc, "UTF-8")
        val array = getJsonArray(url)
        val out = ArrayList<Pair<String, Boolean>>()
        for (i in 0 until array.length()) {
            val loader = array.optJSONObject(i)?.optJSONObject("loader") ?: continue
            val version = loader.optString("version")
            if (version.isNotEmpty()) out += version to loader.optBoolean("stable", false)
        }
        return out
    }

    private fun quiltVersions(mc: String): List<String> {
        val url = "https://meta.quiltmc.org/v3/versions/loader/" + URLEncoder.encode(mc, "UTF-8")
        val array = getJsonArray(url)
        val stable = ArrayList<String>()
        val unstable = ArrayList<String>()
        for (i in 0 until array.length()) {
            val version = array.optJSONObject(i)?.optJSONObject("loader")?.optString("version").orEmpty()
            if (version.isEmpty()) continue
            if (version.contains('-')) unstable += version else stable += version
        }
        return stable + unstable
    }

    private fun mavenPath(name: String): String {
        val parts = name.split(':')
        if (parts.size < 3) throw IOException("无效的 Maven 坐标：" + name)
        val group = parts[0].replace('.', '/')
        val artifact = parts[1]
        val version = parts[2]
        val classifier = if (parts.size > 3 && parts[3].isNotEmpty()) "-" + parts[3] else ""
        return group + "/" + artifact + "/" + version + "/" + artifact + "-" + version + classifier + ".jar"
    }

    private fun download(
        url: String,
        dest: File,
        expectedSha1: String,
        expectedSize: Long,
        onBytes: (Long) -> Unit,
        cancelled: () -> Boolean,
    ) {
        dest.parentFile?.mkdirs()
        if (dest.exists() && (expectedSize <= 0 || dest.length() == expectedSize) &&
            (expectedSha1.isEmpty() || CryptoBridge.sha1FileHex(dest.absolutePath) == expectedSha1)) {
            onBytes(dest.length())
            return
        }
        if (cancelled()) throw IOException("下载已取消")
        val part = File(dest.parentFile, dest.name + ".part")
        try {
            val connection = (URL(url).openConnection() as HttpURLConnection).apply {
                connectTimeout = 15_000
                readTimeout = 30_000
                setRequestProperty("User-Agent", "VoxelLauncher-Android/2.6.1 (GPL-3.0-or-later)")
            }
            try {
                if (connection.responseCode !in 200..299) throw IOException("HTTP " + connection.responseCode + "：" + url)
                connection.inputStream.use { input ->
                    FileOutputStream(part).use { output ->
                        val buffer = ByteArray(64 * 1024)
                        while (true) {
                            if (cancelled()) throw IOException("下载已取消")
                            val n = input.read(buffer)
                            if (n < 0) break
                            output.write(buffer, 0, n)
                            onBytes(n.toLong())
                        }
                    }
                }
            } finally {
                connection.disconnect()
            }
            if (expectedSize > 0 && part.length() != expectedSize) throw IOException("文件大小不符：" + dest.name)
            if (expectedSha1.isNotEmpty() && CryptoBridge.sha1FileHex(part.absolutePath) != expectedSha1) {
                throw IOException("SHA-1 校验失败：" + dest.name)
            }
            if (dest.exists()) dest.delete()
            if (!part.renameTo(dest)) {
                part.copyTo(dest, overwrite = true)
                part.delete()
            }
            onBytes(0)
        } catch (e: Exception) {
            part.delete()
            throw e
        }
    }

    fun install(
        loader: String,
        mcVersion: String,
        requestedVersion: String = "",
        onProgress: (percent: Int, detail: String) -> Unit,
        cancelled: () -> Boolean,
    ): Summary {
        if (loader != "fabric" && loader != "quilt") throw IOException("当前 Android 加载器安装器暂只支持 Fabric / Quilt")
        if (mcVersion.isBlank()) throw IOException("缺少 Minecraft 版本")
        onProgress(0, "获取 " + loader.replaceFirstChar { it.uppercase() } + " 加载器列表")
        val versions: List<String>
        val loaderVersion: String
        if (loader == "fabric") {
            val list = fabricVersions(mcVersion)
            if (list.isEmpty()) throw IOException("该 Minecraft 版本没有可用的 Fabric 加载器")
            versions = list.map { it.first }
            loaderVersion = requestedVersion.ifBlank { (list.firstOrNull { it.second } ?: list.first()).first }
        } else {
            versions = quiltVersions(mcVersion)
            if (versions.isEmpty()) throw IOException("该 Minecraft 版本没有可用的 Quilt 加载器")
            loaderVersion = requestedVersion.ifBlank { versions.first() }
        }
        if (loaderVersion !in versions) throw IOException(loader + " " + loaderVersion + " 不支持 Minecraft " + mcVersion)
        onProgress(5, loader.replaceFirstChar { it.uppercase() } + " " + loaderVersion)
        val profileUrl = if (loader == "fabric") {
            "https://meta.fabricmc.net/v2/versions/loader/" + URLEncoder.encode(mcVersion, "UTF-8") + "/" +
                URLEncoder.encode(loaderVersion, "UTF-8") + "/profile/json"
        } else {
            "https://meta.quiltmc.org/v3/versions/loader/" + URLEncoder.encode(mcVersion, "UTF-8") + "/" +
                URLEncoder.encode(loaderVersion, "UTF-8") + "/profile/json"
        }
        val profile = JSONObject(readText(profileUrl))
        val instanceId = mcVersion + "-" + loader + "-" + loaderVersion
        profile.put("id", instanceId)
        profile.put("inheritsFrom", mcVersion)
        if (profile.optString("type").isEmpty()) profile.put("type", "release")
        if (!profile.has("libraries")) profile.put("libraries", JSONArray())

        val libraries = profile.optJSONArray("libraries") ?: JSONArray()
        data class PlannedLibrary(val url: String, val path: String, val sha1: String, val size: Long)
        val planned = ArrayList<PlannedLibrary>()
        for (i in 0 until libraries.length()) {
            val lib = libraries.optJSONObject(i) ?: continue
            val artifact = lib.optJSONObject("downloads")?.optJSONObject("artifact")
            if (artifact != null && artifact.optString("url").isNotEmpty()) {
                val path = artifact.optString("path").ifEmpty { mavenPath(lib.optString("name")) }
                planned += PlannedLibrary(artifact.optString("url"), path, artifact.optString("sha1"), artifact.optLong("size", 0))
                continue
            }
            val name = lib.optString("name")
            if (name.isEmpty()) continue
            val base = lib.optString("url").ifEmpty { "https://libraries.minecraft.net/" }.trimEnd('/') + "/"
            val rel = mavenPath(name)
            val url = if (base.startsWith("https://")) base + rel else throw IOException("拒绝非 HTTPS 的库地址：" + base)
            planned += PlannedLibrary(url, rel, "", 0)
        }

        onProgress(10, "下载 " + planned.size + " 个加载器依赖库")
        val librariesDir = File(root, "libraries")
        val versionDir = File(root, "versions/" + instanceId)
        val profileFile = File(versionDir, instanceId + ".json")
        val tempProfile = File(versionDir, instanceId + ".json.tmp")
        try {
            var processed = 0
            for (lib in planned) {
                if (cancelled()) throw IOException("下载已取消")
                val dest = File(librariesDir, lib.path)
                download(lib.url, dest, lib.sha1, lib.size, { }, cancelled)
                processed++
                onProgress((10 + processed * 85 / maxOf(1, planned.size)).coerceIn(10, 95), "依赖库 " + processed + "/" + planned.size + " · " + lib.path.substringAfterLast('/'))
            }
            if (!versionDir.exists() && !versionDir.mkdirs()) throw IOException("无法创建实例目录")
            tempProfile.writeText(profile.toString(2), Charsets.UTF_8)
            if (profileFile.exists()) profileFile.delete()
            if (!tempProfile.renameTo(profileFile)) {
                tempProfile.copyTo(profileFile, overwrite = true)
                tempProfile.delete()
            }
            onProgress(100, instanceId)
            return Summary(instanceId, loader, loaderVersion, planned.size)
        } catch (e: Exception) {
            tempProfile.delete()
            throw e
        }
    }
}
