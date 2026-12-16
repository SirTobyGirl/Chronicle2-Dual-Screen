#include "platform/save_sync.hpp"

#ifdef __ANDROID__

#include <SDL3/SDL.h>
#include <jni.h>

namespace save_sync {
namespace {

// Calls a method of the activity that takes nothing; a returned string is copied.
std::string Call(const char *method, bool returns_string) {
    auto       *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
    jobject     activity = static_cast<jobject>(SDL_GetAndroidActivity());
    std::string result;
    if (env == nullptr || activity == nullptr) {
        return result;
    }
    jclass    type = env->GetObjectClass(activity);
    jmethodID id = env->GetMethodID(type, method, returns_string ? "()Ljava/lang/String;" : "()V");
    if (id != nullptr) {
        if (returns_string) {
            auto text = static_cast<jstring>(env->CallObjectMethod(activity, id));
            if (text != nullptr) {
                const char *chars = env->GetStringUTFChars(text, nullptr);
                result = chars;
                env->ReleaseStringUTFChars(text, chars);
                env->DeleteLocalRef(text);
            }
        } else {
            env->CallVoidMethod(activity, id);
        }
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(type);
    env->DeleteLocalRef(activity);
    return result;
}

} // namespace

std::string Status() { return Call("saveSyncStatus", true); }

void Pick() { Call("saveSyncPick", false); }

void Clear() { Call("saveSyncClear", false); }

void Now() { Call("saveSyncNow", false); }

} // namespace save_sync

#else

namespace save_sync {

std::string Status() { return "Off"; }

void Pick() {}

void Clear() {}

void Now() {}

} // namespace save_sync

#endif
