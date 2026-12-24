#include "platform/file_pick.hpp"

#include <SDL3/SDL.h>

#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "log/log.hpp"
#include "sce/threads.hpp"

namespace file_pick {
namespace {
Backend g_backend;

// The system answers on a thread of its own.
std::mutex             g_mutex;
State                  g_state = State::Idle;
std::vector<std::byte> g_bytes;
std::size_t            g_most = 0;

void Answer(State state, std::vector<std::byte> bytes = {}) {
    const std::scoped_lock lock(g_mutex);
    g_state = state;
    g_bytes = std::move(bytes);
}

// On Android the name is a content:// address, which SDL opens like a path.
void Read(const std::string &name, std::size_t most) {
    SDL_IOStream *stream = SDL_IOFromFile(name.c_str(), "rb");
    if (stream == nullptr) {
        CT_LOG_WARN(Save, "file picker: the file cannot be opened: {}", SDL_GetError());
        Answer(State::Failed);
        return;
    }
    // Its size is not asked for: a cloud's file may not know it before it has been read.
    std::vector<std::byte> bytes;
    std::vector<std::byte> part(std::size_t{256} * 1024);
    while (bytes.size() <= most) {
        const std::size_t read = SDL_ReadIO(stream, part.data(), part.size());
        if (read == 0) {
            break;
        }
        bytes.insert(bytes.end(), part.begin(), part.begin() + static_cast<std::ptrdiff_t>(read));
    }
    const bool whole = SDL_GetIOStatus(stream) == SDL_IO_STATUS_EOF && bytes.size() <= most;
    SDL_CloseIO(stream);
    CT_LOG_INFO(Save, "file picker: read {} bytes{}", bytes.size(), whole ? "" : ", not all of it");
    whole ? Answer(State::Chosen, std::move(bytes)) : Answer(State::Failed);
}

void Chosen(void * /*unused*/, const char *const *files, int /*filter*/) {
    if (files == nullptr) {
        CT_LOG_WARN(Save, "file picker: {}", SDL_GetError());
        Answer(State::Failed);
        return;
    }
    if (files[0] == nullptr) {
        Answer(State::Idle);
        return;
    }
    std::size_t most = 0;
    {
        const std::scoped_lock lock(g_mutex);
        most = g_most;
    }
    // A file in a cloud is fetched as it is read, and this may be the thread that keeps the app alive.
    std::thread(Read, std::string(files[0]), most).detach();
}
} // namespace

void SetBackend(Backend backend) { g_backend = std::move(backend); }

State GetState() {
    if (g_backend.state) {
        return g_backend.state();
    }
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver == nullptr || SDL_strcmp(driver, "offscreen") == 0 || SDL_strcmp(driver, "dummy") == 0) {
        return State::Unavailable;
    }
    const std::scoped_lock lock(g_mutex);
    return g_state;
}

void Pick(std::size_t most) {
    if (g_backend.pick) {
        g_backend.pick(most);
        return;
    }
    {
        const std::scoped_lock lock(g_mutex);
        if (g_state == State::Picking) {
            return;
        }
        g_state = State::Picking;
        g_bytes.clear();
        g_most = most;
    }
    // Android's is Java, which must not be called from a PS2 thread's stack (patches/kazarov-main-stack.patch).
    KzRunOnMainStack(
        [](void *) {
            int          count = 0;
            SDL_Window **windows = SDL_GetWindows(&count);
            SDL_Window  *window = count > 0 ? windows[0] : nullptr;
            SDL_free(static_cast<void *>(windows));
            SDL_ShowOpenFileDialog(Chosen, nullptr, window, nullptr, 0, nullptr, false);
        },
        nullptr);
}

std::vector<std::byte> Take() {
    if (g_backend.take) {
        return g_backend.take();
    }
    const std::scoped_lock lock(g_mutex);
    g_state = State::Idle;
    return std::exchange(g_bytes, {});
}

} // namespace file_pick
