// The APK updater (ChronicleTwoUpdater.java) asks this before installing: an install closes the app, so it only goes
// ahead while no game has been started this run (language select, title, load screen) and nothing can be lost.
// docs/ANDROID_THOR.md.
#ifdef __ANDROID__

#include <jni.h>

#include <atomic>

#include "mainloop.hpp"

extern "C" JNIEXPORT jboolean JNICALL
Java_org_themoonpeople_chronicletwo_ChronicleTwoUpdater_nativeBeforePlay(JNIEnv *, jclass) {
    // Polled from the updater's thread every couple of seconds; once a town or dungeon has run it stays false.
    static std::atomic<bool> played{false};
    const int                loop = GetNowLoopNo();
    if (loop == LOOP_EDIT || loop == LOOP_DUNGEON) {
        played = true;
    }
    return played ? JNI_FALSE : JNI_TRUE;
}

#endif
