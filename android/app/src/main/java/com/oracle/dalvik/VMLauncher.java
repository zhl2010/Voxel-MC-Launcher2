package com.oracle.dalvik;

public final class VMLauncher {
    static {
        System.loadLibrary("pojavexec");
    }

    private VMLauncher() {}

    /** 由 libpojavexec.so 在 Android 进程内拉起 OpenJDK。 */
    public static native int launchJVM(String[] args);
}
