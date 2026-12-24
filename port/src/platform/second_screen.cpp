// The Android side of the second display: the activity's Presentation hands over its surface and this gives the
// renderer the native window (Kazarov's secondary_screen.cpp presents to it). docs/ANDROID_THOR.md.
#ifdef __ANDROID__

#include <android/native_window_jni.h>
#include <jni.h>

#include <atomic>

#include "gfx/gfx.hpp"
#include "thor_panel.hpp"

namespace {
std::atomic<float> g_share{0.0f}; // how much of the top screen's width the lower spans; 0: the displays did not say
}

extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoActivity_nativeSecondShare(
    JNIEnv *, jclass, jfloat share) {
    g_share.store(share);
}

extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoActivity_nativeSecondSurface(
    JNIEnv *env, jclass, jobject surface) {
    // The renderer takes over the reference ANativeWindow_fromSurface makes; null says the surface is going.
    ANativeWindow *window = surface != nullptr ? ANativeWindow_fromSurface(env, surface) : nullptr;
    if (window != nullptr) {
        thor::SetPanelShape(ANativeWindow_getWidth(window), ANativeWindow_getHeight(window), g_share.load());
    }
    thor::SetPanelActive(window != nullptr);
    gfx::SetSecondaryWindow(window);
}

extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoActivity_nativeSecondTouch(
    JNIEnv *, jclass, jint action, jfloat x, jfloat y, jint width, jint height) {
    thor::PanelTouch(action, x, y, width, height);
}

#endif
