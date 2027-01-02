package com.voxel.launcher

import android.app.Activity
import android.content.Context
import android.content.pm.ActivityInfo
import android.os.Bundle
import android.text.InputType
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowManager
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import android.view.inputmethod.InputMethodManager
import android.widget.Button
import android.widget.FrameLayout
import android.widget.TextView
import com.tungsten.fclauncher.bridge.FCLBridge
import com.tungsten.fcl.game.sdl.SdlBridge
import org.libsdl.app.SDLActivity
import com.voxel.launcher.data.AccountProfile
import com.voxel.launcher.data.LaunchPlanner
import com.voxel.launcher.runtime.AndroidGameLauncher
import org.lwjgl.glfw.CallbackBridge
import java.io.File
import java.util.UUID

/** 全屏游戏宿主：SurfaceView + FCL 原生桥 + 触摸映射鼠标 + 硬件键盘/软键盘字符输入。 */
class GameActivity : Activity(), SurfaceHolder.Callback {
    private lateinit var surfaceView: SurfaceView
    private lateinit var rootLayout: FrameLayout
    private lateinit var statusText: TextView
    private lateinit var keyboardButton: Button
    private var bridge: FCLBridge? = null
    @Volatile private var grabbed = false
    private var lastX = 0f
    private var lastY = 0f
    private val logBuffer = StringBuilder()
    private var keyboardVisible = false
    private var sdlWindowFocused = true

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        window.decorView.systemUiVisibility = (View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
            View.SYSTEM_UI_FLAG_FULLSCREEN or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION or
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE)

        val versionId = intent.getStringExtra("versionId")
        val account = loadAccount()
        if (versionId.isNullOrBlank() || account == null) {
            finish()
            return
        }

        val root = FrameLayout(this)
        rootLayout = root
        surfaceView = GameSurfaceView(this, this)
        surfaceView.holder.addCallback(this)
        surfaceView.holder.setFormat(android.graphics.PixelFormat.RGBA_8888)
        surfaceView.isFocusable = true
        surfaceView.isFocusableInTouchMode = true
        root.addView(surfaceView, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))

        statusText = TextView(this).apply {
            setTextColor(android.graphics.Color.WHITE)
            setBackgroundColor(android.graphics.Color.argb(120, 0, 0, 0))
            textSize = 9f
            setPadding(12, 6, 12, 6)
            maxLines = 4
            text = "正在准备 Android 运行环境…"
        }
        val statusParams = FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.START)
        statusParams.setMargins(18, 18, 180, 0)
        root.addView(statusText, statusParams)

        keyboardButton = Button(this).apply {
            text = "键盘"
            textSize = 12f
            setOnClickListener { toggleKeyboard() }
            setBackgroundColor(android.graphics.Color.argb(170, 20, 30, 34))
            setTextColor(android.graphics.Color.WHITE)
        }
        val buttonParams = FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.END)
        buttonParams.setMargins(0, 16, 16, 0)
        root.addView(keyboardButton, buttonParams)
        setContentView(root)
        surfaceView.setOnTouchListener { _, event -> handleTouch(event) }
        surfaceView.requestFocus()
    }

    private fun loadAccount(): AccountProfile? {
        val prefs = getSharedPreferences("voxel_android", Context.MODE_PRIVATE)
        if (prefs.getString("accountType", "offline") == "msa") {
            val name = prefs.getString("accountName", "").orEmpty()
            val uuid = prefs.getString("accountUuid", "").orEmpty()
            if (name.isEmpty() || uuid.isEmpty()) return null
            return AccountProfile(name, uuid, "msa", prefs.getString("msAccessToken", "").orEmpty(), prefs.getString("msRefreshToken", "").orEmpty(), prefs.getLong("msExpiresAt", 0))
        }
        val name = prefs.getString("offlineName", "").orEmpty()
        if (name.isEmpty()) return null
        val uuid = UUID.nameUUIDFromBytes(("OfflinePlayer:" + name).toByteArray(Charsets.UTF_8)).toString()
        return AccountProfile(name, uuid, "offline")
    }

    override fun setRequestedOrientation(requestedOrientation: Int) {
        // SDL 会根据窗口尺寸请求方向，这里始终锁定横屏，与 FCL 的 JVMActivity 行为一致。
        super.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE)
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (sdlWindowFocused != hasFocus) {
            sdlWindowFocused = hasFocus
            if (SdlBridge.sdlEnabled) runCatching { SDLActivity.nativeFocusChanged(hasFocus) }
        }
    }

    override fun onResume() {
        super.onResume()
        if (SdlBridge.sdlEnabled) {
            runCatching { SDLActivity.nativeFocusChanged(true) }
        }
    }

    override fun onPause() {
        if (SdlBridge.sdlEnabled) {
            runCatching { SDLActivity.nativeFocusChanged(false) }
        }
        super.onPause()
    }

    /** SDL 原生层会按名称在当前 Activity 类上查找这个 JNI 回调；非 SDLActivity 宿主必须桥接。 */
    fun messageboxShowMessageBox(
        flags: Int,
        title: String?,
        message: String?,
        buttonFlags: IntArray?,
        buttonIds: IntArray?,
        buttonTexts: Array<String>?,
        colors: IntArray?,
    ): Int = SDLActivity.messageboxShowMessageBox(this, flags, title, message, buttonFlags, buttonIds, buttonTexts, colors)

    override fun surfaceCreated(holder: SurfaceHolder) {
        val versionId = intent.getStringExtra("versionId") ?: return
        val account = loadAccount() ?: return
        val frame = holder.surfaceFrame
        val width = frame.width().takeIf { it > 0 } ?: surfaceView.width.takeIf { it > 0 } ?: 1280
        val height = frame.height().takeIf { it > 0 } ?: surfaceView.height.takeIf { it > 0 } ?: 720
        Thread({
            try {
                val plan = LaunchPlanner(File(filesDir, "minecraft")).build(versionId, account)
                runOnUiThread { startGame(plan, account, holder.surface, width, height) }
            } catch (t: Throwable) {
                showStatus("启动计划生成失败：" + t.message)
            }
        }, "voxel-plan-builder").start()
    }

    private fun startGame(
        plan: com.voxel.launcher.data.LaunchPlan,
        account: AccountProfile,
        surface: android.view.Surface,
        width: Int,
        height: Int,
    ) {
        try {
            if (plan.usesSdl3) {
                SdlBridge.prepareSurface(this, surface, rootLayout)
            }
            val launcher = AndroidGameLauncher(this)
            bridge = launcher.start(
                plan = plan,
                account = account,
                surface = surface,
                width = width,
                height = height,
                onLog = { chunk -> runOnUiThread { appendStatus(chunk) } },
                onExit = { code ->
                    runOnUiThread {
                        statusText.text = "游戏已退出（退出码 " + code + "）"
                        surfaceView.postDelayed({ finishAndRemoveTask() }, 1800)
                    }
                },
                onCursorMode = { mode -> grabbed = mode == FCLBridge.CursorDisabled },
            )
            if (plan.usesSdl3) SdlBridge.syncResolution(width, height)
            showStatus("JVM 启动中：Java " + plan.javaMajorVersion + " · " + plan.mainClass + (if (plan.usesSdl3) " · SDL3" else " · GLFW"))
        } catch (t: Throwable) {
            showStatus("启动失败：" + (t.message ?: t.javaClass.simpleName))
        }
    }

    private fun appendStatus(chunk: String) {
        synchronized(logBuffer) {
            logBuffer.append(chunk)
            if (logBuffer.length > 1800) logBuffer.delete(0, logBuffer.length - 1800)
            val lines = logBuffer.toString().trim().lines().takeLast(3).joinToString("\n")
            statusText.text = lines
        }
    }

    private fun showStatus(message: String) {
        statusText.text = message
    }

    private fun toggleKeyboard() {
        surfaceView.requestFocus()
        val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as InputMethodManager
        if (!keyboardVisible) {
            imm.showSoftInput(surfaceView, InputMethodManager.SHOW_IMPLICIT)
        } else {
            imm.hideSoftInputFromWindow(surfaceView.windowToken, 0)
        }
        keyboardVisible = !keyboardVisible
    }

    private fun handleTouch(event: MotionEvent): Boolean {
        if (bridge == null) return true
        val viewW = surfaceView.width.takeIf { it > 0 } ?: return true
        val viewH = surfaceView.height.takeIf { it > 0 } ?: return true
        if (SdlBridge.sdlEnabled && runCatching { SdlBridge.isSdlRenderActive() }.getOrDefault(false)) {
            val action = when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> MotionEvent.ACTION_DOWN
                MotionEvent.ACTION_MOVE -> MotionEvent.ACTION_MOVE
                MotionEvent.ACTION_UP -> MotionEvent.ACTION_UP
                MotionEvent.ACTION_CANCEL -> MotionEvent.ACTION_CANCEL
                else -> return true
            }
            SDLActivity.onNativeTouch(
                event.deviceId,
                event.getPointerId(0),
                action,
                (event.getX(0) / viewW).coerceIn(0f, 1f),
                (event.getY(0) / viewH).coerceIn(0f, 1f),
                event.getPressure(0).coerceIn(0f, 1f),
            )
            return true
        }
        val gameW = CallbackBridge.windowWidth.takeIf { it > 0 } ?: viewW
        val gameH = CallbackBridge.windowHeight.takeIf { it > 0 } ?: viewH
        val x = event.x / viewW * gameW
        val y = event.y / viewH * gameH
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                lastX = x; lastY = y
                if (!grabbed) {
                    CallbackBridge.sendCursorPos(x, y)
                    CallbackBridge.sendGlfwMouseButton(0, CallbackBridge.getCurrentMods(), true)
                }
            }
            MotionEvent.ACTION_MOVE -> {
                if (grabbed) {
                    CallbackBridge.sendCursorDelta(x - lastX, y - lastY)
                    lastX = x; lastY = y
                } else {
                    CallbackBridge.sendCursorPos(x, y)
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                if (!grabbed) CallbackBridge.sendGlfwMouseButton(0, CallbackBridge.getCurrentMods(), false)
            }
        }
        return true
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (bridge != null && SdlBridge.sdlEnabled && runCatching { SdlBridge.isSdlRenderActive() }.getOrDefault(false)) {
            when (event.action) {
                KeyEvent.ACTION_DOWN -> { SDLActivity.onNativeKeyDown(event.keyCode); return true }
                KeyEvent.ACTION_UP -> { SDLActivity.onNativeKeyUp(event.keyCode); return true }
            }
        }
        if (bridge != null && (event.action == KeyEvent.ACTION_DOWN || event.action == KeyEvent.ACTION_UP)) {
            val glfw = AndroidKeyMap.glfwKey(event.keyCode)
            if (glfw != 0) {
                val down = event.action == KeyEvent.ACTION_DOWN
                if (down) CallbackBridge.setModifiers(glfw, true)
                val ch = if (down) AndroidKeyMap.charFor(event) else '\u0000'
                CallbackBridge.sendGlfwKey(glfw, 0, CallbackBridge.getCurrentMods(), down, ch)
                if (!down) CallbackBridge.setModifiers(glfw, false)
                return true
            }
        }
        return super.dispatchKeyEvent(event)
    }

    fun createGameInputConnection(outAttrs: EditorInfo): InputConnection {
        outAttrs.inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
        outAttrs.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN
        return object : BaseInputConnection(window.decorView, false) {
            override fun commitText(text: CharSequence?, newCursorPosition: Int): Boolean {
                if (text == null) return true
                if (SdlBridge.sdlEnabled && runCatching { SdlBridge.isSdlRenderActive() }.getOrDefault(false)) {
                    SDLActivity.commitTextInput(text.toString())
                } else {
                    text.forEach { ch -> CallbackBridge.sendGlfwChar(ch) }
                }
                return true
            }
            override fun deleteSurroundingText(beforeLength: Int, afterLength: Int): Boolean {
                repeat(beforeLength + afterLength) {
                    CallbackBridge.sendGlfwKey(259, 0, CallbackBridge.getCurrentMods(), true, '\u0000')
                    CallbackBridge.sendGlfwKey(259, 0, CallbackBridge.getCurrentMods(), false, '\u0000')
                }
                return true
            }
        }
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        if (bridge == null) CallbackBridge.sendUpdateWindowSize(width, height)
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        bridge?.setSurfaceDestroyed(true)
        if (runCatching { SdlBridge.sdlEnabled }.getOrDefault(false)) {
            runCatching { SDLActivity.getSDLSurface()?.surfaceDestroyed() }
        }
    }

    override fun onDestroy() {
        bridge?.setSurfaceDestroyed(true)
        if (runCatching { SdlBridge.sdlEnabled }.getOrDefault(false)) {
            runCatching { SdlBridge.reset() }
        }
        super.onDestroy()
    }

    private class GameSurfaceView(context: Context, private val host: GameActivity) : SurfaceView(context) {
        override fun onCreateInputConnection(outAttrs: EditorInfo): InputConnection = host.createGameInputConnection(outAttrs)
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        // 游戏内退出由 Minecraft 自己的“退出游戏”按钮完成，避免误触返回键丢掉存档。
        showStatus("请使用游戏内菜单退出游戏")
    }
}