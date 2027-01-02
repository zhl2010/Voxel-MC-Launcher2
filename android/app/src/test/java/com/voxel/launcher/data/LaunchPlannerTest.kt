package com.voxel.launcher.data

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class LaunchPlannerTest {
    @get:Rule
    val temp = TemporaryFolder()

    @Test
    fun mergesVanillaAndFabricProfileAndExpandsPlaceholders() {
        val root = temp.newFolder("game")
        val baseDir = File(root, "versions/1.21.1").apply { mkdirs() }
        File(baseDir, "1.21.1.jar").writeBytes(byteArrayOf(1, 2, 3))
        val base = JSONObject()
            .put("id", "1.21.1")
            .put("type", "release")
            .put("mainClass", "net.minecraft.client.main.Main")
            .put("assets", "17")
            .put("assetIndex", JSONObject().put("id", "17"))
            .put("javaVersion", JSONObject().put("majorVersion", 21))
            .put("downloads", JSONObject().put("client", JSONObject().put("url", "https://example.invalid/client.jar")))
            .put("libraries", JSONArray()
                .put(JSONObject().put("name", "com.example:base:1.0").put("downloads", JSONObject().put("artifact", JSONObject().put("path", "com/example/base/1.0/base-1.0.jar")))))
            .put("arguments", JSONObject()
                .put("jvm", JSONArray()
                    .put("-Djava.library.path=\${natives_directory}")
                    .put(JSONObject().put("rules", JSONArray().put(JSONObject().put("action", "allow").put("os", JSONObject().put("name", "windows")))).put("value", "-OnlyWindows")))
                .put("game", JSONArray()
                    .put("--username").put("\${auth_player_name}")
                    .put("--uuid").put("\${auth_uuid}")
                    .put("--assetsDir").put("\${assets_root}")
                    .put("--version").put("\${version_name}")))
        File(baseDir, "1.21.1.json").writeText(base.toString())

        val loaderId = "1.21.1-fabric-0.20.1"
        val loaderDir = File(root, "versions/$loaderId").apply { mkdirs() }
        val loader = JSONObject()
            .put("id", loaderId)
            .put("inheritsFrom", "1.21.1")
            .put("mainClass", "net.fabricmc.loader.impl.launch.knot.KnotClient")
            .put("libraries", JSONArray().put(JSONObject().put("name", "net.fabricmc:fabric-loader:0.20.1").put("url", "https://maven.fabricmc.net/")))
        File(loaderDir, "$loaderId.json").writeText(loader.toString())
        File(root, "libraries/com/example/base/1.0").mkdirs()
        File(root, "libraries/com/example/base/1.0/base-1.0.jar").writeBytes(byteArrayOf(1))
        File(root, "libraries/net/fabricmc/fabric-loader/0.20.1").mkdirs()
        File(root, "libraries/net/fabricmc/fabric-loader/0.20.1/fabric-loader-0.20.1.jar").writeBytes(byteArrayOf(1))

        val plan = LaunchPlanner(root).build(loaderId, AccountProfile("Steve", "00000000-0000-3000-8000-000000000000", "offline"))
        assertEquals("net.fabricmc.loader.impl.launch.knot.KnotClient", plan.mainClass)
        assertEquals("1.21.1", plan.baseVersionId)
        assertEquals(21, plan.javaMajorVersion)
        assertEquals("17", plan.assetIndexName)
        assertEquals(3, plan.classpath.size)
        assertTrue(plan.jvmArgs.contains("-Dvoxel.android=1"))
        assertTrue(plan.jvmArgs.any { it.startsWith("-Djava.library.path=") })
        assertTrue(plan.jvmArgs.none { it == "-OnlyWindows" })
        assertTrue(plan.gameArgs.contains("Steve"))
        assertTrue(plan.gameArgs.contains("00000000-0000-3000-8000-000000000000"))
        assertTrue(plan.gameArgs.contains(loaderId))
    }

    @Test
    fun legacyMinecraftArgumentsAreExpanded() {
        val root = temp.newFolder("legacy")
        val dir = File(root, "versions/1.8.9").apply { mkdirs() }
        File(dir, "1.8.9.jar").writeBytes(byteArrayOf(1))
        val json = JSONObject()
            .put("id", "1.8.9").put("type", "release").put("mainClass", "net.minecraft.client.main.Main")
            .put("assets", "1.8").put("javaVersion", JSONObject().put("majorVersion", 8))
            .put("minecraftArguments", "--username \${auth_player_name} --version \${version_name} --gameDir \${game_directory}")
            .put("libraries", JSONArray())
        File(dir, "1.8.9.json").writeText(json.toString())
        val plan = LaunchPlanner(root).build("1.8.9", AccountProfile("Alex", "uuid-1", "offline"))
        assertEquals(8, plan.javaMajorVersion)
        assertEquals(listOf("--username", "Alex", "--version", "1.8.9", "--gameDir", root.absolutePath), plan.gameArgs)
    }
}