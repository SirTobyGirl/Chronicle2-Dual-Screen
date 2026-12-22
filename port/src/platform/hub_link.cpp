#include "platform/hub_link.hpp"

#ifdef __ANDROID__

#include <SDL3/SDL.h>
#include <jni.h>

#include <mutex>
#include <utility>

namespace {

constexpr std::size_t kMostWaiting = 256; // while no town runs nobody reads: the oldest go

std::mutex                        g_lock;
std::vector<std::vector<uint8_t>> g_waiting;
bool                              g_lost = false;
jclass                            g_class = nullptr; // a global reference, for the life of the process

JNIEnv *Env() { return static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv()); }

jbyteArray Bytes(JNIEnv *env, std::span<const uint8_t> data) {
    jbyteArray array = env->NewByteArray(static_cast<jsize>(data.size()));
    if (array != nullptr) {
        env->SetByteArrayRegion(array, 0, static_cast<jsize>(data.size()), reinterpret_cast<const jbyte *>(data.data()));
    }
    return array;
}

// The app's own classes are found from the activity's loader: a native thread's own does not know them.
bool FindClass(JNIEnv *env) {
    if (g_class != nullptr) {
        return true;
    }
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (activity == nullptr) {
        return false;
    }
    jclass    type = env->GetObjectClass(activity);
    jmethodID get = env->GetMethodID(type, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject   loader = env->CallObjectMethod(activity, get);
    jclass    loader_type = env->GetObjectClass(loader);
    jmethodID load = env->GetMethodID(loader_type, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring   name = env->NewStringUTF("org.themoonpeople.chronicletwo.ChronicleTwoHub");
    auto      found = static_cast<jclass>(env->CallObjectMethod(loader, load, name));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        found = nullptr;
    }
    if (found != nullptr) {
        g_class = static_cast<jclass>(env->NewGlobalRef(found));
        env->DeleteLocalRef(found);
    }
    for (jobject local : {static_cast<jobject>(name), static_cast<jobject>(loader_type), loader, static_cast<jobject>(type), activity}) {
        env->DeleteLocalRef(local);
    }
    return g_class != nullptr;
}

} // namespace

extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoHub_nativeMessage(JNIEnv *env, jclass, jbyteArray data) {
    std::vector<uint8_t> message(static_cast<std::size_t>(env->GetArrayLength(data)));
    env->GetByteArrayRegion(data, 0, static_cast<jsize>(message.size()), reinterpret_cast<jbyte *>(message.data()));
    const std::lock_guard guard(g_lock);
    if (g_waiting.size() >= kMostWaiting) {
        g_waiting.erase(g_waiting.begin());
    }
    g_waiting.push_back(std::move(message));
}

extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoHub_nativeLost(JNIEnv *, jclass) {
    const std::lock_guard guard(g_lock);
    g_waiting.clear();
    g_lost = true;
}

namespace hub_link {

void Start(const std::string &address, std::span<const uint8_t> hello) {
    JNIEnv *env = Env();
    if (env == nullptr || !FindClass(env)) {
        return;
    }
    jmethodID  start = env->GetStaticMethodID(g_class, "start", "(Ljava/lang/String;[B)V");
    jstring    text = env->NewStringUTF(address.c_str());
    jbyteArray bytes = Bytes(env, hello);
    if (start != nullptr && bytes != nullptr) {
        env->CallStaticVoidMethod(g_class, start, text, bytes);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(text);
    env->DeleteLocalRef(bytes);
}

void Send(std::span<const uint8_t> message) {
    JNIEnv *env = Env();
    if (env == nullptr || g_class == nullptr) {
        return;
    }
    static jmethodID send = env->GetStaticMethodID(g_class, "send", "([B)V");
    jbyteArray       bytes = Bytes(env, message);
    if (send != nullptr && bytes != nullptr) {
        env->CallStaticVoidMethod(g_class, send, bytes);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(bytes);
}

std::vector<std::vector<uint8_t>> Receive(bool &lost) {
    const std::lock_guard guard(g_lock);
    lost = std::exchange(g_lost, false);
    return std::exchange(g_waiting, {});
}

} // namespace hub_link

#else

namespace hub_link {

void Start(const std::string &, std::span<const uint8_t>) {}

void Send(std::span<const uint8_t>) {}

std::vector<std::vector<uint8_t>> Receive(bool &lost) {
    lost = false;
    return {};
}

} // namespace hub_link

#endif
