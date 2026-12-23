// The Android first-run import (ChronicleTwoSetupActivity.java): the player picks their Dark Chronicle disc image on
// the Thor and it is converted there, as the iOS launcher does (ios/bridge.cpp). Runs before the game's main, so it
// logs to logcat rather than the game's logger. docs/ANDROID_THOR.md.
#ifdef __ANDROID__

#include "kazarov_bridge/rust/lib.h"

#include <android/log.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <mutex>
#include <string>
#include <string_view>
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

// A line of /proc/meminfo, in bytes.
static long long MemoryInfo(std::string_view name) {
    std::ifstream in("/proc/meminfo");
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with(name) && line.size() > name.size() && line[name.size()] == ':') {
            return std::atoll(line.c_str() + name.size() + 1) * 1024;
        }
    }
    return 0;
}

// The picked image's pages stay in the page cache whatever this app asks: the file is another user's, behind Android's storage service.
// Below this much free memory the copy takes its time, so that the kernel can clear old cache behind it instead of stalling every app
// (which is when the low-memory killer acts).
constexpr long long kLowMemory = 600LL << 20;

// Rests for longer than the last piece of work took. When memory is short that work is mostly the kernel clearing some for it, so the
// shorter memory is the gentler this goes, and the stall Android measures stays a small part of the time.
static void Rest(std::chrono::steady_clock::time_point since) {
    using namespace std::chrono_literals;
    std::this_thread::sleep_for(std::clamp<std::chrono::steady_clock::duration>((std::chrono::steady_clock::now() - since) * 2, 4ms, 200ms));
}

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
    bool              low = false;
    std::string       failure;
    while (true) {
        const auto    start = std::chrono::steady_clock::now();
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
            low = MemoryInfo("MemFree") < kLowMemory;
        }
        if (low) {
            Rest(start);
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

// While the extractor runs, gives back the memory its big files fill: the disc image, which it maps whole, the archive it writes and
// the bytes it spills. Reading 4.7 GB at the speed of the Thor's storage kept free memory near zero, and Android's low-memory killer
// judges by free memory (with pressure), so it ended the import although most of that memory was clean, reclaimable cache.
std::atomic<bool> g_janitor_stop{false};
std::thread       g_janitor;

constexpr std::uint64_t kBigFile = 64ULL << 20;

// The mapped files: the page cache cannot let go of a page while it is mapped, so posix_fadvise alone leaves them. MADV_PAGEOUT does both,
// and is harmless should the range have become something else since maps was read (MADV_DONTNEED would wipe it). Returns the mappings in use.
int ReleaseMappings() {
    std::ifstream maps("/proc/self/maps");
    int           count = 0;
    for (std::string line; std::getline(maps, line); count++) {
        unsigned long long from = 0, to = 0;
        if (std::sscanf(line.c_str(), "%llx-%llx", &from, &to) == 2 && to - from >= kBigFile && line.find(" /") != std::string::npos) {
            ::madvise(reinterpret_cast<void *>(from), to - from, MADV_PAGEOUT);
        }
    }
    return count;
}

// The open files, by what is open now: the archive has a temporary name until it is done, and the spill file none at all.
void ReleaseFiles() {
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator("/proc/self/fd", error)) {
        struct stat about {};

        if (::stat(entry.path().c_str(), &about) != 0 || !S_ISREG(about.st_mode) || static_cast<std::uint64_t>(about.st_size) < kBigFile) {
            continue;
        }
        const int fd = ::open(entry.path().c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        ::fdatasync(fd); // only written pages can go
        ::posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
        ::close(fd);
    }
}

void JanitorStart() {
    if (g_janitor.joinable()) {
        g_janitor_stop = true;
        g_janitor.join();
    }
    g_janitor_stop = false;
    g_janitor = std::thread([] {
        for (int tick = 0; !g_janitor_stop; tick++) {
            const int mappings = ReleaseMappings();
            if (tick % 5 == 0) {
                ReleaseFiles();
            }
            if (tick % 100 == 0) {
                __android_log_print(ANDROID_LOG_INFO, "ChronicleTwo", "setup: %d mappings", mappings); // Linux allows a process 65530 (vm.max_map_count)
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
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
    JanitorStart();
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

// "running\t<fraction>\t<stage>\t<files made>\t<the newest's name>", "done", or "failed\t<message>".
extern "C" JNIEXPORT jstring JNICALL
Java_org_themoonpeople_chronicletwo_ChronicleTwoSetupActivity_nativeExtractPoll(JNIEnv *env, jclass) {
    std::scoped_lock lock(g_lock);
    std::string      answer;
    if (g_worker.valid()) {
        if (g_worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            const auto status = kazarov::extract_status();
            answer = std::format("running\t{}\t{}\t{}", std::clamp(status.fraction, 0.0f, 1.0f), std::string(status.stage),
                                 std::string(kazarov::extract_newest()));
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
