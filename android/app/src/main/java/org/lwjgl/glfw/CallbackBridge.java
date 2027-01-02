package org.lwjgl.glfw;

import dalvik.annotation.optimization.CriticalNative;
import com.tungsten.fclauncher.bridge.FCLBridge;
import com.tungsten.fcl.game.sdl.SdlBridge;
import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/**
 * Android 应用进程侧的 LWJGL 回调桥（Dalvik/ART 侧）。游戏 JVM 内的 CallbackBridge 来自
 * FCL 修改版 LWJGL jar；两个运行时通过 libpojavexec 的原生输入队列通信。
 * 来源：FoldCraftLauncher 1.3.5.6（GPLv3），已去掉 SDL/游戏手柄与界面依赖。
 */
public final class CallbackBridge {
    private CallbackBridge() {}

    private static FCLBridge fclBridge = null;
    private static volatile boolean isGrabbing = false;
    private static volatile boolean cleanroomActive = false;
    public static volatile int windowWidth = FCLBridge.DEFAULT_WIDTH;
    public static volatile int windowHeight = FCLBridge.DEFAULT_HEIGHT;
    public static volatile int physicalWidth = windowWidth;
    public static volatile int physicalHeight = windowHeight;
    public static volatile float mouseX, mouseY, deltaX, deltaY;
    public static volatile boolean holdingAlt, holdingCapslock, holdingCtrl, holdingNumlock, holdingShift;

    public static void setFCLBridge(FCLBridge bridge) { fclBridge = bridge; }
    public static void setCleanroomActive(boolean active) { cleanroomActive = active; }
    public static boolean isCleanroomActive() { return cleanroomActive; }
    public static boolean isGrabbing() { return isGrabbing; }

    public static int getCurrentMods() {
        int mods = 0;
        if (holdingAlt) mods |= 4;
        if (holdingCapslock) mods |= 16;
        if (holdingCtrl) mods |= 2;
        if (holdingNumlock) mods |= 32;
        if (holdingShift) mods |= 1;
        return mods;
    }

    public static void sendCursorPos(float x, float y) {
        float dx = x - mouseX, dy = y - mouseY;
        mouseX = x; mouseY = y; deltaX = dx; deltaY = dy;
        nativeSendCursorPos(x, y);
    }

    public static void sendCursorDelta(float x, float y) {
        deltaX = x; deltaY = y; mouseX += x; mouseY += y;
        nativeSendCursorPos(mouseX, mouseY);
    }

    public static void sendGlfwKey(int glfwKey, int scancode, int mods, boolean down, char charToSend) {
        if (glfwKey <= 0) return;
        nativeSendKey(glfwKey, scancode, down ? 1 : 0, mods);
        if (down && charToSend != 0 && !Character.isISOControl(charToSend)) {
            nativeSendCharMods(charToSend, mods);
            nativeSendChar(charToSend);
        }
    }

    public static void sendGlfwChar(char c) {
        if (c == 0) return;
        nativeSendCharMods(c, getCurrentMods());
        nativeSendChar(c);
    }

    public static void sendGlfwMouseButton(int glfwButton, int mods, boolean down) {
        nativeSendMouseButton(glfwButton, down ? 1 : 0, mods);
    }

    public static void sendScroll(double x, double y) {
        nativeSendScroll(x, y);
    }

    public static void sendUpdateWindowSize(int width, int height) {
        windowWidth = width; windowHeight = height;
        physicalWidth = width; physicalHeight = height;
        nativeSendScreenSize(width, height);
    }

    public static void setModifiers(int glfwKey, boolean down) {
        if (glfwKey == 340) holdingShift = down;
        else if (glfwKey == 341) holdingCtrl = down;
        else if (glfwKey == 343) holdingAlt = down;
        else if (glfwKey == 280) holdingCapslock = down;
        else if (glfwKey == 282) holdingNumlock = down;
    }

    // Called from the game JVM through libpojavexec.
    public static void onGrabStateChanged(boolean grabbing) {
        isGrabbing = grabbing;
        deltaX = 0f; deltaY = 0f;
        if (fclBridge != null) {
            fclBridge.setCursorMode(grabbing ? FCLBridge.CursorDisabled : FCLBridge.CursorEnabled);
        }
    }

    // Called from the game JVM through libpojavexec.
    public static void onDirectInputEnable() {
        sGamepadDirectInput = true;
    }

    public static volatile boolean sGamepadDirectInput = false;
    public static final ByteBuffer sGamepadButtonBuffer;
    public static final java.nio.FloatBuffer sGamepadAxisBuffer;

    /** 由游戏 JVM 经 libpojavexec 通知 Dalvik 侧：Minecraft 26.x 请求初始化 SDL3 窗口层。 */
    public static boolean notifyLauncher(int type, int... action) {
        if (action == null || action.length == 0) return false;
        if (type == 0 && action[0] == 0) {
            if (!SdlBridge.markSdlInitialized()) return true;
            try {
                System.loadLibrary("SDL3");
                System.loadLibrary("SDL2");
                SdlBridge.setupJNI();
                SdlBridge.setSdlEnabled(true);
                SDLSurface surface = SDLActivity.getSDLSurface();
                if (surface != null) {
                    surface.surfaceChanged();
                    if (windowWidth > 0 && windowHeight > 0) surface.nativeResize(windowWidth, windowHeight);
                }
                return true;
            } catch (Throwable t) {
                SdlBridge.setSdlEnabled(false);
                SdlBridge.clearSdlInitialized();
                return false;
            }
        }
        return false;
    }

    /** 由 libpojavexec 注册的剪贴板入口。 */
    public static String accessAndroidClipboard(int action, String data) { return data; }

    @CriticalNative
    public static native void nativeSetUseInputStackQueue(boolean useInputStackQueue);

    @CriticalNative
    private static native boolean nativeSendChar(char codepoint);

    @CriticalNative
    private static native boolean nativeSendCharMods(char codepoint, int mods);

    @CriticalNative
    private static native void nativeSendKey(int key, int scancode, int action, int mods);

    @CriticalNative
    private static native void nativeSendCursorPos(float x, float y);

    @CriticalNative
    private static native void nativeSendMouseButton(int button, int action, int mods);

    @CriticalNative
    private static native void nativeResetInputState();

    @CriticalNative
    private static native void nativeSendScroll(double xoffset, double yoffset);

    @CriticalNative
    private static native void nativeSendScreenSize(int width, int height);

    public static native void nativeSetWindowAttrib(int attrib, int value);
    public static native void setupBridgeWindow(Object surface);
    public static native void nativeSetGrabbing(boolean grab);
    public static native int getFps();
    private static native ByteBuffer nativeCreateGamepadButtonBuffer();
    private static native ByteBuffer nativeCreateGamepadAxisBuffer();

    static {
        System.loadLibrary("pojavexec");
        sGamepadButtonBuffer = nativeCreateGamepadButtonBuffer();
        sGamepadAxisBuffer = nativeCreateGamepadAxisBuffer().order(ByteOrder.LITTLE_ENDIAN).asFloatBuffer();
    }
}
