// The APK updater (ChronicleTwoUpdater.java) asks this before installing: an install restarts the app, so it only
// goes ahead while the game is still on the title screen and nothing can be lost. docs/ANDROID_THOR.md.
#ifdef __ANDROID__

#include <jni.h>

#include "mainloop.hpp"

extern "C" JNIEXPORT jboolean JNICALL
Java_org_themoonpeople_chronicletwo_ChronicleTwoUpdater_nativeAtTitle(JNIEnv *, jclass) {
    // A plain read of the loop number: the updater polls it from its own thread and only needs a rough answer.
    return GetNowLoopNo() == LOOP_TITLE ? JNI_TRUE : JNI_FALSE;
}

#endif
