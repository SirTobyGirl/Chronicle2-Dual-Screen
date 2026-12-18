// The Android first-run import (ChronicleTwoSetupActivity.java): the player picks their Dark Chronicle disc image on
// the Thor and it is converted there, as the iOS launcher does (ios/bridge.cpp). Runs before the game's main, so it
// logs to logcat rather than the game's logger. docs/ANDROID_THOR.md.
#ifdef __ANDROID__

#include "kazarov_bridge/rust/lib.h"

#include <android/log.h>
#include <fcntl.h>
#include <jni.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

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

std::atomic<long long> g_copied{0};

// Copies the picked image (an fd from the document provider) into the app folder. Every 64 MB the written part
// goes to storage and both files leave the page cache: left there, 4.7 GB of it pushed the Thor into critical
// memory pressure and the low-memory killer ended this app with the rest. Returns "" or the failure.
extern "C" JNIEXPORT jstring JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoSetupActivity_nativeCopyImage(
    JNIEnv *env, jclass, jint source, jstring target) {
    g_copied = 0;
    const std::string path = Utf8(env, target);
    const int         out = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0660);
    if (out < 0) {
        return env->NewStringUTF(std::format("cannot write {}: {}", path, std::strerror(errno)).c_str());
    }
    std::vector<char> buffer(1 << 20);
    long long         done = 0;
    long long         flushed = 0;
    std::string       failure;
    while (true) {
        const ssize_t count = ::read(source, buffer.data(), buffer.size());
        if (count == 0) {
            break;
        }
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            failure = std::format("reading the disc image: {}", std::strerror(errno));
            break;
        }
        for (ssize_t written = 0; written < count;) {
            const ssize_t step = ::write(out, buffer.data() + written, count - written);
            if (step < 0 && errno == EINTR) {
                continue;
            }
            if (step <= 0) {
                failure = std::format("writing the copy: {}", std::strerror(errno));
                break;
            }
            written += step;
        }
        if (!failure.empty()) {
            break;
        }
        done += count;
        g_copied = done;
        if (done - flushed >= (64LL << 20)) {
            ::fdatasync(out);
            ::posix_fadvise(out, flushed, done - flushed, POSIX_FADV_DONTNEED);
            ::posix_fadvise(source, 0, 0, POSIX_FADV_DONTNEED);
            flushed = done;
        }
    }
    ::fdatasync(out);
    ::posix_fadvise(out, 0, 0, POSIX_FADV_DONTNEED);
    ::close(out);
    return env->NewStringUTF(failure.c_str());
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_themoonpeople_chronicletwo_ChronicleTwoSetupActivity_nativeCopied(JNIEnv *, jclass) {
    return g_copied.load();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_themoonpeople_chronicletwo_ChronicleTwoSetupActivity_nativeDataMissing(JNIEnv *env, jclass, jstring root) {
    return FirstRunDataMissing(std::filesystem::path(Utf8(env, root))) ? JNI_TRUE : JNI_FALSE;
}

// While the extractor runs, drops the disc image's and the output archive's pages from the page cache every half
// second. Reading 4.7 GB through it kept free memory near zero, and Android's low-memory killer judges by free memory
// (with pressure), so it ended the import although most of that memory was clean, reclaimable cache.
std::atomic<bool> g_janitor_stop{false};
std::thread       g_janitor;

void DropCache(const std::filesystem::path &path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return;
    }
    ::fdatasync(fd);
    ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
    ::close(fd);
}

void JanitorStart(const std::string &image, const std::string &root) {
    if (g_janitor.joinable()) {
        g_janitor_stop = true;
        g_janitor.join();
    }
    g_janitor_stop = false;
    g_janitor = std::thread([image, archive = std::filesystem::path(root).parent_path() / "data.zip"] {
        for (int tick = 0; !g_janitor_stop; tick++) {
            DropCache(image);
            DropCache(archive);
            if (tick % 2 == 0) {
                // Mappings in use: Linux allows a process 65530 (vm.max_map_count).
                std::ifstream maps("/proc/self/maps");
                int           count = 0;
                for (std::string line; std::getline(maps, line);) {
                    count++;
                }
                __android_log_print(ANDROID_LOG_INFO, "ChronicleTwo", "setup: %d mappings", count);
                static bool dumped = false;
                if (count > 30000 && !dumped) {
                    // Diagnosis: what the mappings are, beside the image (files/maps-dump.txt).
                    dumped = true;
                    std::ifstream again("/proc/self/maps");
                    std::ofstream dump(std::filesystem::path(image).parent_path() / "maps-dump.txt");
                    dump << again.rdbuf();
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    });
}

extern "C" JNIEXPORT void JNICALL Java_org_themoonpeople_chronicletwo_ChronicleTwoSetupActivity_nativeExtractBegin(
    JNIEnv *env, jclass, jstring image, jstring root, jint requested_jobs) {
    std::scoped_lock lock(g_lock);
    if (g_worker.valid() && g_worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    g_failure.clear();
    // One worker: two grew to ~4 GB within seconds and the low-memory killer ended the import (docs/ANDROID_THOR.md).
    // The source is read a piece at a time and waiting bytes spill to a file (patches/kazarov-android-extract.patch).
    const unsigned jobs = requested_jobs > 0 ? static_cast<unsigned>(requested_jobs) : 1u;
    JanitorStart(Utf8(env, image), Utf8(env, root));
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
        g_janitor_stop = true;
        if (g_janitor.joinable()) {
            g_janitor.join();
        }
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
