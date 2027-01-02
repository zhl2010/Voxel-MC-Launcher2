package com.voxel.launcher.data

import com.voxel.launcher.bridge.CryptoBridge
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.Locale
import java.util.zip.ZipFile

/**
 * Android 端本地内容管理：安装/删除模组、资源包、光影包，并读取 jar 内真实 modId
 * 判断必需前置是否已经满足（不依赖文件名）。
 */
class ContentManager(private val root: File) {
    private val identityCache = HashMap<String, Pair<Long, Set<String>>>()

    fun dirFor(projectType: String): File {
        val folder = when (projectType) {
            "mod" -> "mods"
            "resourcepack" -> "resourcepacks"
            "shader" -> "shaderpacks"
            "modpack" -> "modpacks"
            else -> "mods"
        }
        return File(root, folder)
    }

    fun list(type: String): List<InstalledContent> {
        val dir = dirFor(type)
        if (!dir.isDirectory) return emptyList()
        return dir.listFiles()?.filter { it.isFile && !it.name.endsWith(".part") }?.sortedByDescending { it.lastModified() }?.map {
            InstalledContent(
                name = it.name,
                path = it.absolutePath,
                size = it.length(),
                enabled = !it.name.endsWith(".disabled"),
            )
        }.orEmpty()
    }

    fun delete(type: String, content: InstalledContent): Boolean {
        val file = File(content.path)
        val dir = dirFor(type).canonicalFile
        val target = file.canonicalFile
        if (target.parentFile != dir) throw IOException("拒绝删除内容目录之外的文件")
        val removed = target.delete()
        if (removed) identityCache.remove(target.absolutePath)
        return removed
    }

    private fun normalize(text: String): String {
        val out = StringBuilder()
        for (ch in text.lowercase(Locale.ROOT)) {
            if (ch.isLetterOrDigit()) out.append(ch)
        }
        return out.toString()
    }

    private fun identityCandidates(raw: String): Set<String> {
        val base = normalize(raw)
        val out = LinkedHashSet<String>()
        if (base.isEmpty()) return out
        out += base
        if (base.endsWith("api") && base.length > 3) out += base.dropLast(3)
        if (base.endsWith("mod") && base.length > 3) out += base.dropLast(3)
        return out
    }

    private fun sha1Hex(file: File): String = CryptoBridge.sha1FileHex(file.absolutePath)

    private fun identitiesOf(file: File): Set<String> {
        val key = file.absolutePath
        val cached = identityCache[key]
        if (cached != null && cached.first == file.lastModified()) return cached.second
        val ids = LinkedHashSet<String>()
        try {
            ZipFile(file).use { zip ->
                for (name in listOf("fabric.mod.json", "quilt.mod.json", "META-INF/neoforge.mods.toml", "META-INF/mods.toml")) {
                    val entry = zip.getEntry(name) ?: continue
                    if (entry.size > 2 * 1024 * 1024) continue
                    val text = zip.getInputStream(entry).bufferedReader(Charsets.UTF_8).use { it.readText() }
                    if (name.endsWith(".json")) {
                        val json = runCatching { JSONObject(text) }.getOrNull() ?: continue
                        val direct = if (name == "quilt.mod.json") {
                            json.optJSONObject("quilt_loader")?.optString("id").orEmpty()
                        } else {
                            json.optString("id")
                        }
                        identityCandidates(direct).forEach { ids += it }
                        val provides = json.optJSONArray("provides")
                        if (provides != null) {
                            for (i in 0 until provides.length()) {
                                val value = provides.optString(i)
                                if (value.isNotEmpty()) identityCandidates(value).forEach { ids += it }
                            }
                        }
                    } else {
                        val regex = Regex("(?m)^\\s*modId\\s*=\\s*[\"']([^\"']+)[\"']")
                        regex.findAll(text).forEach { match -> identityCandidates(match.groupValues[1]).forEach { ids += it } }
                    }
                }
            }
        } catch (_: Exception) {
            // 损坏/非标准 jar 不阻止其它模组的身份判断。
        }
        identityCache[key] = file.lastModified() to ids
        return ids
    }

    fun isDependencySatisfied(dep: ContentDependency): Boolean {
        val wanted = LinkedHashSet<String>()
        identityCandidates(dep.projectId).forEach { wanted += it }
        identityCandidates(dep.projectSlug).forEach { wanted += it }
        identityCandidates(dep.projectName).forEach { wanted += it }
        if (wanted.isEmpty()) return false
        val modsDir = dirFor("mod")
        val files = modsDir.listFiles()?.filter { it.isFile && it.name.endsWith(".jar", ignoreCase = true) } ?: return false
        for (file in files) {
            if (identitiesOf(file).any { it in wanted }) return true
        }
        return false
    }

    fun pickPrimaryFile(version: ContentVersion): ContentFile? {
        return version.files.firstOrNull { it.primary } ?: version.files.firstOrNull()
    }

    fun install(
        version: ContentVersion,
        projectType: String,
        onProgress: (percent: Int, detail: String) -> Unit,
        cancelled: () -> Boolean,
    ): File {
        val file = pickPrimaryFile(version) ?: throw IOException("这个版本没有可下载文件")
        val url = URL(file.url)
        val host = url.host.lowercase(Locale.ROOT)
        if (url.protocol != "https" || !(host == "cdn.modrinth.com" || host == "cdn-raw.modrinth.com" || host.endsWith(".modrinth.com"))) {
            throw IOException("下载地址不在允许的 Modrinth 域名内")
        }
        var fileName = file.fileName
        if (fileName.isEmpty()) fileName = version.projectId + "-" + version.id + ".jar"
        fileName = fileName.replace(Regex("[\\\\/:*?\"<>|\\u0000]"), "_")
        if (fileName == "." || fileName == "..") fileName = "download.bin"
        val dir = dirFor(projectType)
        if (!dir.exists() && !dir.mkdirs()) throw IOException("无法创建目录：" + dir.absolutePath)
        val dest = File(dir, fileName)
        val part = File(dir, fileName + ".part")
        if (cancelled()) throw IOException("下载已取消")
        onProgress(0, "连接 Modrinth CDN")
        try {
            val connection = (url.openConnection() as HttpURLConnection).apply {
                connectTimeout = 15_000
                readTimeout = 30_000
                setRequestProperty("User-Agent", "VoxelLauncher-Android/2.6.1 (GPL-3.0-or-later)")
            }
            try {
                if (connection.responseCode !in 200..299) throw IOException("下载失败：HTTP " + connection.responseCode)
                val total = if (file.size > 0) file.size else connection.contentLengthLong.coerceAtLeast(0)
                var written = 0L
                var lastPercent = -1
                connection.inputStream.use { input ->
                    FileOutputStream(part).use { output ->
                        val buffer = ByteArray(64 * 1024)
                        while (true) {
                            if (cancelled()) throw IOException("下载已取消")
                            val n = input.read(buffer)
                            if (n < 0) break
                            output.write(buffer, 0, n)
                            written += n
                            if (total > 0) {
                                val percent = ((written * 100) / total).toInt().coerceIn(0, 99)
                                if (percent != lastPercent) {
                                    lastPercent = percent
                                    onProgress(percent, "下载 " + fileName + " · " + (written / 1024) + " / " + (total / 1024) + " KB")
                                }
                            }
                        }
                    }
                }
                if (file.size > 0 && written != file.size) throw IOException("文件大小不符：" + fileName)
            } finally {
                connection.disconnect()
            }
            if (file.sha1.isNotEmpty() && sha1Hex(part) != file.sha1) {
                throw IOException("SHA-1 校验失败：" + fileName)
            }
            if (dest.exists()) dest.delete()
            if (!part.renameTo(dest)) {
                part.copyTo(dest, overwrite = true)
                part.delete()
            }
            identityCache.remove(dest.absolutePath)
            onProgress(100, "完成：" + fileName)
            return dest
        } catch (e: Exception) {
            part.delete()
            throw e
        }
    }

    private fun safeChild(root: File, relative: String): File {
        val clean = relative.replace('\\', '/').trimStart('/')
        if (clean.isEmpty() || clean.split('/').any { it == ".." || it == "." || it.isEmpty() }) {
            throw IOException("非法的压缩包路径：" + relative)
        }
        val base = root.canonicalFile
        val target = File(base, clean).canonicalFile
        if (target != base && !target.path.startsWith(base.path + File.separator)) {
            throw IOException("压缩包路径越出实例目录：" + relative)
        }
        return target
    }

    private fun deleteRecursively(file: File): Boolean {
        if (!file.exists()) return true
        if (file.isDirectory) {
            file.listFiles()?.forEach { child -> if (!deleteRecursively(child)) return false }
        }
        return file.delete()
    }

    private fun downloadToFile(
        urlText: String,
        dest: File,
        expectedSize: Long,
        expectedSha1: String,
        onBytes: (Long) -> Unit,
        cancelled: () -> Boolean,
    ) {
        val url = URL(urlText)
        if (url.protocol != "https") throw IOException("只允许通过 HTTPS 下载整合包文件")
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
            val connection = (url.openConnection() as HttpURLConnection).apply {
                connectTimeout = 15_000
                readTimeout = 30_000
                setRequestProperty("User-Agent", "VoxelLauncher-Android/2.6.1 (GPL-3.0-or-later)")
            }
            try {
                if (connection.responseCode !in 200..299) throw IOException("下载失败：HTTP " + connection.responseCode)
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
            if (expectedSha1.isNotEmpty() && sha1Hex(part) != expectedSha1) throw IOException("SHA-1 校验失败：" + dest.name)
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

    fun listModpacks(): List<InstalledModpack> {
        val dir = File(root, "modpacks")
        if (!dir.isDirectory) return emptyList()
        val out = ArrayList<InstalledModpack>()
        for (folder in dir.listFiles()?.filter { it.isDirectory && it.name != "downloads" }.orEmpty()) {
            val marker = File(folder, "modpack-instance.json")
            if (!marker.isFile) continue
            val json = runCatching { JSONObject(marker.readText(Charsets.UTF_8)) }.getOrNull() ?: continue
            out += InstalledModpack(
                folder = folder.name,
                name = json.optString("name", folder.name),
                versionId = json.optString("versionId"),
                minecraftVersion = json.optString("minecraftVersion"),
                loaderSummary = json.optString("loaderSummary"),
                fileCount = json.optInt("fileCount", 0),
                path = folder.absolutePath,
            )
        }
        return out.sortedByDescending { it.name }
    }

    fun deleteModpack(modpack: InstalledModpack): Boolean {
        val base = File(root, "modpacks").canonicalFile
        val target = File(modpack.path).canonicalFile
        if (target.parentFile != base || target.name == "downloads") throw IOException("拒绝删除整合包目录之外的文件")
        return deleteRecursively(target)
    }

    fun installModpack(
        version: ContentVersion,
        onProgress: (percent: Int, detail: String) -> Unit,
        cancelled: () -> Boolean,
    ): File {
        val primary = pickPrimaryFile(version) ?: throw IOException("这个整合包版本没有可下载文件")
        val url = URL(primary.url)
        val host = url.host.lowercase(Locale.ROOT)
        if (url.protocol != "https" || !(host == "cdn.modrinth.com" || host == "cdn-raw.modrinth.com" || host.endsWith(".modrinth.com"))) {
            throw IOException("整合包下载地址不在允许的 Modrinth 域名内")
        }
        val downloadsDir = File(root, "modpacks/downloads")
        if (!downloadsDir.exists() && !downloadsDir.mkdirs()) throw IOException("无法创建整合包下载目录")
        val archive = File(downloadsDir, (version.projectId + "-" + version.id).replace(Regex("[^A-Za-z0-9._-]"), "_") + ".mrpack")
        onProgress(0, "下载整合包 " + primary.fileName)
        var archiveDone = 0L
        val archiveSize = if (primary.size > 0) primary.size else 1L
        try {
            downloadToFile(primary.url, archive, primary.size, primary.sha1, { delta ->
                archiveDone += delta
                onProgress(((archiveDone.coerceAtMost(archiveSize) * 15) / archiveSize).toInt().coerceIn(0, 15), "下载整合包 " + primary.fileName)
            }, cancelled)
        } catch (e: Exception) {
            archive.delete()
            throw e
        }
        if (cancelled()) throw IOException("下载已取消")
        val folderName = (version.projectId + "-" + version.id).replace(Regex("[^A-Za-z0-9._-]"), "_")
        val instanceDir = File(root, "modpacks/" + folderName)
        if (instanceDir.exists() && !deleteRecursively(instanceDir)) throw IOException("无法清理旧的整合包实例目录")
        if (!instanceDir.mkdirs()) throw IOException("无法创建整合包实例目录")
        ZipFile(archive).use { zip ->
            val indexEntry = zip.getEntry("index.json") ?: throw IOException("整合包缺少 index.json")
            val indexText = zip.getInputStream(indexEntry).bufferedReader(Charsets.UTF_8).use { it.readText() }
            val index = JSONObject(indexText)
            val deps = index.optJSONObject("dependencies") ?: JSONObject()
            val gameVersion = deps.optString("minecraft")
            val loaderParts = ArrayList<String>()
            val depKeys = deps.keys()
            while (depKeys.hasNext()) {
                val key = depKeys.next()
                if (key != "minecraft") loaderParts += key + " " + deps.optString(key)
            }
            // overrides 与 client-overrides 覆盖文件
            val entries = zip.entries()
            while (entries.hasMoreElements()) {
                val entry = entries.nextElement()
                if (entry.isDirectory) continue
                val name = entry.name.replace('\\', '/')
                val prefix = when {
                    name.startsWith("overrides/") -> "overrides/"
                    name.startsWith("client-overrides/") -> "client-overrides/"
                    else -> null
                }
                if (prefix == null) continue
                if (cancelled()) throw IOException("下载已取消")
                val dest = safeChild(instanceDir, name.substring(prefix.length))
                dest.parentFile?.mkdirs()
                zip.getInputStream(entry).use { input -> FileOutputStream(dest).use { output -> input.copyTo(output) } }
            }
            val files = index.optJSONArray("files") ?: org.json.JSONArray()
            var totalBytes = 0L
            for (i in 0 until files.length()) {
                val file = files.optJSONObject(i) ?: continue
                if (file.optJSONObject("env")?.optString("client") == "unsupported") continue
                totalBytes += file.optLong("fileSize", 0)
            }
            var done = 0L
            var lastPercent = -1
            var processed = 0
            for (i in 0 until files.length()) {
                if (cancelled()) throw IOException("下载已取消")
                val file = files.optJSONObject(i) ?: continue
                if (file.optJSONObject("env")?.optString("client") == "unsupported") continue
                val path = file.optString("path")
                val dest = safeChild(instanceDir, path)
                val urls = file.optJSONArray("downloads")
                val downloadUrl = if (urls != null && urls.length() > 0) urls.optString(0) else ""
                if (downloadUrl.isEmpty()) {
                    if (!dest.exists()) throw IOException("整合包文件缺少下载地址：" + path)
                } else {
                    val hashes = file.optJSONObject("hashes")
                    downloadToFile(
                        downloadUrl, dest, file.optLong("fileSize", 0), hashes?.optString("sha1").orEmpty(),
                        { delta ->
                            done += delta
                            val percent = if (totalBytes > 0) 15 + ((done.coerceAtMost(totalBytes) * 85) / totalBytes).toInt() else 100
                            if (percent != lastPercent) {
                                lastPercent = percent
                                onProgress(percent.coerceIn(15, 99), path.substringAfterLast('/'))
                            }
                        },
                        cancelled,
                    )
                }
                processed++
                onProgress((15 + (processed * 85 / maxOf(1, files.length()))).coerceIn(15, 99), (processed).toString() + "/" + files.length() + " · " + path.substringAfterLast('/'))
            }
            val marker = JSONObject()
                .put("name", version.name.ifBlank { index.optString("name", folderName) })
                .put("versionId", version.id)
                .put("projectId", version.projectId)
                .put("minecraftVersion", gameVersion)
                .put("loaderSummary", loaderParts.joinToString(" · "))
                .put("fileCount", processed)
                .put("installedAt", System.currentTimeMillis())
            File(instanceDir, "modpack-instance.json").writeText(marker.toString(2), Charsets.UTF_8)
            File(instanceDir, "modrinth.index.json").writeText(indexText, Charsets.UTF_8)
        }
        archive.delete()
        onProgress(100, "整合包安装完成")
        return instanceDir
    }
}
