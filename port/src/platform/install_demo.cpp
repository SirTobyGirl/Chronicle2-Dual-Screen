#include "platform/install_demo.hpp"

#ifdef __ANDROID__

#include <SDL3/SDL.h>
#include <jni.h>

#include "sce/threads.hpp"

namespace install_demo {

bool Available() { return true; }

void Open() {
    // Java must not be called from a PS2 thread's stack (patches/kazarov-main-stack.patch).
    KzRunOnMainStack(
        [](void *) {
            auto *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
            auto *activity = static_cast<jobject>(SDL_GetAndroidActivity());
            if (env == nullptr || activity == nullptr) {
                return;
            }
            jclass type = env->GetObjectClass(activity);
            if (jmethodID open = env->GetMethodID(type, "installDemo", "()V")) {
                env->CallVoidMethod(activity, open);
            }
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
            env->DeleteLocalRef(type);
            env->DeleteLocalRef(activity);
        },
        nullptr);
}

} // namespace install_demo

#else

namespace install_demo {

bool Available() { return false; }

void Open() {}

} // namespace install_demo

#endif
