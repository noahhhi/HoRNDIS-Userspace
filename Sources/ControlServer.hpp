// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <thread>

namespace horndis {

class ControlServer {
public:
    ControlServer();
#ifdef HORNDIS_CONTROL_TESTING
    ControlServer(std::string socketPath, std::function<uid_t()> consoleUser);
#endif
    ~ControlServer();

    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    // Tick runs on the control thread, including when binding the socket
    // failed. Its argument requests a fresh snapshot while the menu is open.
    bool start(std::string& error, std::function<void(bool)> tick = {});
    bool paused() const { return paused_.load(); }
    void waitForChange(std::chrono::milliseconds timeout);

    // A pause handler may interrupt the current USB session. Clearing it
    // synchronizes with any in-progress invocation. Do not reenter this API
    // from the handler.
    void setPauseHandler(std::function<void()> handler);
    void close();

private:
    bool listenForCommands(std::string& error);
    bool authorized(int client) const;
    void run(std::function<void(bool)> tick);
    void applyPause(bool requested);

    const std::string socketPath_;
    const std::function<uid_t()> consoleUser_;
    int socket_ = -1;
    int stopPipe_[2]{-1, -1};
    std::thread worker_;
    std::atomic_bool paused_{false};
    std::mutex mutex_;
    std::condition_variable changed_;
    bool changePending_ = false;
    bool stopping_ = false;
    std::function<void()> pauseHandler_;
};

} // namespace horndis
