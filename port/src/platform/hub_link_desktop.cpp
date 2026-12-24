#include "platform/hub_link.hpp"

#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string_view>
#include <thread>
#include <utility>

#include "log/log.hpp"

#ifdef _WIN32
// clang-format off
#include <windows.h>
#include <winhttp.h>
// clang-format on
#else
#include <dlfcn.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#endif

// The desktop's side of ChronicleTwoHub.java: a WebSocket over TLS on threads of its own, so a slow network never holds the
// game. Windows brings one of its own (WinHTTP). On Linux it is written out here over the system's OpenSSL, found when it is
// first wanted: without it the game runs as ever, alone.

#ifndef CT_HUB_URL
#define CT_HUB_URL ""
#endif

namespace {

using Clock = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;
using namespace std::chrono_literals;

constexpr std::size_t kMostWaiting = 256; // while a menu is open nobody reads
constexpr std::size_t kMostUnsent = 64;
constexpr std::size_t kLargest = 4096; // the hub's messages are far smaller
constexpr uint8_t     kState = 4;      // where everyone is: the next one says it again, so the oldest of these go first
constexpr auto        kIdle = 30s;     // without Beat
constexpr auto        kPing = 10s;     // the hub lets go of the silent
constexpr auto        kSilent = 60s;   // an answer to a ping is due long before

struct Url {
    bool        secure = true;
    std::string host;
    int         port = 443;
    std::string path;
};

// wss://host[:port]/path, or ws:// for this computer only.
std::optional<Url> Parse(std::string_view text) {
    Url url;
    if (text.starts_with("wss://")) {
        text.remove_prefix(6);
    } else if (text.starts_with("ws://127.0.0.1")) {
        text.remove_prefix(5);
        url.secure = false;
        url.port = 80;
    } else {
        return std::nullopt;
    }
    const std::size_t slash = text.find('/');
    url.path = slash == std::string_view::npos ? "/" : text.substr(slash);
    std::string_view  host = text.substr(0, slash);
    const std::size_t colon = host.find(':');
    if (colon != std::string_view::npos) {
        const std::string_view port = host.substr(colon + 1);
        const auto [end, error] = std::from_chars(port.data(), port.data() + port.size(), url.port);
        if (error != std::errc{} || end != port.data() + port.size() || url.port <= 0 || url.port > 65535) {
            return std::nullopt;
        }
        host = host.substr(0, colon);
    }
    url.host = host;
    const auto plain = [](char c) { return c > ' ' && c < 0x7F; };
    if (url.host.empty() || (!url.secure && url.host != "127.0.0.1") || !std::ranges::all_of(url.host, plain) || !std::ranges::all_of(url.path, plain)) {
        return std::nullopt;
    }
    return url;
}

// One Start's: its threads keep it, so that Stop need not wait for them.
struct Session {
    std::mutex              lock;
    std::condition_variable wake;
    std::deque<Bytes>       out;
    std::vector<Bytes>      in;
    bool                    open = false;
    bool                    lost = false;
    bool                    stopped = false;
    Clock::time_point       beaten = Clock::now();
#ifdef _WIN32
    HINTERNET socket = nullptr; // closed by whoever takes it out of here
#else
    int bell[2] = {-1, -1}; // a pipe that ends the wait for the network

    ~Session() {
        for (const int end : bell) {
            if (end >= 0) {
                close(end);
            }
        }
    }
#endif

    bool Stopped() {
        const std::lock_guard<std::mutex> guard(lock);
        return stopped;
    }

    void Opened() {
        const std::lock_guard<std::mutex> guard(lock);
        out.clear();
        open = true;
    }

    void Deliver(Bytes message) {
        const std::lock_guard<std::mutex> guard(lock);
        if (in.size() >= kMostWaiting) {
            const auto state = std::ranges::find_if(in, [](const Bytes &old) { return !old.empty() && old[0] == kState; });
            in.erase(state != in.end() ? state : in.begin());
        }
        in.push_back(std::move(message));
    }

    void Lost() {
        const std::lock_guard<std::mutex> guard(lock);
        lost = lost || open;
        open = false;
        in.clear();
    }

    // Also after a change of `stopped` or `out`, with the lock held or not.
    void Ring() {
        wake.notify_all();
#ifndef _WIN32
        const char ring = 0;
        if (bell[1] >= 0) {
            (void) !write(bell[1], &ring, 1);
        }
#endif
    }
};

#ifdef _WIN32

struct Handle {
    HINTERNET handle = nullptr;

    explicit Handle(HINTERNET from) : handle(from) {}
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;

    ~Handle() {
        if (handle != nullptr) {
            WinHttpCloseHandle(handle);
        }
    }
};

std::wstring Wide(std::string_view ascii) { return {ascii.begin(), ascii.end()}; }

void Hang(Session &session) {
    HINTERNET socket = nullptr;
    {
        const std::lock_guard<std::mutex> guard(session.lock);
        socket = std::exchange(session.socket, nullptr);
    }
    if (socket != nullptr) {
        WinHttpCloseHandle(socket); // ends a receive that waits in it
    }
}

// Connects and passes messages until something ends it: why.
std::string Talk(Session &session, const Url &url, const Bytes &hello) {
    const auto   Failed = [](const char *what) { return std::string(what) + ", error " + std::to_string(GetLastError()); };
    const Handle agent(WinHttpOpen(L"chronicletwo-pc", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (agent.handle == nullptr) {
        return Failed("no WinHTTP");
    }
    WinHttpSetTimeouts(agent.handle, 10000, 10000, 10000, 10000);
    const Handle server(WinHttpConnect(agent.handle, Wide(url.host).c_str(), static_cast<INTERNET_PORT>(url.port), 0));
    const Handle request(server.handle == nullptr ? nullptr : WinHttpOpenRequest(server.handle, L"GET", Wide(url.path).c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, url.secure ? WINHTTP_FLAG_SECURE : 0));
    if (request.handle == nullptr || WinHttpSetOption(request.handle, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) == FALSE ||
        WinHttpSendRequest(request.handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) == FALSE ||
        WinHttpReceiveResponse(request.handle, nullptr) == FALSE) {
        return Failed("not reached");
    }
    HINTERNET socket = WinHttpWebSocketCompleteUpgrade(request.handle, 0);
    if (socket == nullptr) {
        return Failed("not a hub");
    }
    DWORD keep = 15000; // the least there is; the hub waits 20 seconds
    WinHttpSetOption(socket, WINHTTP_OPTION_WEB_SOCKET_KEEPALIVE_INTERVAL, &keep, sizeof keep);
    DWORD silent = static_cast<DWORD>(std::chrono::milliseconds(kSilent).count());
    WinHttpSetOption(socket, WINHTTP_OPTION_RECEIVE_TIMEOUT, &silent, sizeof silent);
    const auto Send = [&](Bytes message) {
        return WinHttpWebSocketSend(socket, WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE, message.data(), static_cast<DWORD>(message.size())) == NO_ERROR;
    };
    if (!Send(hello)) {
        WinHttpCloseHandle(socket);
        return "the hello was not taken";
    }
    {
        const std::lock_guard<std::mutex> guard(session.lock);
        session.socket = socket;
    }
    session.Opened();
    CT_LOG_INFO(Menu, "hub: connected");

    std::atomic<bool> done = false;
    std::thread       writer([&] {
        while (true) {
            Bytes message;
            {
                std::unique_lock<std::mutex> guard(session.lock);
                session.wake.wait_for(guard, 1s, [&] { return session.stopped || done || !session.out.empty(); });
                if (session.stopped || done || Clock::now() - session.beaten > kIdle) {
                    break;
                }
                if (session.out.empty()) {
                    continue;
                }
                message = std::move(session.out.front());
                session.out.pop_front();
            }
            if (!Send(std::move(message))) {
                break;
            }
        }
        Hang(session);
    });
    std::string why;
    Bytes       whole;
    while (why.empty()) {
        std::array<uint8_t, kLargest>  part;
        DWORD                          size = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
        const DWORD                    error = WinHttpWebSocketReceive(socket, part.data(), static_cast<DWORD>(part.size()), &size, &type);
        if (error != NO_ERROR) {
            why = "ended, error " + std::to_string(error);
        } else if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
            why = "closed by the hub";
        } else if (whole.size() + size > kLargest) {
            why = "a message too long";
        } else {
            whole.insert(whole.end(), part.begin(), part.begin() + size);
            if (type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) {
                session.Deliver(std::exchange(whole, {}));
            } else if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
                whole.clear();
            }
        }
    }
    done = true;
    session.Ring();
    writer.join();
    return why;
}

#else

// The few calls of OpenSSL 3 this needs, by their names in the library.
struct OpenSsl {
    int (*init)(uint64_t, const void *) = nullptr;
    const void *(*method)() = nullptr;
    void *(*context)(const void *) = nullptr;
    void (*context_free)(void *) = nullptr;
    int (*roots)(void *) = nullptr;
    void (*verify)(void *, int, void *) = nullptr;
    void *(*make)(void *) = nullptr;
    void (*free)(void *) = nullptr;
    int (*host)(void *, const char *) = nullptr;
    long (*control)(void *, int, long, void *) = nullptr;
    int (*descriptor)(void *, int) = nullptr;
    int (*connect)(void *) = nullptr;
    int (*read)(void *, void *, int) = nullptr;
    int (*write)(void *, const void *, int) = nullptr;
    int (*error)(const void *, int) = nullptr;
    void (*clear)() = nullptr;
    bool found = false;
};

const OpenSsl &Ssl() {
    static const OpenSsl ssl = [] {
        OpenSsl out;
        void   *library = nullptr;
        for (const char *name : {"libssl.so.3", "libssl.so.4", "libssl.so"}) {
            if (library = dlopen(name, RTLD_NOW | RTLD_LOCAL); library != nullptr) {
                break;
            }
        }
        if (library == nullptr) {
            return out;
        }
        out.found = true;
        const auto Find = [&](auto &function, const char *name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library, name));
            out.found = out.found && function != nullptr;
        };
        Find(out.init, "OPENSSL_init_ssl");
        Find(out.method, "TLS_client_method");
        Find(out.context, "SSL_CTX_new");
        Find(out.context_free, "SSL_CTX_free");
        Find(out.roots, "SSL_CTX_set_default_verify_paths");
        Find(out.verify, "SSL_CTX_set_verify");
        Find(out.make, "SSL_new");
        Find(out.free, "SSL_free");
        Find(out.host, "SSL_set1_host");
        Find(out.control, "SSL_ctrl");
        Find(out.descriptor, "SSL_set_fd");
        Find(out.connect, "SSL_connect");
        Find(out.read, "SSL_read");
        Find(out.write, "SSL_write");
        Find(out.error, "SSL_get_error");
        Find(out.clear, "ERR_clear_error");
        // OPENSSL_INIT_NO_ATEXIT: the connection's thread may still be at work as the game exits.
        out.found = out.found && out.init(0x00080000, nullptr) == 1;
        return out;
    }();
    return ssl;
}

class Wire {
public:
    explicit Wire(Session &session) : session_(session) {}
    Wire(const Wire &) = delete;
    Wire &operator=(const Wire &) = delete;

    ~Wire() {
        if (tls_ != nullptr) {
            Ssl().free(tls_);
        }
        if (context_ != nullptr) {
            Ssl().context_free(context_);
        }
        if (socket_ >= 0) {
            close(socket_);
        }
    }

    // Empty when it is connected, or what was wrong.
    std::string Open(const Url &url) {
        addrinfo hints{};
        hints.ai_socktype = SOCK_STREAM;
        addrinfo *found = nullptr;
        if (getaddrinfo(url.host.c_str(), std::to_string(url.port).c_str(), &hints, &found) != 0) {
            return "no such address, or no network";
        }
        const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> places(found, &freeaddrinfo);
        for (const addrinfo *place = found; place != nullptr && !joined_; place = place->ai_next) {
            Reach(*place);
        }
        if (!joined_) {
            return "not reached";
        }
        const int on = 1;
        setsockopt(socket_, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
        return url.secure ? Secure(url.host) : std::string();
    }

    // Waits for all of it. False when the connection is gone, or the time is up.
    bool Write(const uint8_t *data, std::size_t size) {
        const auto until = Clock::now() + 10s;
        while (size > 0) {
            const int done = Once(true, const_cast<uint8_t *>(data), size);
            if (done < 0 || (done == 0 && !Wait(until, false))) {
                return false;
            }
            data += done;
            size -= static_cast<std::size_t>(done);
        }
        return true;
    }

    // What is there now: 0 when nothing is, -1 when the connection is gone.
    int Read(uint8_t *data, std::size_t size) { return Once(false, data, size); }

    // Until the socket has something, or the bell rings, when that is asked for. False when the time is up or the game left.
    bool Wait(Clock::time_point until, bool bell) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count();
        if (left <= 0 || session_.Stopped()) {
            return false;
        }
        std::array<pollfd, 2> on = {
            {{.fd = socket_, .events = want_, .revents = 0}, {.fd = session_.bell[0], .events = POLLIN, .revents = 0}}
        };
        poll(on.data(), bell ? 2 : 1, static_cast<int>(std::min<long long>(left, 1000)));
        if (bell && (on[1].revents & POLLIN) != 0) {
            std::array<char, 64> rings;
            (void) !read(session_.bell[0], rings.data(), rings.size());
        }
        return true;
    }

private:
    void Reach(const addrinfo &place) {
        if (socket_ >= 0) {
            close(socket_);
        }
        socket_ = socket(place.ai_family, place.ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK, place.ai_protocol);
        if (socket_ < 0) {
            return;
        }
        if (connect(socket_, place.ai_addr, place.ai_addrlen) == 0) {
            joined_ = true;
            return;
        }
        pollfd on{.fd = socket_, .events = POLLOUT, .revents = 0};
        if (errno != EINPROGRESS || poll(&on, 1, 5000) != 1) {
            return;
        }
        int       error = 0;
        socklen_t size = sizeof error;
        joined_ = getsockopt(socket_, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0;
    }

    std::string Secure(const std::string &host) {
        const OpenSsl &ssl = Ssl();
        if (!ssl.found) {
            return "OpenSSL 3 is not on this computer";
        }
        context_ = ssl.context(ssl.method());
        if (context_ == nullptr || ssl.roots(context_) != 1) {
            return "no certificates to check with";
        }
        ssl.verify(context_, 1, nullptr); // SSL_VERIFY_PEER
        tls_ = ssl.make(context_);
        // The certificate must be this host's; 55 is SSL_CTRL_SET_TLSEXT_HOSTNAME, by which the server picks it.
        std::string name = host;
        if (tls_ == nullptr || ssl.host(tls_, host.c_str()) != 1 || ssl.control(tls_, 55, 0, name.data()) != 1 || ssl.descriptor(tls_, socket_) != 1) {
            return "TLS did not start";
        }
        const auto until = Clock::now() + 10s;
        while (true) {
            ssl.clear();
            const int done = ssl.connect(tls_);
            if (done == 1) {
                return {};
            }
            if (!Again(ssl.error(tls_, done)) || !Wait(until, false)) {
                return "the certificate or the handshake failed";
            }
        }
    }

    bool Again(int error) { // SSL_ERROR_WANT_READ, SSL_ERROR_WANT_WRITE
        want_ = error == 3 ? POLLOUT : POLLIN;
        return error == 2 || error == 3;
    }

    int Once(bool out, uint8_t *data, std::size_t size) {
        if (tls_ != nullptr) {
            Ssl().clear();
            const int count = static_cast<int>(size);
            const int done = out ? Ssl().write(tls_, data, count) : Ssl().read(tls_, data, count);
            if (done > 0) {
                want_ = POLLIN;
                return done;
            }
            return Again(Ssl().error(tls_, done)) ? 0 : -1;
        }
        const ssize_t done = out ? send(socket_, data, size, MSG_NOSIGNAL) : recv(socket_, data, size, 0);
        if (done > 0) {
            want_ = POLLIN;
            return static_cast<int>(done);
        }
        want_ = out ? POLLOUT : POLLIN;
        return done < 0 && (errno == EAGAIN || errno == EINTR) ? 0 : -1;
    }

    Session &session_;
    int      socket_ = -1;
    bool     joined_ = false;
    short    want_ = POLLIN;
    void    *context_ = nullptr;
    void    *tls_ = nullptr;
};

std::string Key(std::mt19937 &random) {
    constexpr std::string_view kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string                key; // 16 bytes in base 64: the last digit has two bits of them
    for (int i = 0; i < 21; i++) {
        key += kDigits[random() % 64];
    }
    return key + "AQgw"[random() % 4] + "==";
}

bool Frame(Wire &wire, std::mt19937 &random, uint8_t opcode, const Bytes &data) {
    if (data.size() > 125) {
        return false;
    }
    Bytes frame{static_cast<uint8_t>(0x80 | opcode), static_cast<uint8_t>(0x80 | data.size())};
    for (int i = 0; i < 4; i++) {
        frame.push_back(static_cast<uint8_t>(random()));
    }
    for (std::size_t i = 0; i < data.size(); i++) {
        frame.push_back(data[i] ^ frame[2 + (i & 3)]);
    }
    return wire.Write(frame.data(), frame.size());
}

// Connects and passes messages until something ends it: why.
std::string Talk(Session &session, const Url &url, const Bytes &hello) {
    std::mt19937 random(std::random_device{}());
    Wire         wire(session);
    if (std::string wrong = wire.Open(url); !wrong.empty()) {
        return wrong;
    }
    const std::string ask = "GET " + url.path + " HTTP/1.1\r\nHost: " + url.host + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + Key(random) + "\r\nSec-WebSocket-Version: 13\r\nUser-Agent: chronicletwo-pc\r\n\r\n";
    if (!wire.Write(reinterpret_cast<const uint8_t *>(ask.data()), ask.size())) {
        return "the greeting was not taken";
    }
    // The whole answer comes before the hub's first message, which waits for the hello.
    std::string head;
    for (const auto until = Clock::now() + 10s; !head.ends_with("\r\n\r\n");) {
        uint8_t   byte = 0;
        const int done = wire.Read(&byte, 1);
        if (done < 0 || head.size() > 8192 || (done == 0 && !wire.Wait(until, false))) {
            return "no answer";
        }
        if (done == 1) {
            head += static_cast<char>(byte);
        }
    }
    if (!head.starts_with("HTTP/1.1 101")) {
        return "answered " + head.substr(0, std::min<std::size_t>(head.find("\r\n"), 60));
    }
    if (!Frame(wire, random, 2, hello)) {
        return "the hello was not taken";
    }
    session.Opened();
    CT_LOG_INFO(Menu, "hub: connected");

    Bytes             got;
    Clock::time_point heard = Clock::now();
    Clock::time_point pinged = heard;
    while (true) {
        std::array<uint8_t, kLargest> part;
        const int                     done = wire.Read(part.data(), part.size());
        if (done < 0) {
            return "ended";
        }
        if (done > 0) {
            heard = Clock::now();
            got.insert(got.end(), part.begin(), part.begin() + done);
        }
        while (got.size() >= 2) {
            std::size_t size = got[1], from = 2;
            if (size == 126) {
                if (got.size() < 4) {
                    break;
                }
                size = (static_cast<std::size_t>(got[2]) << 8) | got[3];
                from = 4;
            }
            if ((got[0] & 0xF0) != 0x80 || got[1] > 126 || size > kLargest) {
                return "a strange message";
            }
            if (got.size() < from + size) {
                break;
            }
            const auto begin = got.begin() + static_cast<std::ptrdiff_t>(from);
            const auto end = begin + static_cast<std::ptrdiff_t>(size);
            if ((got[0] & 15) == 8) {
                return "closed by the hub";
            }
            if ((got[0] & 15) == 2) {
                session.Deliver(Bytes(begin, end));
            }
            got.erase(got.begin(), end);
        }
        std::deque<Bytes> out;
        {
            const std::lock_guard<std::mutex> guard(session.lock);
            if (session.stopped) {
                return "left";
            }
            if (Clock::now() - session.beaten > kIdle) {
                return "the game stands still";
            }
            out.swap(session.out);
        }
        for (const Bytes &message : out) {
            if (!Frame(wire, random, 2, message)) {
                return "ended";
            }
        }
        const Clock::time_point now = Clock::now();
        if (now - pinged > kPing) {
            pinged = now;
            if (!Frame(wire, random, 9, {})) {
                return "ended";
            }
        }
        if (now - heard > kSilent) {
            return "silent";
        }
        if (done == 0) {
            wire.Wait(now + 1s, true);
        }
    }
}

#endif

void Run(const std::shared_ptr<Session> &session, const Url &url, const Bytes &hello) {
#ifndef _WIN32
    // Writing to a connection that is gone must not end the game.
    sigset_t pipe;
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe, nullptr);
#endif
    std::minstd_rand random(std::random_device{}());
    auto             wait = 2000ms;
    while (!session->Stopped()) {
        const Clock::time_point began = Clock::now();
        const std::string       why = Talk(*session, url, hello);
        session->Lost();
        if (session->Stopped()) {
            return;
        }
        CT_LOG_INFO(Menu, "hub: {}", why);
        wait = Clock::now() - began > 60s ? 2000ms : std::min(wait * 2, 60000ms);
        // A little by chance: not everyone at once after the hub was away.
        const auto       until = Clock::now() + wait + std::chrono::milliseconds(random() % 1000);
        std::unique_lock<std::mutex> guard(session->lock);
        while (!session->stopped && (Clock::now() < until || Clock::now() - session->beaten > kIdle)) {
            session->wake.wait_for(guard, 500ms);
        }
    }
}

std::shared_ptr<Session> g_session; // the game's thread only

} // namespace

namespace hub_link {

std::string Address() { return CT_HUB_URL; }

void Start(const std::string &address, std::span<const uint8_t> hello) {
    if (g_session) {
        return;
    }
    const std::optional<Url> url = Parse(address);
    if (!url) {
        CT_LOG_WARN(Menu, "hub: the address must be wss://");
        return;
    }
    auto session = std::make_shared<Session>();
#ifndef _WIN32
    if (pipe2(session->bell, O_CLOEXEC | O_NONBLOCK) != 0) {
        return;
    }
#endif
    g_session = session;
    std::thread([session, url = *url, hello = Bytes(hello.begin(), hello.end())] { Run(session, url, hello); }).detach();
}

void Stop() {
    if (!g_session) {
        return;
    }
    {
        const std::lock_guard<std::mutex> guard(g_session->lock);
        g_session->stopped = true;
    }
    g_session->Ring();
    g_session.reset(); // nothing is delivered after it
}

void Beat() {
    if (g_session) {
        const std::lock_guard<std::mutex> guard(g_session->lock);
        g_session->beaten = Clock::now();
    }
}

void Send(std::span<const uint8_t> message) {
    if (!g_session) {
        return;
    }
    {
        const std::lock_guard<std::mutex> guard(g_session->lock);
        if (!g_session->open || g_session->out.size() >= kMostUnsent) {
            return;
        }
        g_session->out.emplace_back(message.begin(), message.end());
    }
    g_session->Ring();
}

std::vector<std::vector<uint8_t>> Receive(bool &lost) {
    lost = false;
    if (!g_session) {
        return {};
    }
    const std::lock_guard<std::mutex> guard(g_session->lock);
    lost = std::exchange(g_session->lost, false);
    return std::exchange(g_session->in, {});
}

} // namespace hub_link

#endif
