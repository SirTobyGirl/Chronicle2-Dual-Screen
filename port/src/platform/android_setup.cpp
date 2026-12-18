// The Android first-run import (ChronicleTwoSetupActivity.java): the player picks their Dark Chronicle disc image on
// the Thor and it is converted there, as the iOS launcher does (ios/bridge.cpp). Runs before the game's main, so it
// logs to logcat rather than the game's logger. docs/ANDROID_THOR.md.
#ifdef __ANDROID__

#include "kazarov_bridge/rust/lib.h"

#include <android/log.h>
#include <jni.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <filesystem>
#include <format>
#include <future>
#include <mutex>
#include <string>
#include <thread>

#include "platform/firstrun.hpp"

namespace {

std::mutex               g_lock;
std::future<std::string> g_worker;
std::string              g_failure;

std::string Utf8(JNIEnv *env, jstring text) {
    const char *chars = env->GetStringUTFChars(text, nullptr);
    std::string result = chars != nullptr ? chars : "";
    if (chars != nullptr) {
        env->ReleaseStringUTFChars(text, chars);
    }
    return result;
}

} // namespace

extern "C" JNIEXPORT jboolean JNICALL
Java_org_themoonpeople_chronicletwo_ChronicleTwoSetupActivity_nativeDataMissing(JNIEnv *env, jclass, jstring root) {
    return FirstRunDataMissing(std::filesystem::path(Utf8(env, root))) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoSetupActivity_nativeExtractBegin(
    JNIEnv *env, jclass, jstring image, jstring root) {
    std::scoped_lock lock(g_lock);
    if (g_worker.valid() && g_worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    g_failure.clear();
    // Two workers, as on iOS: the source is read a piece at a time and waiting bytes spill to a file
    // (patches/kazarov-android-extract.patch), so memory stays well inside what Android lets a game keep.
    const unsigned jobs = std::clamp(std::thread::hardware_concurrency(), 1u, 2u);
    g_worker = std::async(std::launch::async, [image = Utf8(env, image), root = Utf8(env, root), jobs] {
        __android_log_print(ANDROID_LOG_INFO, "ChronicleTwo", "setup: extracting %s into %s with %u jobs",
                            image.c_str(), root.c_str(), jobs);
        try {
            // The game runs the scripts' Luau modules, so the compiled scripts are not published.
            kazarov::extract_tracked_with_script_policy(image, root, jobs, kazarov::ScriptPublicationPolicy::LuauOnly);
            return FirstRunDataMissing(root) ? std::string("The extraction finished without current game data.")
                                             : std::string{};
        } catch (const std::exception &error) {
            return std::string(error.what());
        }
    });
}

// "running\t<fraction>\t<stage>", "done", or "failed\t<message>".
extern "C" JNIEXPORT jstring JNICALL
Java_org_themoonpeople_chronicletwo_ChronicleTwoSetupActivity_nativeExtractPoll(JNIEnv *env, jclass) {
    std::scoped_lock lock(g_lock);
    std::string      answer;
    if (g_worker.valid()) {
        if (g_worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            const auto status = kazarov::extract_status();
            answer = std::format("running\t{}\t{}", std::clamp(status.fraction, 0.0f, 1.0f), std::string(status.stage));
            return env->NewStringUTF(answer.c_str());
        }
        g_failure = g_worker.get();
        if (!g_failure.empty()) {
            __android_log_print(ANDROID_LOG_ERROR, "ChronicleTwo", "setup: %s", g_failure.c_str());
        }
        answer = g_failure.empty() ? "done" : "failed\t" + g_failure;
        g_failure = answer;
        return env->NewStringUTF(answer.c_str());
    }
    return env->NewStringUTF(g_failure.empty() ? "idle" : g_failure.c_str());
}

#endif
