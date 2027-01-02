package com.voxel.launcher.data

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class LaunchPlanSdlTest {
    @get:Rule
    val temp = TemporaryFolder()

    private fun createVersion(root: File, id: String, lwjgl: String, sdl: Boolean) {
        val dir = File(root, "versions/$id").apply { mkdirs() }
        File(dir, "$id.jar").writeBytes(byteArrayOf(1))
        val libs = JSONArray().put(JSONObject().put("name", "org.lwjgl:lwjgl:$lwjgl"))
        if (sdl) libs.put(JSONObject().put("name", "org.lwjgl:lwjgl-sdl:$lwjgl"))
        val json = JSONObject()
            .put("id", id).put("type", "release").put("mainClass", "net.minecraft.client.main.Main")
            .put("assets", "17").put("javaVersion", JSONObject().put("majorVersion", 21))
            .put("libraries", libs)
            .put("arguments", JSONObject().put("jvm", JSONArray()).put("game", JSONArray().put("--version").put("\${version_name}")))
        File(dir, "$id.json").writeText(json.toString())
    }

    @Test
    fun latestSdl3VersionMapsToLwjgl341AndIsFlagged() {
        val root = temp.newFolder("sdl")
        createVersion(root, "26.4.1", "3.4.3-mojang", true)
        val plan = LaunchPlanner(root).build("26.4.1", AccountProfile("Steve", "uuid", "offline"))
        assertEquals("3.4.1", plan.lwjglVersion)
        assertTrue(plan.usesSdl3)
    }

    @Test
    fun legacyGlfwVersionUsesLwjgl333() {
        val root = temp.newFolder("glfw")
        createVersion(root, "1.21.4", "3.3.3", false)
        val plan = LaunchPlanner(root).build("1.21.4", AccountProfile("Steve", "uuid", "offline"))
        assertEquals("3.3.3", plan.lwjglVersion)
        assertFalse(plan.usesSdl3)
        assertEquals(listOf("--version", "1.21.4"), plan.gameArgs)
    }
}
