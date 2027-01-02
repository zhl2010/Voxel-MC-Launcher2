package com.voxel.launcher.runtime

import android.app.Activity
import android.content.Context
import android.os.Build
import android.view.Surface
import com.oracle.dalvik.VMLauncher
import com.tungsten.fclauncher.bridge.FCLBridge
import com.tungsten.fclauncher.bridge.FCLBridgeCallback
import com.voxel.launcher.data.AccountProfile
import com.voxel.launcher.data.LaunchPlan
import org.lwjgl.glfw.CallbackBridge
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.util.Locale
import java.util.TimeZone

/**
 * Android 进程内 JVM 启动器：集成 GPLv3 兼容的 FCL 1.3.5.6 原生 launching/LWJGL/GL4ES 组件。
 * JRE 由 AndroidRuntimeManager 解压；JVM 参数由 Voxel 自研 LaunchPlanner 生成后再适配 Android 运行层。
 */
class AndroidGameLauncher(private val activity: Activity) {
    private val root = File(activity.filesDir, "minecraft")
    private val runtimeRoot = File(activity.filesDir, "runtime")
    private fun lwjglDir(version: String): File = File(runtimeRoot, "lwjgl/$version")
    private val cacioDir = File(runtimeRoot, "caciocavallo17")
    private val jnaDir = File(runtimeRoot, "jna")
    private val logDir = File(activity.filesDir, "logs")
    private val deviceAbi: String = Build.SUPPORTED_ABIS.firstOrNull() ?: "arm64-v8a"

    private fun copyAssetDir(assetPath: String, dest: File) {
        val children = activity.assets.list(assetPath).orEmpty()
        if (children.isEmpty()) {
            dest.parentFile?.mkdirs()
            activity.assets.open(assetPath).use { input -> FileOutputStream(dest).use { output -> input.copyTo(output) } }
            return
        }
        dest.mkdirs()
        for (child in children) copyAssetDir(assetPath + "/" + child, File(dest, child))
    }

    private fun ensureSupportAssets(lwjglVersion: String) {
        val lwjglDir = lwjglDir(lwjglVersion)
        val marker = File(lwjglDir, ".extracted")
        if (!marker.isFile) {
            if (lwjglDir.exists()) lwjglDir.deleteRecursively()
            copyAssetDir("app_runtime/lwjgl/" + lwjglVersion, lwjglDir)
            marker.writeText("1")
        }
        val cacioMarker = File(cacioDir, ".extracted")
        if (!cacioMarker.isFile) {
            if (cacioDir.exists()) cacioDir.deleteRecursively()
            copyAssetDir("app_runtime/caciocavallo17", cacioDir)
            cacioMarker.writeText("1")
        }
        val jnaSo = File(jnaDir, "libjnidispatch.so")
        if (!jnaSo.isFile) {
            jnaDir.mkdirs()
            copyAssetDir("app_runtime/jna/5.19.1/natives/" + deviceAbi + "/libjnidispatch.so", jnaSo)
        }
    }

    private fun javaLibDir(javaHome: File): File {
        val release = File(javaHome, "release")
        val arch = if (release.isFile) {
            release.readLines().firstOrNull { it.startsWith("OS_ARCH=") }?.substringAfter("=")?.trim()?.trim('"').orEmpty()
        } else ""
        for (candidate in arch.split('/')) {
            if (candidate.isEmpty()) continue
            val dir = File(javaHome, "lib/" + candidate)
            if (dir.isDirectory) return dir
        }
        return File(javaHome, "lib")
    }

    private fun libraryPath(javaHome: File, lwjglVersion: String): String {
        val libDir = javaLibDir(javaHome)
        val jvmDir = if (File(libDir, "server/libjvm.so").isFile) File(libDir, "server") else File(libDir, "client")
        val nativeDir = activity.applicationInfo.nativeLibraryDir
        val entries = listOf(
            libDir.absolutePath,
            File(libDir, "jli").absolutePath,
            jvmDir.absolutePath,
            jnaDir.absolutePath,
            File(lwjglDir(lwjglVersion), "natives/" + deviceAbi).absolutePath,
            nativeDir,
            "/system/lib64",
            "/vendor/lib64",
            "/vendor/lib64/hw",
            "/system_ext/lib64",
        )
        return entries.distinct().joinToString(":")
    }

    private fun buildArgs(plan: LaunchPlan, javaHome: File, width: Int, height: Int): Array<String> {
        val javaBin = File(javaHome, "bin/java")
        if (!javaBin.isFile) throw IOException("Java 可执行文件不存在：" + javaBin.absolutePath)
        val lwjglDir = lwjglDir(plan.lwjglVersion)
        val lwjglNatives = File(lwjglDir, "natives/" + deviceAbi).absolutePath
        val nativeDir = activity.applicationInfo.nativeLibraryDir
        val cp = ArrayList<String>()
        cp += File(lwjglDir, "lwjgl.jar").absolutePath
        lwjglDir.listFiles()?.filter { it.isFile && it.name.endsWith(".jar") && it.name != "lwjgl.jar" && it.name != "lwjgl-lwjglx.jar" }?.sortedBy { it.name }?.forEach { cp += it.absolutePath }
        for (item in plan.classpath) {
            val normalized = item.replace('\\', '/')
            if (normalized.contains("/libraries/org/lwjgl/")) continue
            if (cp.contains(item)) continue
            cp += item
        }
        val libPath = libraryPath(javaHome, plan.lwjglVersion)
        val cacioJars = cacioDir.listFiles()?.filter { it.isFile && it.name.endsWith(".jar") && it.name != "cacio-agent.jar" }?.sortedBy { it.name }?.map { it.absolutePath }.orEmpty()
        val cacioAgent = File(cacioDir, "cacio-agent.jar").absolutePath
        val cleaned = ArrayList<String>()
        var skipNext = false
        for (i in plan.jvmArgs.indices) {
            val arg = plan.jvmArgs[i]
            if (skipNext) { skipNext = false; continue }
            if (arg == "-cp" || arg == "-classpath") { skipNext = true; continue }
            if (arg.startsWith("-Djava.library.path")) continue
            cleaned += arg
        }
        cleaned += listOf(
            "-XX:ActiveProcessorCount=" + Runtime.getRuntime().availableProcessors(),
            "-Djava.library.path=" + libPath,
            "-Dext.net.resolvPath=" + File(javaHome, "resolv.conf").absolutePath,
            "-Djava.io.tmpdir=" + activity.cacheDir.absolutePath,
            "-Dos.name=Linux",
            "-Dos.version=Android-" + Build.VERSION.RELEASE,
            "-Dorg.lwjgl.opengl.libname=" + File(nativeDir, "libgl4es_114.so").absolutePath,
            "-Dorg.lwjgl.egl.libname=libEGL.so",
            "-Dorg.lwjgl.openal.libname=" + File(nativeDir, "libopenal.so").absolutePath,
            "-Dorg.lwjgl.freetype.libname=" + File(lwjglNatives, "libfreetype.so").absolutePath,
            "-Dorg.lwjgl.librarypath=" + lwjglNatives,
            "-Dorg.lwjgl.system.allocator=system",
            "-Dfml.earlyprogresswindow=false",
            "-Dglfwstub.initEgl=false",
            "-Dloader.disable_forked_guis=true",
            "-Duser.home=" + plan.gameDir,
            "-Duser.language=" + Locale.getDefault().language,
            "-Duser.country=" + Locale.getDefault().country,
            "-Duser.timezone=" + TimeZone.getDefault().id,
            "-Dorg.lwjgl.vulkan.libname=libvulkan.so",
            "-Dorg.lwjgl.spvc.libname=libspirv-cross-c-shared.so",
            "-Dsodium.checks.issue2561=false",
            "-Djdk.lang.Process.launchMechanism=FORK",
            "-Djna.boot.library.path=" + jnaDir.absolutePath,
            "-Dfml.ignoreInvalidMinecraftCertificates=true",
            "-Dfml.ignorePatchDiscrepancies=true",
            // Caciocavallo：Android 上没有 X11，用它为 AWT/Swing 提供无头桌面兼容。
            "-Djava.awt.headless=false",
            "-Dcacio.managed.screensize=" + width + "x" + height,
            "-Dcacio.font.fontmanager=sun.awt.X11FontManager",
            "-Dcacio.font.fontscaler=sun.font.FreetypeFontScaler",
            "-Dswing.defaultlaf=javax.swing.plaf.nimbus.NimbusLookAndFeel",
            "-Dawt.toolkit=com.github.caciocavallosilano.cacio.ctc.CTCToolkit",
            "-Djava.awt.graphicsenv=com.github.caciocavallosilano.cacio.ctc.CTCGraphicsEnvironment",
            "-javaagent:" + cacioAgent,
            "--add-exports=java.desktop/java.awt=ALL-UNNAMED",
            "--add-exports=java.desktop/java.awt.peer=ALL-UNNAMED",
            "--add-exports=java.desktop/sun.awt.image=ALL-UNNAMED",
            "--add-exports=java.desktop/sun.java2d=ALL-UNNAMED",
            "--add-exports=java.desktop/java.awt.dnd.peer=ALL-UNNAMED",
            "--add-exports=java.desktop/sun.awt=ALL-UNNAMED",
            "--add-exports=java.desktop/sun.awt.event=ALL-UNNAMED",
            "--add-exports=java.desktop/sun.awt.datatransfer=ALL-UNNAMED",
            "--add-exports=java.desktop/sun.font=ALL-UNNAMED",
            "--add-exports=java.base/sun.security.action=ALL-UNNAMED",
            "--add-opens=java.base/java.util=ALL-UNNAMED",
            "--add-opens=java.desktop/java.awt=ALL-UNNAMED",
            "--add-opens=java.desktop/sun.font=ALL-UNNAMED",
            "--add-opens=java.desktop/sun.java2d=ALL-UNNAMED",
            "--add-opens=java.base/java.lang.reflect=ALL-UNNAMED",
            "--add-opens=java.base/java.net=ALL-UNNAMED",
            "-Xbootclasspath/a:" + cacioJars.joinToString(":"),
        )
        val args = ArrayList<String>()
        args += javaBin.absolutePath
        args += cleaned
        args += "-cp"
        args += cp.joinToString(File.pathSeparator)
        args += plan.mainClass
        args += plan.gameArgs
        if (!plan.gameArgs.contains("--width")) { args += "--width"; args += width.toString() }
        if (!plan.gameArgs.contains("--height")) { args += "--height"; args += height.toString() }
        return args.toTypedArray()
    }

    private fun loadNativeLibraries(bridge: FCLBridge, javaHome: File) {
        val libDir = javaLibDir(javaHome)
        val jvmDir = if (File(libDir, "server/libjvm.so").isFile) File(libDir, "server") else File(libDir, "client")
        val jliDir = if (File(libDir, "jli/libjli.so").isFile) File(libDir, "jli") else libDir
        val required = listOf(
            File(jliDir, "libjli.so"),
            File(jvmDir, "libjvm.so"),
            File(libDir, "libfreetype.so"),
            File(libDir, "libverify.so"),
            File(libDir, "libjava.so"),
            File(libDir, "libnet.so"),
            File(libDir, "libnio.so"),
            File(libDir, "libawt.so"),
            File(libDir, "libawt_headless.so"),
            File(libDir, "libfontmanager.so"),
        )
        for (file in required) if (file.isFile) bridge.dlopen(file.absolutePath)
        for (file in javaHome.walkTopDown().filter { it.isFile && it.name.endsWith(".so") }.toList()) {
            bridge.dlopen(file.absolutePath)
        }
        val nativeDir = activity.applicationInfo.nativeLibraryDir
        bridge.dlopen(File(nativeDir, "libopenal.so").absolutePath)
        bridge.dlopen(File(nativeDir, "libgl4es_114.so").absolutePath)
    }

    private fun setEnvironment(bridge: FCLBridge, javaHome: File, lwjglVersion: String) {
        val nativeDir = activity.applicationInfo.nativeLibraryDir
        val libPath = libraryPath(javaHome, lwjglVersion)
        val env = linkedMapOf(
            "HOME" to root.absolutePath,
            "JAVA_HOME" to javaHome.absolutePath,
            "FCL_NATIVEDIR" to nativeDir,
            "POJAV_NATIVEDIR" to nativeDir,
            "TMPDIR" to activity.cacheDir.absolutePath,
            "PATH" to (File(javaHome, "bin").absolutePath + ":/system/bin"),
            "LD_LIBRARY_PATH" to libPath,
            "FORCE_VSYNC" to "false",
            "ALSOFT_DRIVERS" to "opensl",
            "POJAV_RENDERER" to "opengles2",
            "LIBGL_ES" to "2",
            "LIBGL_MIPMAP" to "3",
            "LIBGL_NORMALIZE" to "1",
            "LIBGL_NOINTOVLHACK" to "1",
            "LIBGL_NOERROR" to "1",
            "POJAVEXEC_EGL" to "libEGL.so",
            "SDL_OPENGL_LIBRARY" to File(nativeDir, "libgl4es_114.so").absolutePath,
            "DALVIK_JAVAVM" to FCLBridge.getJavaVMPointer().toString(),
            "DALVIK_APPLICATION" to FCLBridge.jObjectToString(activity.applicationContext).orEmpty(),
            "XDG_DATA_HOME" to File(activity.filesDir, ".local/share").absolutePath,
        )
        for ((key, value) in env) bridge.setenv(key, value)
    }

    fun start(
        plan: LaunchPlan,
        account: AccountProfile,
        surface: Surface,
        width: Int,
        height: Int,
        onLog: (String) -> Unit,
        onExit: (Int) -> Unit,
        onCursorMode: (Int) -> Unit,
    ): FCLBridge {
        val runtime = AndroidRuntimeManager(activity)
        val javaHome = runtime.javaHome(plan.javaMajorVersion)
        if (!runtime.isInstalled(plan.javaMajorVersion)) throw IOException("缺少 JRE " + plan.javaMajorVersion + "，请先在设置中安装运行时")
        ensureSupportAssets(plan.lwjglVersion)
        if (!logDir.exists()) logDir.mkdirs()
        val logFile = File(logDir, "game-latest.log")
        val args = buildArgs(plan, javaHome, width, height)
        val bridge = FCLBridge()
        bridge.logPath = fileLogPath(logFile)
        CallbackBridge.sendUpdateWindowSize(width, height)
        bridge.thread = Thread({
            try {
                bridge.receiveLog("Voxel Android JVM starting\nJRE: " + javaHome.absolutePath + "\nMain: " + plan.mainClass + "\n")
                bridge.chdir(plan.gameDir)
                setEnvironment(bridge, javaHome, plan.lwjglVersion)
                loadNativeLibraries(bridge, javaHome)
                bridge.setLdLibraryPath(libraryPath(javaHome, plan.lwjglVersion))
                bridge.setupExitTrap(bridge)
                FCLBridge.initializeHooks()
                val exitCode = VMLauncher.launchJVM(args)
                bridge.onExit(exitCode)
            } catch (t: Throwable) {
                bridge.receiveLog("Voxel Android JVM failed: " + android.util.Log.getStackTraceString(t) + "\n")
                onExit(-1)
            }
        }, "voxel-jvm-main")
        bridge.execute(surface, object : FCLBridgeCallback {
            override fun onCursorModeChange(mode: Int) { onCursorMode(mode) }
            override fun onLog(log: String) { onLog(log) }
            override fun onExit(code: Int) { onExit(code) }
        })
        return bridge
    }

    private fun fileLogPath(file: File): String = file.absolutePath
}
