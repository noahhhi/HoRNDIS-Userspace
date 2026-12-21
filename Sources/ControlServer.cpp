// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "ControlServer.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <optional>
#include <poll.h>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include <SystemConfiguration/SystemConfiguration.h>

namespace horndis {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

uid_t consoleUser() {
    uid_t user = 0;
    gid_t group = 0;
    CFStringRef name = SCDynamicStoreCopyConsoleUser(nullptr, &user, &group);
    if (!name) return static_cast<uid_t>(-1);
    const bool loggedIn = user != 0 && !CFEqual(name, CFSTR("loginwindow")) &&
                          !CFEqual(name, CFSTR("_mbsetupuser"));
    CFRelease(name);
    return loggedIn ? user : static_cast<uid_t>(-1);
}

// Swift sends one short line per connection. A client can be readable
// more than once, including when it closes after a partial write.
struct Client {
    int fd;
    uint64_t sequence;
    Clock::time_point deadline;
    std::array<char, 16> bytes{};
    size_t used = 0;

    // nullopt means more bytes are needed. An empty line is discarded.
    std::optional<std::string_view> readLine() {
        const ssize_t count = recv(fd, bytes.data() + used, bytes.size() - used, MSG_DONTWAIT);
        if (count < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return std::nullopt;
            return std::string_view{};
        }
        used += static_cast<size_t>(count);
        std::string_view line(bytes.data(), used);
        if (line.ends_with('\n')) line.remove_suffix(1);
        else if (count && used < bytes.size()) return std::nullopt;
        if (line.ends_with('\r')) line.remove_suffix(1);
        return line;
    }
};

} // namespace

ControlServer::ControlServer()
    : socketPath_("/var/run/horndis/control.sock"), consoleUser_(consoleUser) {}

#ifdef HORNDIS_CONTROL_TESTING
ControlServer::ControlServer(std::string socketPath, std::function<uid_t()> consoleUser)
    : socketPath_(std::move(socketPath)), consoleUser_(std::move(consoleUser)) {}
#endif

ControlServer::~ControlServer() {
    close();
}

bool ControlServer::authorized(int client) const {
    uid_t peer = 0;
    gid_t group = 0;
    if (getpeereid(client, &peer, &group) != 0) return false;
    // A previous user's agent must not serve new requests during a switch.
    const uid_t owner = geteuid();
    return (peer == owner || peer == 0) && owner == consoleUser_();
}

bool ControlServer::listenForCommands(std::string& error) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    address.sun_len = sizeof(address);
    if (strlcpy(address.sun_path, socketPath_.c_str(), sizeof(address.sun_path)) >=
        sizeof(address.sun_path)) {
        error = "control socket path is too long";
        return false;
    }

    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) != 0 || fcntl(fd, F_SETFD, FD_CLOEXEC) != 0 ||
        bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        error = "cannot bind control socket: " + std::string(std::strerror(errno));
        if (fd >= 0) (void)::close(fd);
        return false;
    }
    if (chmod(socketPath_.c_str(), 0600) != 0 || listen(fd, 32) != 0) {
        error = "cannot publish control socket: " + std::string(std::strerror(errno));
        (void)::close(fd);
        (void)unlink(socketPath_.c_str());
        return false;
    }
    socket_ = fd;
    return true;
}

bool ControlServer::start(std::string& error, std::function<void(bool)> tick) {
    close();
    stopping_ = false;
    changePending_ = false;
    paused_ = false;
    if (pipe(stopPipe_) != 0) {
        error = "cannot create control wake pipe: " + std::string(std::strerror(errno));
        return false;
    }
    for (int fd : stopPipe_) (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    const bool available = listenForCommands(error);
    worker_ = std::thread(&ControlServer::run, this, std::move(tick));
    return available;
}

void ControlServer::setPauseHandler(std::function<void()> handler) {
    std::lock_guard lock(mutex_);
    pauseHandler_ = std::move(handler);
    if (paused_ && pauseHandler_) pauseHandler_();
}

void ControlServer::applyPause(bool requested) {
    std::lock_guard lock(mutex_);
    if (paused_.exchange(requested) == requested) return;
    changePending_ = true;
    changed_.notify_all();
    if (requested && pauseHandler_) pauseHandler_();
}

void ControlServer::waitForChange(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    changed_.wait_for(lock, timeout, [&] { return changePending_ || stopping_; });
    changePending_ = false;
}

void ControlServer::run(std::function<void(bool)> tick) {
    constexpr size_t kMaxClients = 16;
    std::vector<Client> clients;
    clients.reserve(kMaxClients);
    auto observedUntil = Clock::time_point{};
    auto nextTick = Clock::now() + 1s;
    auto retryAccept = Clock::time_point{};
    uint64_t sequence = 0;
    uint64_t lastRequest = 0;
    for (;;) {
        // Block until a socket event, a client's input deadline, or the
        // next status update. Limit both active clients and work per turn.
        auto now = Clock::now();
        auto deadline = nextTick;
        std::array<pollfd, 2 + kMaxClients> events{};
        events[0] = {stopPipe_[0], POLLIN, 0};
        const bool acceptMore = clients.size() < kMaxClients && now >= retryAccept;
        events[1] = {acceptMore ? socket_ : -1, POLLIN, 0};
        if (now < retryAccept) deadline = std::min(deadline, retryAccept);
        for (size_t i = 0; i < clients.size(); ++i) {
            events[i + 2] = {clients[i].fd, POLLIN, 0};
            deadline = std::min(deadline, clients[i].deadline);
        }
        const auto timeout = std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
        if (poll(events.data(), clients.size() + 2, static_cast<int>(std::max(timeout, 0ms).count())) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (events[0].revents) break;
        now = Clock::now();
        const size_t previousCount = clients.size();
        if (events[1].revents) {
            while (clients.size() < kMaxClients) {
                const int fd = accept(socket_, nullptr, nullptr);
                if (fd < 0) {
                    if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                        retryAccept = now + 100ms;
                    break;
                }
                (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
                clients.push_back({fd, ++sequence, now + 500ms});
            }
        }

        std::optional<bool> requested;
        for (size_t i = 0; i < clients.size(); ++i) {
            auto& client = clients[i];
            if (now < client.deadline) {
                if (i < previousCount && !events[i + 2].revents) continue;
                const auto line = client.readLine();
                if (!line) continue;
                if (!line->empty() && authorized(client.fd)) {
                    if (*line == "observe") {
                        if (now >= observedUntil) nextTick = now;
                        observedUntil = now + 3s;
                    } else if (client.sequence > lastRequest &&
                               (*line == "connect" || *line == "disconnect")) {
                        // A delayed fragment from an older connection must
                        // not undo a more recent menu toggle.
                        lastRequest = client.sequence;
                        requested = *line == "disconnect";
                    }
                }
            }
            (void)::close(client.fd);
            client.fd = -1;
        }
        std::erase_if(clients, [](const Client& client) { return client.fd < 0; });
        if (requested) applyPause(*requested);
        now = Clock::now();
        if (now >= nextTick) {
            if (tick) tick(now < observedUntil);
            nextTick += 1s;
            if (nextTick <= now) nextTick = now + 1s;
        }
    }
    for (const auto& client : clients) (void)::close(client.fd);
}

void ControlServer::close() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        pauseHandler_ = {};
        changed_.notify_all();
    }
    if (stopPipe_[1] >= 0) (void)::close(stopPipe_[1]);
    if (worker_.joinable()) worker_.join();
    if (stopPipe_[0] >= 0) (void)::close(stopPipe_[0]);
    stopPipe_[0] = stopPipe_[1] = -1;
    if (socket_ >= 0) {
        (void)::close(socket_);
        socket_ = -1;
        (void)unlink(socketPath_.c_str());
    }
}

} // namespace horndis
