#include "platform/save_sync.hpp"

#include <utility>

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

void Clear() { Call("saveSyncClear", false); }

namespace {
State PlatformState() {
    const std::string state = Call("saveSyncState", true);
    if (state == "picking") {
        return State::Picking;
    }
    if (state == "syncing") {
        return State::Syncing;
    }
    if (state == "ready") {
        return State::Ready;
    }
    return state == "failed" ? State::Failed : State::Off;
}

std::string PlatformFolder() { return Call("saveSyncFolder", true); }

void PlatformPick() { Call("saveSyncPick", false); }

void PlatformNow() { Call("saveSyncNow", false); }
} // namespace

} // namespace save_sync

#else

namespace save_sync {

std::string Status() { return "Off"; }

void Clear() {}

namespace {
State PlatformState() { return State::Unavailable; }

std::string PlatformFolder() { return {}; }

void PlatformPick() {}

void PlatformNow() {}
} // namespace

} // namespace save_sync

#endif

namespace save_sync {
namespace {
Backend g_backend;
} // namespace

void SetBackend(Backend backend) { g_backend = std::move(backend); }

State GetState() { return g_backend.state ? g_backend.state() : PlatformState(); }

std::string Folder() { return g_backend.folder ? g_backend.folder() : PlatformFolder(); }

void Pick() { g_backend.pick ? g_backend.pick() : PlatformPick(); }

void Now() { g_backend.now ? g_backend.now() : PlatformNow(); }

} // namespace save_sync
