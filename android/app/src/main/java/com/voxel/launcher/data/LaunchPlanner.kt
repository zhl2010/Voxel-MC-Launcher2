package com.voxel.launcher.data

import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.IOException

data class LaunchPlan(
    val versionId: String,
    val baseVersionId: String,
    val mainClass: String,
    val classpath: List<String>,
    val jvmArgs: List<String>,
    val gameArgs: List<String>,
    val assetsDir: String,
    val gameDir: String,
    val nativesDir: String,
    val assetIndexName: String,
    val javaMajorVersion: Int,
    val warnings: List<String>,
    val lwjglVersion: String = "3.4.1",
    val usesSdl3: Boolean = false,
) {
    fun toJson(): JSONObject = JSONObject()
        .put("versionId", versionId)
        .put("baseVersionId", baseVersionId)
        .put("mainClass", mainClass)
        .put("classpath", JSONArray(classpath))
        .put("jvmArgs", JSONArray(jvmArgs))
        .put("gameArgs", JSONArray(gameArgs))
        .put("assetsDir", assetsDir)
        .put("gameDir", gameDir)
        .put("nativesDir", nativesDir)
        .put("assetIndexName", assetIndexName)
        .put("javaMajorVersion", javaMajorVersion)
        .put("lwjglVersion", lwjglVersion)
        .put("usesSdl3", usesSdl3)
        .put("warnings", JSONArray(warnings))
}

/**
 * Android 端启动计划生成器：合并 inheritsFrom 链（原版 + Fabric/Quilt profile）、
 * 筛选当前平台可用参数、展开占位符，输出可供未来 Android JVM 宿主使用的 JVM/游戏参数。
 * 这里只生成计划，不直接启动游戏。
 */
class LaunchPlanner(private val root: File) {
    private fun readVersion(id: String): JSONObject {
        val file = File(root, "versions/$id/$id.json")
        if (!file.isFile) throw IOException("缺少版本 JSON：" + id)
        return JSONObject(file.readText(Charsets.UTF_8))
    }

    private fun ruleMatches(rule: JSONObject): Boolean {
        val features = rule.optJSONObject("features")
        if (features != null) {
            val keys = features.keys()
            while (keys.hasNext()) {
                if (features.optBoolean(keys.next(), false)) return false
            }
        }
        val os = rule.optJSONObject("os") ?: return true
        val name = os.optString("name")
        if (name.isNotEmpty() && name != "android") return false
        val arch = os.optString("arch")
        if (arch.isNotEmpty() && arch != "aarch64" && arch != "arm64") return false
        return true
    }

    private fun rulesAllow(obj: JSONObject): Boolean {
        val rules = obj.optJSONArray("rules") ?: return true
        var allowed = false
        for (i in 0 until rules.length()) {
            val rule = rules.optJSONObject(i) ?: continue
            if (!ruleMatches(rule)) continue
            allowed = rule.optString("action") == "allow"
        }
        return allowed
    }

    private fun mavenPath(name: String): String {
        val parts = name.split(':')
        if (parts.size < 3) return ""
        val group = parts[0].replace('.', '/')
        val classifier = if (parts.size > 3 && parts[3].isNotEmpty()) "-" + parts[3] else ""
        return group + "/" + parts[1] + "/" + parts[2] + "/" + parts[1] + "-" + parts[2] + classifier + ".jar"
    }

    private fun expandArguments(array: JSONArray?, values: Map<String, String>): List<String> {
        if (array == null) return emptyList()
        val out = ArrayList<String>()
        for (i in 0 until array.length()) {
            val item = array.opt(i)
            when (item) {
                is String -> out += substitute(item, values)
                is JSONObject -> {
                    if (!rulesAllow(item)) continue
                    val raw = item.opt("value")
                    val list = when (raw) {
                        is String -> listOf(raw)
                        is JSONArray -> (0 until raw.length()).map { raw.optString(it) }
                        else -> emptyList()
                    }
                    list.forEach { out += substitute(it, values) }
                }
            }
        }
        return out
    }

    private fun substitute(text: String, values: Map<String, String>): String {
        var out = text
        for ((key, value) in values) out = out.replace("\${" + key + "}", value)
        return out
    }

    fun build(instanceId: String, account: AccountProfile): LaunchPlan {
        val chain = ArrayList<Pair<String, JSONObject>>()
        var currentId = instanceId
        val visited = HashSet<String>()
        while (visited.add(currentId)) {
            val version = readVersion(currentId)
            chain += currentId to version
            val parent = version.optString("inheritsFrom")
            if (parent.isEmpty()) break
            currentId = parent
        }
        if (chain.isEmpty()) throw IOException("无法解析版本继承链")
        chain.reverse()
        val baseId = chain.first().first
        val base = chain.first().second
        val mainClass = chain.asReversed().firstNotNullOfOrNull { (_, v) -> v.optString("mainClass").takeIf { it.isNotEmpty() } } ?: ""
        if (mainClass.isEmpty()) throw IOException("版本配置缺少 mainClass")

        val librariesDir = File(root, "libraries")
        val classpath = LinkedHashSet<String>()
        val warnings = ArrayList<String>()
        for ((_, version) in chain) {
            val libs = version.optJSONArray("libraries") ?: continue
            for (i in 0 until libs.length()) {
                val lib = libs.optJSONObject(i) ?: continue
                if (!rulesAllow(lib)) continue
                val artifact = lib.optJSONObject("downloads")?.optJSONObject("artifact")
                var path = artifact?.optString("path").orEmpty()
                if (path.isEmpty()) path = mavenPath(lib.optString("name"))
                if (path.isEmpty()) continue
                val file = File(librariesDir, path)
                if (file.isFile) classpath += file.absolutePath else if (lib.optString("name").contains("lwjgl")) warnings += "缺少移动端图形适配库：" + lib.optString("name")
            }
        }
        val clientJar = File(root, "versions/$baseId/$baseId.jar")
        if (clientJar.isFile) classpath += clientJar.absolutePath else warnings += "客户端 jar 缺失：" + clientJar.name

        val gameDir = root.absolutePath
        val assetsDir = File(root, "assets").absolutePath
        val nativesDir = File(root, "versions/$instanceId/natives").absolutePath
        val assetIndex = base.optJSONObject("assetIndex")
        val assetIndexId = assetIndex?.optString("id").orEmpty().ifEmpty { base.optString("assets", "legacy") }
        val token = account.accessToken.ifEmpty { "0" }
        val userType = when (account.type) {
            "msa" -> "Xbox"
            "yggdrasil" -> "Mojang"
            else -> "legacy"
        }
        val values = mapOf(
            "auth_player_name" to account.username,
            "version_name" to instanceId,
            "game_directory" to gameDir,
            "assets_root" to assetsDir,
            "game_assets" to assetsDir,
            "assets_index_name" to assetIndexId,
            "auth_uuid" to account.uuid,
            "uuid" to account.uuid,
            "auth_access_token" to token,
            "access_token" to token,
            "auth_session" to "token:" + token + ":" + account.uuid,
            "auth_xuid" to "0",
            "clientid" to "0",
            "user_type" to userType,
            "user_properties" to "{}",
            "natives_directory" to nativesDir,
            "launcher_name" to "VoxelLauncherAndroid",
            "launcher_version" to "2.6.1",
            "version_type" to base.optString("type", "release"),
            "classpath_separator" to File.pathSeparator,
            "resolution_width" to "1280",
            "resolution_height" to "720",
            "library_directory" to librariesDir.absolutePath,
            "primary_jar" to clientJar.absolutePath,
            "classpath" to classpath.joinToString(File.pathSeparator),
        )
        val jvmArgs = ArrayList<String>()
        jvmArgs += "-Xms512M"
        jvmArgs += "-Xmx2048M"
        jvmArgs += "-Dvoxel.android=1"
        for ((_, version) in chain) {
            val arguments = version.optJSONObject("arguments") ?: continue
            jvmArgs += expandArguments(arguments.optJSONArray("jvm"), values)
        }
        val gameArgs = ArrayList<String>()
        for ((_, version) in chain) {
            val arguments = version.optJSONObject("arguments")
            val gameArray = arguments?.optJSONArray("game")
            if (gameArray != null) {
                gameArgs += expandArguments(gameArray, values)
            } else {
                val legacy = version.optString("minecraftArguments")
                if (legacy.isNotEmpty()) gameArgs += substitute(legacy, values).split(' ').filter { it.isNotEmpty() }
            }
        }
        val javaMajor = chain.asReversed().firstNotNullOfOrNull { (_, v) -> v.optJSONObject("javaVersion")?.optInt("majorVersion")?.takeIf { it > 0 } }
            ?: base.optJSONObject("javaVersion")?.optInt("majorVersion") ?: 8
        // 识别 Mojang 指定使用的 LWJGL 代际；Minecraft 26.x 开始改用 Lwjgl-sdl，
        // FCL 的 Android 运行层把它映射到 3.4.1，其余旧版本映射到 3.3.3。
        var rawLwjglVersion = ""
        var usesSdl3 = false
        for ((_, version) in chain) {
            val libs = version.optJSONArray("libraries") ?: continue
            for (i in 0 until libs.length()) {
                val name = libs.optJSONObject(i)?.optString("name").orEmpty()
                if (name.startsWith("org.lwjgl:lwjgl-sdl:")) usesSdl3 = true
                if (rawLwjglVersion.isEmpty() && name.startsWith("org.lwjgl:lwjgl:")) {
                    rawLwjglVersion = name.split(':').getOrNull(2).orEmpty()
                }
            }
        }
        val versionDigits = Regex("^[0-9]+(\\.[0-9]+)*").find(rawLwjglVersion)?.value.orEmpty()
        val parts = versionDigits.split('.').map { it.toIntOrNull() ?: 0 }
        val major = parts.getOrNull(0) ?: 0
        val minor = parts.getOrNull(1) ?: 0
        val patch = parts.getOrNull(2) ?: 0
        val lwjglVersion = if (major > 3 || (major == 3 && (minor > 4 || (minor == 4 && patch >= 1)))) "3.4.1" else "3.3.3"
        return LaunchPlan(
            versionId = instanceId,
            baseVersionId = baseId,
            mainClass = mainClass,
            classpath = classpath.toList(),
            jvmArgs = jvmArgs,
            gameArgs = gameArgs,
            assetsDir = assetsDir,
            gameDir = gameDir,
            nativesDir = nativesDir,
            assetIndexName = assetIndexId,
            javaMajorVersion = javaMajor,
            warnings = warnings,
            lwjglVersion = lwjglVersion,
            usesSdl3 = usesSdl3,
        )
    }
}
