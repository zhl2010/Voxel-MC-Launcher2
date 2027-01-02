package com.voxel.launcher.data

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class ContentManagerTest {
    @get:Rule
    val temp = TemporaryFolder()

    private fun makeJar(dir: File, name: String, entries: Map<String, String>): File {
        dir.mkdirs()
        val jar = File(dir, name)
        ZipOutputStream(jar.outputStream()).use { zip ->
            for ((path, body) in entries) {
                zip.putNextEntry(ZipEntry(path))
                zip.write(body.toByteArray(Charsets.UTF_8))
                zip.closeEntry()
            }
        }
        return jar
    }

    @Test
    fun recognizesFabricApiByRealModIdRegardlessOfFileName() {
        val root = temp.newFolder("game")
        val manager = ContentManager(root)
        val mods = File(root, "mods")
        makeJar(mods, "renamed-random-file.jar", mapOf(
            "fabric.mod.json" to "{\"schemaVersion\":1,\"id\":\"fabric-api\",\"version\":\"0.100.0\"}"
        ))
        val dep = ContentDependency(projectId = "P7dR8mSH", versionId = "", dependencyType = "required", projectName = "Fabric API", projectSlug = "fabric-api")
        assertTrue(manager.isDependencySatisfied(dep))
    }

    @Test
    fun recognizesQuiltProvidesAndNeoForgeTomlModId() {
        val root = temp.newFolder("game")
        val manager = ContentManager(root)
        val mods = File(root, "mods")
        makeJar(mods, "arch.jar", mapOf(
            "quilt.mod.json" to "{\"quilt_loader\":{\"id\":\"architectury\",\"provides\":[\"architectury-api\"]}}"
        ))
        makeJar(mods, "neoforge.jar", mapOf(
            "META-INF/neoforge.mods.toml" to "modLoader=\"javafml\"\n[[mods]]\nmodId=\"sodium\"\nversion=\"0.6\""
        ))
        assertTrue(manager.isDependencySatisfied(ContentDependency("1", "", "required", "Architectury API", "architectury-api")))
        assertTrue(manager.isDependencySatisfied(ContentDependency("AANobbMI", "", "required", "Sodium", "sodium")))
        assertFalse(manager.isDependencySatisfied(ContentDependency("IRIS", "", "required", "Iris Shaders", "iris")))
    }

    @Test
    fun listsAndDeletesOnlyInstalledContentInsideManagedDirectory() {
        val root = temp.newFolder("game")
        val manager = ContentManager(root)
        val mods = File(root, "mods")
        val jar = makeJar(mods, "example.jar", mapOf("fabric.mod.json" to "{\"id\":\"example\"}"))
        val rows = manager.list("mod")
        assertTrue(rows.any { it.name == "example.jar" })
        assertTrue(manager.delete("mod", rows.first { it.path == jar.absolutePath }))
        assertFalse(jar.exists())
    }
}
