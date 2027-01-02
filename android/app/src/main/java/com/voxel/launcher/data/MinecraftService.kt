package com.voxel.launcher.data

import org.json.JSONObject
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

/** 零第三方依赖的 Minecraft / Modrinth 网络访问层，后续由 JNI 核心逐步替换或复用。 */
class MinecraftService {
    private val manifestUrl = "https://piston-meta.mojang.com/mc/game/version_manifest_v2.json"
    private val modrinthSearchUrl = "https://api.modrinth.com/v2/search"

    private fun readText(url: String): String {
        val connection = (URL(url).openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 15_000
            readTimeout = 20_000
            setRequestProperty("Accept", "application/json")
            setRequestProperty("User-Agent", "VoxelLauncher-Android/2.6.1 (GPL-3.0-or-later)")
        }
        try {
            val code = connection.responseCode
            if (code !in 200..299) throw IOException("HTTP " + code)
            return connection.inputStream.bufferedReader(Charsets.UTF_8).use { it.readText() }
        } finally {
            connection.disconnect()
        }
    }

    fun fetchManifest(): ManifestData {
        val root = JSONObject(readText(manifestUrl))
        val latest = root.optJSONObject("latest")
        val latestRelease = latest?.optString("release").orEmpty()
        val latestSnapshot = latest?.optString("snapshot").orEmpty()
        val array = root.optJSONArray("versions") ?: throw IOException("版本清单缺少 versions 字段")
        val versions = ArrayList<MinecraftVersion>(array.length())
        for (i in 0 until array.length()) {
            val item = array.optJSONObject(i) ?: continue
            val id = item.optString("id")
            if (id.isEmpty()) continue
            versions += MinecraftVersion(
                id = id,
                type = item.optString("type", "release"),
                url = item.optString("url"),
                releaseTime = item.optString("releaseTime").take(10),
            )
        }
        if (versions.isEmpty()) throw IOException("版本清单为空")
        return ManifestData(latestRelease, latestSnapshot, versions)
    }

    fun searchModrinth(query: String, type: ContentType, limit: Int, offset: Int): ContentResult {
        val facets = URLEncoder.encode("[[\"project_type:${type.key}\"]]", "UTF-8")
        val q = URLEncoder.encode(query.trim(), "UTF-8")
        val url = "$modrinthSearchUrl?query=$q&facets=$facets&limit=$limit&offset=$offset&index=relevance"
        val root = JSONObject(readText(url))
        val total = root.optInt("total", 0)
        val hits = root.optJSONArray("hits") ?: return ContentResult(total, emptyList())
        val items = ArrayList<ContentItem>(hits.length())
        for (i in 0 until hits.length()) {
            val hit = hits.optJSONObject(i) ?: continue
            val id = hit.optString("project_id")
            if (id.isEmpty()) continue
            items += ContentItem(
                projectId = id,
                slug = hit.optString("slug"),
                title = hit.optString("title", id),
                description = hit.optString("description"),
                author = hit.optString("author"),
                iconUrl = hit.optString("icon_url"),
                downloads = hit.optLong("downloads", 0L),
                projectType = hit.optString("project_type", type.key),
            )
        }
        return ContentResult(total, items)
    }

    private fun stringList(array: org.json.JSONArray?): List<String> {
        if (array == null) return emptyList()
        val out = ArrayList<String>(array.length())
        for (i in 0 until array.length()) {
            val value = array.optString(i)
            if (value.isNotEmpty()) out += value
        }
        return out
    }

    private fun parseDependency(obj: JSONObject): ContentDependency? {
        val projectId = obj.optString("project_id")
        val versionId = obj.optString("version_id")
        val type = obj.optString("dependency_type")
        if (projectId.isEmpty() && versionId.isEmpty()) return null
        return ContentDependency(projectId, versionId, type)
    }

    private fun parseContentVersion(obj: JSONObject): ContentVersion? {
        val id = obj.optString("id")
        if (id.isEmpty()) return null
        val filesArray = obj.optJSONArray("files") ?: org.json.JSONArray()
        val files = ArrayList<ContentFile>()
        for (i in 0 until filesArray.length()) {
            val f = filesArray.optJSONObject(i) ?: continue
            val url = f.optString("url")
            if (url.isEmpty()) continue
            val hashes = f.optJSONObject("hashes")
            files += ContentFile(
                url = url,
                fileName = f.optString("filename"),
                size = f.optLong("size", 0),
                sha1 = hashes?.optString("sha1").orEmpty(),
                primary = f.optBoolean("primary", false),
            )
        }
        val depsArray = obj.optJSONArray("dependencies") ?: org.json.JSONArray()
        val deps = ArrayList<ContentDependency>()
        for (i in 0 until depsArray.length()) {
            parseDependency(depsArray.optJSONObject(i) ?: continue)?.let { deps += it }
        }
        return ContentVersion(
            id = id,
            projectId = obj.optString("project_id"),
            name = obj.optString("name"),
            versionNumber = obj.optString("version_number"),
            versionType = obj.optString("version_type"),
            gameVersions = stringList(obj.optJSONArray("game_versions")),
            loaders = stringList(obj.optJSONArray("loaders")),
            files = files,
            dependencies = deps,
        )
    }

    fun fetchContentVersions(projectId: String): List<ContentVersion> {
        val url = "https://api.modrinth.com/v2/project/" + URLEncoder.encode(projectId, "UTF-8") + "/version"
        val array = org.json.JSONArray(readText(url))
        val result = ArrayList<ContentVersion>(array.length())
        for (i in 0 until array.length()) {
            parseContentVersion(array.optJSONObject(i) ?: continue)?.let { result += it }
        }
        return result
    }

    fun fetchVersionById(versionId: String): ContentVersion? {
        val url = "https://api.modrinth.com/v2/version/" + URLEncoder.encode(versionId, "UTF-8")
        return parseContentVersion(JSONObject(readText(url)))
    }

    fun fetchProjectSlugTitle(projectId: String): Pair<String, String> {
        val url = "https://api.modrinth.com/v2/project/" + URLEncoder.encode(projectId, "UTF-8")
        val obj = JSONObject(readText(url))
        return obj.optString("slug") to obj.optString("title")
    }
}
