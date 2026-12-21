// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "ControlServer.hpp"

#include <cassert>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <poll.h>
#include <string_view>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

struct Connection {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    explicit Connection(const std::string& path) {
        assert(fd >= 0);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        address.sun_len = sizeof(address);
        assert(strlcpy(address.sun_path, path.c_str(), sizeof(address.sun_path)) <
               sizeof(address.sun_path));
        assert(connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    }
    ~Connection() { close(fd); }
    void send(std::string_view message) const {
        assert(write(fd, message.data(), message.size()) == static_cast<ssize_t>(message.size()));
    }
    void expectClosed() const {
        pollfd event{fd, POLLIN, 0};
        assert(poll(&event, 1, 1500) == 1);
        char byte;
        assert(read(fd, &byte, 1) == 0);
    }
};

struct Ticks {
    std::mutex mutex;
    std::condition_variable changed;
    int visible = 0;
    int background = 0;

    void record(bool observed) {
        std::lock_guard lock(mutex);
        ++(observed ? visible : background);
        changed.notify_all();
    }

    void await(int visibleCount, int backgroundCount, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex);
        assert(changed.wait_for(lock, timeout, [&] {
            return visible >= visibleCount && background >= backgroundCount;
        }));
    }
};

void testControl(const std::string& path) {
    std::atomic<uid_t> consoleUser{geteuid()};
    Ticks ticks;
    horndis::ControlServer server(path, [&] { return consoleUser.load(); });
    std::string error;
    assert(server.start(error, [&](bool observed) { ticks.record(observed); }));
    struct stat info{};
    assert(lstat(path.c_str(), &info) == 0 && S_ISSOCK(info.st_mode));
    assert((info.st_mode & 0777) == 0600);

    // Binding failure cannot clobber the endpoint or suppress background
    // snapshots for an agent whose control channel is unavailable.
    Ticks fallbackTicks;
    horndis::ControlServer duplicate(path, [] { return geteuid(); });
    assert(!duplicate.start(error, [&](bool observed) { fallbackTicks.record(observed); }));
    // A partial command cannot stall other clients, including observation.
    Connection partial(path);
    partial.send("discon");
    Connection(path).send("observe\n");
    ticks.await(1, 0, 400ms);
    assert(!server.paused());
    partial.send("nect\n");
    partial.expectClosed();
    const auto start = Clock::now();
    server.waitForChange(2s);
    assert(server.paused() && Clock::now() - start < 500ms);

    // Commands are checked against the current user when the line completes.
    Connection switched(path);
    switched.send("con");
    consoleUser = geteuid() + 1;
    switched.send("nect\n");
    switched.expectClosed();
    consoleUser = geteuid();
    assert(server.paused());
    for (const auto* invalid : {"connectivity\n", "connect\ndis\n", "connect012345678"}) {
        Connection bad(path);
        bad.send(invalid);
        bad.expectClosed();
    }
    std::atomic<int> pauses = 0;
    server.setPauseHandler([&] { ++pauses; });
    assert(pauses == 1); // pause preceded registration
    Connection delayed(path);
    delayed.send("dis");
    Connection(path).send("connect\n");
    server.waitForChange(1s);
    assert(!server.paused());
    delayed.send("connect\n");
    delayed.expectClosed();

    // Pause a callback so a whole batch has accumulated before the next
    // accept. Only the final state-changing command should take effect.
    std::mutex mutex;
    std::condition_variable ready;
    bool entered = false, release = false;
    server.setPauseHandler([&] {
        std::unique_lock lock(mutex);
        ++pauses;
        entered = true;
        ready.notify_all();
        ready.wait(lock, [&] { return release; });
    });
    Connection(path).send("disconnect\n");
    {
        std::unique_lock lock(mutex);
        assert(ready.wait_for(lock, 1s, [&] { return entered; }));
        for (const auto* command : {"connect\n", "observe\n", "disconnect\n", "connect\n"}) {
            Connection(path).send(command);
        }
        release = true;
        ready.notify_all();
    }
    while (server.paused()) {
        server.waitForChange(500ms);
        assert(Clock::now() - start < 2s);
    }
    server.setPauseHandler({});
    assert(pauses == 2);
    // More than one batch of renewals must not starve the next disconnect.
    for (int i = 0; i < 25; ++i) Connection(path).send("observe\n");
    Connection(path).send("disconnect\n");
    while (!server.paused()) {
        server.waitForChange(500ms);
        assert(Clock::now() - start < 2s);
    }
    assert(pauses == 2);
    ticks.await(2, 0, 1500ms);
    fallbackTicks.await(0, 1, 1000ms);
    duplicate.close();
    {
        std::lock_guard lock(ticks.mutex);
        assert(ticks.visible == 2);
    }
    Connection stalled(path);
    stalled.send("con");
    stalled.expectClosed();
    ticks.await(3, 1, 4s); // expired lease must return to background ticks
    Connection pending(path);
    const auto closing = Clock::now();
    server.close();
    assert(Clock::now() - closing < 500ms);
    assert(lstat(path.c_str(), &info) == -1 && errno == ENOENT);
}

} // namespace

int main() {
    char directory[] = "/tmp/horndis-control-XXXXXX";
    assert(mkdtemp(directory));
    testControl(std::string(directory) + "/control.sock");
    assert(rmdir(directory) == 0);
    std::cout << "Control socket and observation lease tests passed\n";
}
