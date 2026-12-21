// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "SessionMonitor.hpp"

#include <cassert>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <iostream>
#include <sys/socket.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace {

using namespace std::chrono_literals;
using horndis::SessionEvent;
using horndis::SessionMonitor;

pid_t spawnChild(int& channel, bool ignoreTermination = false, int* heldPeer = nullptr) {
    int pair[2]{};
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        close(pair[0]);
        alarm(5);
        signal(SIGTERM, ignoreTermination ? SIG_IGN : SIG_DFL);
        if (write(pair[1], "!", 1) != 1) _exit(1);
        char command = 0;
        while (read(pair[1], &command, 1) == 1) {
            if (command == 'q') _exit(42);
            if (write(pair[1], &command, 1) != 1) _exit(1);
        }
        _exit(0);
    }
    if (heldPeer) *heldPeer = pair[1];
    else close(pair[1]);
    channel = pair[0];
    char ready = 0;
    assert(read(channel, &ready, 1) == 1 && ready == '!');
    return child;
}

void testSessionEvents() {
    int channel = -1;
    // Deliberately keep the peer open so only NOTE_EXIT can wake the
    // supervisor when the child exits. A second holder must not stall it.
    int heldPeer = -1;
    const pid_t child = spawnChild(channel, false, &heldPeer);
    std::string error;
    {
        SessionMonitor monitor;
        assert(monitor.start(channel, child, error));
        const int flags = fcntl(channel, F_GETFL);
        assert(flags >= 0 && (flags & O_NONBLOCK));
        assert(write(channel, "r", 1) == 1);
        assert(monitor.wait(error) == SessionEvent::channel);
        // Model the console notification coalescing with a pending request.
        // The identity change takes precedence and cannot consume the byte.
        monitor.notifyConsoleChange();
        assert(monitor.wait(error) == SessionEvent::consoleChanged);
        assert(monitor.wait(error) == SessionEvent::channel);
        char byte = 0;
        assert(read(channel, &byte, 1) == 1 && byte == 'r');
        assert(write(channel, "q", 1) == 1);
        assert(monitor.wait(error) == SessionEvent::agentExited);
    }
    close(heldPeer);
    close(channel);
    int status = 0;
    assert(horndis::terminateAgent(child, status, error));
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 42);
    assert(error.empty());
}

void testShutdown(bool ignoresTerm) {
    int channel = -1;
    const pid_t child = spawnChild(channel, ignoresTerm);
    std::string error;
    {
        SessionMonitor monitor;
        assert(monitor.start(channel, child, error));
        // The test process alone receives the wakeup. A real supervisor
        // also has a SIGTERM handler setting the outer run flag.
        const auto previous = signal(SIGTERM, [](int) {});
        std::thread sender([] {
            std::this_thread::sleep_for(20ms);
            assert(kill(getpid(), SIGTERM) == 0);
        });
        assert(monitor.wait(error) == SessionEvent::stopping);
        sender.join();
        signal(SIGTERM, previous);
    }
    int status = 0;
    const auto start = std::chrono::steady_clock::now();
    assert(horndis::terminateAgent(child, status, error, 100ms));
    const auto elapsed = std::chrono::steady_clock::now() - start;
    assert(WIFSIGNALED(status));
    assert(WTERMSIG(status) == (ignoresTerm ? SIGKILL : SIGTERM));
    assert(!ignoresTerm || elapsed >= 100ms);
    assert(elapsed < 2s);
    assert(error.empty());
    assert(waitpid(child, &status, WNOHANG) == -1 && errno == ECHILD);
    close(channel);
}

} // namespace

int main() {
    alarm(15);
    testSessionEvents();
    testShutdown(false);
    testShutdown(true);
    int status = 0;
    std::string error;
    assert(!horndis::terminateAgent(-1, status, error));
    assert(!horndis::terminateAgent(getpid(), status, error));
    std::cout << "Supervisor session lifecycle tests passed\n";
}
