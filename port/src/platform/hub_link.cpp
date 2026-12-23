#include "platform/hub_link.hpp"

#ifdef __ANDROID__

#include <SDL3/SDL.h>
#include <jni.h>

#include <algorithm>
#include <mutex>
#include <utility>

namespace {

constexpr std::size_t kMostWaiting = 256; // while a menu is open nobody reads
constexpr uint8_t     kState = 4;         // where everyone is: the next one says it again, so the oldest of these go first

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

void Call(const char *method) {
    JNIEnv *env = Env();
    if (env == nullptr || g_class == nullptr) {
        return;
    }
    if (jmethodID id = env->GetStaticMethodID(g_class, method, "()V")) {
        env->CallStaticVoidMethod(g_class, id);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
}

} // namespace

extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoHub_nativeMessage(JNIEnv *env, jclass, jbyteArray data) {
    std::vector<uint8_t> message(static_cast<std::size_t>(env->GetArrayLength(data)));
    env->GetByteArrayRegion(data, 0, static_cast<jsize>(message.size()), reinterpret_cast<jbyte *>(message.data()));
    const std::lock_guard guard(g_lock);
    if (g_waiting.size() >= kMostWaiting) {
        const auto state = std::ranges::find_if(g_waiting, [](const auto &old) { return !old.empty() && old[0] == kState; });
        g_waiting.erase(state != g_waiting.end() ? state : g_waiting.begin());
    }
    g_waiting.push_back(std::move(message));
}

extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoHub_nativeLost(JNIEnv *, jclass) {
    const std::lock_guard guard(g_lock);
    g_waiting.clear();
    g_lost = true;
}

namespace hub_link {

std::string Address() {
    JNIEnv *env = Env();
    if (env == nullptr || !FindClass(env)) {
        return {};
    }
    std::string address;
    jmethodID   get = env->GetStaticMethodID(g_class, "address", "()Ljava/lang/String;");
    auto        text = get != nullptr ? static_cast<jstring>(env->CallStaticObjectMethod(g_class, get)) : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return {};
    }
    if (text != nullptr) {
        if (const char *chars = env->GetStringUTFChars(text, nullptr)) {
            address = chars;
            env->ReleaseStringUTFChars(text, chars);
        }
        env->DeleteLocalRef(text);
    }
    return address;
}

void Stop() {
    Call("stop"); // nothing is delivered after it
    const std::lock_guard guard(g_lock);
    g_waiting.clear();
    g_lost = false;
}

void Beat() { Call("beat"); }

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

#elif !defined(_WIN32) && !defined(__linux__) // those have hub_link_desktop.cpp

namespace hub_link {

std::string Address() { return {}; }

void Start(const std::string &, std::span<const uint8_t>) {}

void Stop() {}

void Beat() {}

void Send(std::span<const uint8_t>) {}

std::vector<std::vector<uint8_t>> Receive(bool &lost) {
    lost = false;
    return {};
}

} // namespace hub_link

#endif
