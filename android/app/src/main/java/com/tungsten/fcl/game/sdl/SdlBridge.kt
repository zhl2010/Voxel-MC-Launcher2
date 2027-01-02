package com.tungsten.fcl.game.sdl

import android.app.Activity
import android.view.Surface
import android.view.ViewGroup
import org.libsdl.app.SDL
import org.libsdl.app.SDLActivity
import org.libsdl.app.SDLSurface

/**
 * SDL3 集成状态桥（自研精简版）。SDL3 Java 代码来自 FCL 1.3.5.6 所集成/修改的
 * zlib 许可 SDL android-project；JNI 入口由 libpojavexec.so 提供。
 */
object SdlBridge {
    @JvmStatic
    @Volatile
    var sdlEnabled: Boolean = false

    private var jniReady = false
    private var sdlInitialized = false
    private var activityRef: Activity? = null

    @JvmStatic
    @Synchronized
    fun setupJNI(): Boolean {
        if (jniReady) return true
        SDL.setupJNI()
        jniReady = true
        return true
    }

    @JvmStatic
    @Synchronized
    fun markSdlInitialized(): Boolean {
        if (sdlInitialized) return false
        sdlInitialized = true
        return true
    }

    @JvmStatic
    @Synchronized
    fun clearSdlInitialized() {
        sdlInitialized = false
    }

    @JvmStatic
    fun getSdlImeAutoShowEnabled(): Boolean = true

    @JvmStatic
    fun prepareSurface(activity: Activity, surface: Surface, layout: ViewGroup?) {
        activityRef = activity
        if (SDLActivity.getSDLSurface() == null) {
            SDL.initialize()
            SDL.setContext(activity)
            SDLActivity.externalInitialize(SDLSurface(activity), layout, surface)
        } else {
            SDLSurface.setNativeSurface(surface)
        }
    }

    @JvmStatic
    external fun isSdlRenderActive(): Boolean

    @JvmStatic
    fun syncResolution(width: Int, height: Int) {
        if (!sdlEnabled) return
        val surface = SDLActivity.getSDLSurface() ?: return
        surface.surfaceChanged()
        surface.nativeResize(width, height)
    }

    @JvmStatic
    external fun setNativeTextInputActive(active: Boolean): Boolean

    @JvmStatic
    external fun isNativeTextInputActive(): Boolean

    @JvmStatic
    @Synchronized
    fun reset() {
        activityRef = null
        jniReady = false
        sdlInitialized = false
        sdlEnabled = false
        runCatching { SDLActivity.getSDLSurface()?.surfaceDestroyed() }
        SDLSurface.clearNativeSurface()
        SDL.initialize()
    }
}
