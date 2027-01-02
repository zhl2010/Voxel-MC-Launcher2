#include <jni.h>

#include <string>

namespace {
std::string g_version = "2.6.1-android-arm64";
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_voxel_launcher_bridge_NativeBridge_nativeVersion(JNIEnv* env, jobject) {
    return env->NewStringUTF(g_version.c_str());
}

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM*, void*) {
    return JNI_VERSION_1_6;
}
