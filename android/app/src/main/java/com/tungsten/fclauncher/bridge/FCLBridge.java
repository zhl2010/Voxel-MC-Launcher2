package com.tungsten.fclauncher.bridge;

import android.os.Handler;
import android.os.Looper;
import android.view.Surface;
import android.graphics.SurfaceTexture;

/**
 * 精简后的 FCL Bridge：保留 libfcl.so / libpojavexec.so 需要的 JNI 契约与日志、退出回调，
 * 去掉 FCL 的界面、控制器与文件对话框依赖。来源：FoldCraftLauncher 1.3.5.6（GPLv3）。
 */
public class FCLBridge {
    public static final int DEFAULT_WIDTH = 1280;
    public static final int DEFAULT_HEIGHT = 720;
    public static boolean FORCE_RESOLUTION = false;
    public static float FORCE_RESOLUTION_SCALE = -1;
    public static int FORCE_RESOLUTION_WIDTH = 1920;
    public static int FORCE_RESOLUTION_HEIGHT = 1080;
    public static int FORCE_RESOLUTION_START_SIZE = -1;

    public static final int CursorEnabled = 1;
    public static final int CursorDisabled = 0;

    private FCLBridgeCallback callback;
    private double scaleFactor = 1.0;
    private String gameDir;
    private String logPath;
    private String renderer;
    private String java;
    private Surface surface;
    private boolean surfaceDestroyed;
    private Handler handler;
    private Thread thread;
    private SurfaceTexture surfaceTexture;
    private String modSummary;
    private boolean hasTouchController = false;
    private volatile boolean cleanroomActive = false;

    static {
        System.loadLibrary("fcl");
        System.loadLibrary("pojavexec_awt");
    }

    public FCLBridge() {}

    public static native void nativeClipboardReceived(String data, String mimeTypeSub);
    public native int[] renderAWTScreenFrame();
    public native void nativeSendData(int type, int i1, int i2, int i3, int i4);
    public native void nativeMoveWindow(int x, int y);
    public native int redirectStdio(String path);
    public native int chdir(String path);
    public native void setenv(String key, String value);
    public native long dlopen(String path);
    public native void setLdLibraryPath(String path);
    public native void setupExitTrap(FCLBridge bridge);
    public static native void initializeHooks();
    public static native long getJavaVMPointer();
    public static native String jObjectToString(Object object);
    public static native int executeBinary(String[] cmdArgs);
    public static native void setupBridgeSurfaceAWT(long surface);

    public void setThread(Thread thread) { this.thread = thread; }
    public Thread getThread() { return thread; }
    public SurfaceTexture getSurfaceTexture() { return surfaceTexture; }
    public void setSurfaceTexture(SurfaceTexture surfaceTexture) { this.surfaceTexture = surfaceTexture; }
    public FCLBridgeCallback getCallback() { return callback; }

    public void execute(Surface surface, FCLBridgeCallback callback) {
        this.handler = new Handler(Looper.getMainLooper());
        this.callback = callback;
        this.surface = surface;
        org.lwjgl.glfw.CallbackBridge.setFCLBridge(this);
        org.lwjgl.glfw.CallbackBridge.setCleanroomActive(cleanroomActive);
        receiveLog("==================== Before Start ====================\n");
        int errorCode = redirectStdio(getLogPath());
        if (errorCode != 0) receiveLog("Can't exec redirectStdio! Error code: " + errorCode + "\n");
        if (surface != null) {
            org.lwjgl.glfw.CallbackBridge.setupBridgeWindow(surface);
        }
        if (thread != null) thread.start();
    }

    public void setCleanroomActive(boolean active) { cleanroomActive = active; }
    public void setCursorMode(int mode) {
        if (callback != null) callback.onCursorModeChange(mode);
    }
    public void onExit(int code) {
        if (callback != null) {
            callback.onLog("\nOpenJDK exited with code : " + code + "\n");
            callback.onExit(code);
        }
    }
    public void receiveLog(String log) {
        if (callback != null) callback.onLog(log);
    }

    public static void openLink(String link) {
        // 游戏内打开链接不在此阶段处理；保留 JNI 所需签名。
    }
    public static void querySystemClipboard() {
        nativeClipboardReceived(null, null);
    }
    public static void putClipboardData(String data, String mimeType) {}
    public void setPrimaryClipString(String string) {}
    public String getPrimaryClipString() { return null; }

    public void setScaleFactor(double value) { scaleFactor = value; }
    public double getScaleFactor() { return scaleFactor; }
    public void setGameDir(String value) { gameDir = value; }
    public String getGameDir() { return gameDir; }
    public void setRenderer(String value) { renderer = value; }
    public String getRenderer() { return renderer; }
    public void setJava(String value) { java = value; }
    public String getJava() { return java; }
    public void setLogPath(String value) { logPath = value; }
    public String getLogPath() { return logPath; }
    public void setSurfaceDestroyed(boolean value) { surfaceDestroyed = value; }
    public boolean isSurfaceDestroyed() { return surfaceDestroyed; }
    public void setModSummary(String value) { modSummary = value; }
    public String getModSummary() { return modSummary; }
    public void setHasTouchController(boolean value) { hasTouchController = value; }
    public boolean hasTouchController() { return hasTouchController; }
    public static int getFps() { return org.lwjgl.glfw.CallbackBridge.getFps(); }
}
