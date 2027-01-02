package com.voxel.launcher.data

import com.voxel.launcher.bridge.CryptoBridge
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

/**
 * Android 端 Minecraft 版本下载器。
 *
 * 负责版本 JSON、客户端 jar、库文件与资源索引/资源对象的下载和 SHA-1 校验。
 * Android 原生图形层尚未接入，因此这里只选择不依赖桌面 OS 的 Java 库；Linux/Windows
 * 原生库不会被错误地下载到手机。
 */
class MinecraftInstaller(private val root: File) {
    data class Summary(val versionId: String, val files: Int, val bytes: Long)

    private fun digestHex(file: File, algorithm: String): String {
        val digest = MessageDigest.getInstance(algorithm)
        file.inputStream().use { input ->
            val buffer = ByteArray(128 * 1024)
            while (true) {
                val n = input.read(buffer)
                if (n < 0) break
                digest.update(buffer, 0, n)
            }
        }
        return digest.digest().joinToString("") { "%02x".format(it) }
    }

    fun sha1Hex(file: File): String = CryptoBridge.sha1FileHex(file.absolutePath)
    fun sha256Hex(file: File): String = digestHex(file, "SHA-256")

    private fun readText(url: String): String {
        val connection = (URL(url).openConnection() as HttpURLConnection).apply {
            connectTimeout = 15_000
            readTimeout = 30_000
            setRequestProperty("User-Agent", "VoxelLauncher-Android/2.6.1 (GPL-3.0-or-later)")
        }
        try {
            if (connection.responseCode !in 200..299) throw IOException("下载失败：HTTP " + connection.responseCode)
            return connection.inputStream.bufferedReader(Charsets.UTF_8).use { it.readText() }
        } finally {
            connection.disconnect()
        }
    }

    private fun rulesAllow(library: JSONObject): Boolean {
        val rules: JSONArray = library.optJSONArray("rules") ?: return true
        var allowed = false
        for (i in 0 until rules.length()) {
            val rule = rules.optJSONObject(i) ?: continue
            if (!ruleMatches(rule)) continue
            allowed = rule.optString("action") == "allow"
        }
        return allowed
    }

    private fun ruleMatches(rule: JSONObject): Boolean {
        val features = rule.optJSONObject("features")
        if (features != null) {
            val keys = features.keys()
            while (keys.hasNext()) {
                val key = keys.next()
                // 当前不启用 demo、自定义分辨率等启动特性，只匹配值为 false 或未要求的规则。
                if (features.optBoolean(key, false)) return false
            }
        }
        val os = rule.optJSONObject("os")
        if (os != null) {
            val name = os.optString("name")
            if (name.isNotEmpty() && name != "android") return false
            val arch = os.optString("arch")
            if (arch.isNotEmpty() && arch != "aarch64" && arch != "arm64") return false
            val version = os.optString("version")
            if (version.isNotEmpty()) {
                val release = System.getProperty("os.version").orEmpty()
                if (!Regex(version).containsMatchIn(release)) return false
            }
        }
        return true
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
        if (dest.exists() && dest.isFile) {
            val sizeOk = expectedSize <= 0 || dest.length() == expectedSize
            if (sizeOk && (expectedSha1.isEmpty() || sha1Hex(dest) == expectedSha1)) {
                onBytes(dest.length())
                return
            }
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
                if (connection.responseCode !in 200..299) throw IOException("下载失败：HTTP " + connection.responseCode)
                var written = 0L
                connection.inputStream.use { input ->
                    FileOutputStream(part).use { output ->
                        val buffer = ByteArray(64 * 1024)
                        while (true) {
                            if (cancelled()) throw IOException("下载已取消")
                            val n = input.read(buffer)
                            if (n < 0) break
                            output.write(buffer, 0, n)
                            written += n
                            onBytes(n.toLong())
                        }
                    }
                }
                if (expectedSize > 0 && written != expectedSize) {
                    throw IOException("文件大小不符：" + dest.name)
                }
            } finally {
                connection.disconnect()
            }
            if (expectedSha1.isNotEmpty() && sha1Hex(part) != expectedSha1) {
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
        versionId: String,
        versionUrl: String,
        onProgress: (stage: String, percent: Int, detail: String) -> Unit,
        cancelled: () -> Boolean,
    ): Summary {
        if (!root.exists() && !root.mkdirs()) throw IOException("无法创建游戏目录：" + root.absolutePath)
        val versionsDir = File(root, "versions")
        val versionDir = File(versionsDir, versionId)
        if (!versionDir.exists()) versionDir.mkdirs()
        val librariesDir = File(root, "libraries")
        val assetsDir = File(root, "assets")

        onProgress("获取版本信息", 0, versionId)
        val versionText = readText(versionUrl)
        val versionJson = JSONObject(versionText)
        val versionJsonFile = File(versionDir, versionId + ".json")
        versionJsonFile.writeText(versionText, Charsets.UTF_8)

        val clientObj = versionJson.getJSONObject("downloads").getJSONObject("client")
        val clientUrl = clientObj.getString("url")
        val clientSha1 = clientObj.optString("sha1")
        val clientSize = clientObj.optLong("size", 0)
        val clientJar = File(versionDir, versionId + ".jar")

        val assetIndexObj = versionJson.getJSONObject("assetIndex")
        val assetIndexId = assetIndexObj.optString("id")
        val assetIndexUrl = assetIndexObj.getString("url")
        val assetIndexSha1 = assetIndexObj.optString("sha1")
        val assetIndexSize = assetIndexObj.optLong("size", 0)
        val assetIndexText = readText(assetIndexUrl)
        val assetIndexFile = File(assetsDir, "indexes/" + assetIndexId + ".json")
        assetIndexFile.parentFile?.mkdirs()
        assetIndexFile.writeText(assetIndexText, Charsets.UTF_8)
        val assetObjects = JSONObject(assetIndexText).optJSONObject("objects") ?: JSONObject()

        val libraries = ArrayList<JSONObject>()
        val libArray = versionJson.optJSONArray("libraries") ?: JSONArray()
        for (i in 0 until libArray.length()) {
            val lib = libArray.optJSONObject(i) ?: continue
            if (!rulesAllow(lib)) continue
            val artifact = lib.optJSONObject("downloads")?.optJSONObject("artifact") ?: continue
            if (artifact.optString("url").isNotEmpty()) libraries += lib
        }

        var totalBytes = clientSize + assetIndexSize
        val assetEntries = ArrayList<Triple<String, JSONObject, Long>>()
        val keys = assetObjects.keys()
        while (keys.hasNext()) {
            val name = keys.next()
            val obj = assetObjects.optJSONObject(name) ?: continue
            val hash = obj.optString("hash")
            if (hash.isEmpty()) continue
            val size = obj.optLong("size", 0)
            assetEntries += Triple(name, obj, size)
            totalBytes += size
        }
        val libraryEntries = ArrayList<Pair<String, JSONObject>>()
        for (lib in libraries) {
            val artifact = lib.optJSONObject("downloads")!!.optJSONObject("artifact")!!
            val path = artifact.optString("path")
            if (path.isEmpty()) continue
            libraryEntries += path to artifact
            totalBytes += artifact.optLong("size", 0)
        }
        if (totalBytes <= 0) totalBytes = 1

        var completed = 0L
        var lastReport = 0L
        var fileCount = 0
        fun advance(bytes: Long, stage: String, detail: String, force: Boolean = false) {
            completed += bytes
            val now = System.currentTimeMillis()
            if (force || now - lastReport >= 160) {
                lastReport = now
                val percent = ((completed.coerceAtMost(totalBytes) * 100) / totalBytes).toInt().coerceIn(0, 100)
                onProgress(stage, percent, detail)
            }
        }
        fun step(delta: Long, stage: String, detail: String) {
            if (delta > 0) advance(delta, stage, detail, true)
            else if (detail.isNotEmpty()) onProgress(stage, ((completed * 100) / totalBytes).toInt().coerceIn(0, 100), detail)
        }

        try {
            onProgress("下载客户端", 0, versionId + ".jar")
            download(clientUrl, clientJar, clientSha1, clientSize, { step(it, "下载客户端", versionId + ".jar") }, cancelled)
            fileCount++
            onProgress("资源索引", ((completed * 100) / totalBytes).toInt().coerceIn(0, 100), assetIndexId + ".json")
            // 资源索引已在上面写入，补计其大小仅用于进度。
            if (assetIndexSize > 0) advance(assetIndexSize, "资源索引", assetIndexId + ".json", true)

            val libTotal = libraryEntries.size
            for ((index, entry) in libraryEntries.withIndex()) {
                if (cancelled()) throw IOException("下载已取消")
                val (path, artifact) = entry
                val dest = File(librariesDir, path)
                download(
                    artifact.optString("url"), dest, artifact.optString("sha1"), artifact.optLong("size", 0),
                    { step(it, "下载依赖库", path.substringAfterLast('/')) }, cancelled,
                )
                fileCount++
                if (index % 8 == 0 || index == libTotal - 1) {
                    onProgress("下载依赖库", ((completed * 100) / totalBytes).toInt().coerceIn(0, 100), (index + 1).toString() + "/" + libTotal)
                }
            }

            val assetsTotal = assetEntries.size
            for ((index, entry) in assetEntries.withIndex()) {
                if (cancelled()) throw IOException("下载已取消")
                val (_, obj, _) = entry
                val hash = obj.optString("hash")
                val prefix = hash.substring(0, 2)
                val dest = File(assetsDir, "objects/" + prefix + "/" + hash)
                download(
                    "https://resources.download.minecraft.net/" + prefix + "/" + hash, dest, hash,
                    obj.optLong("size", 0),
                    { step(it, "下载游戏资源", (index + 1).toString() + "/" + assetsTotal) }, cancelled,
                )
                fileCount++
            }
            onProgress("安装完成", 100, versionId)
            return Summary(versionId, fileCount, completed)
        } catch (e: Exception) {
            onProgress("安装失败", ((completed * 100) / totalBytes).toInt().coerceIn(0, 100), e.message ?: "未知错误")
            throw e
        }
    }
}
