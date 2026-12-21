// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <chrono>
#include <memory>
#include <string>
#include <sys/types.h>

namespace horndis {

enum class SessionEvent { channel, consoleChanged, agentExited, stopping, failed };

// Create after fork. The caller owns the channel and must recheck the console
// identity after start() to cover a switch during agent launch.
class SessionMonitor {
public:
    SessionMonitor();
    ~SessionMonitor();
    SessionMonitor(const SessionMonitor&) = delete;
    SessionMonitor& operator=(const SessionMonitor&) = delete;

    bool start(int supervisorDescriptor, pid_t agent, std::string& error);
    SessionEvent wait(std::string& error);
    void notifyConsoleChange() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

inline constexpr auto kAgentExitGrace = std::chrono::seconds(3);
inline constexpr auto kAgentKillGrace = std::chrono::seconds(1);

// Only for the supervisor's own unreaped child, after closing its channel.
bool terminateAgent(pid_t agent, int& childStatus, std::string& error,
                    std::chrono::milliseconds grace = kAgentExitGrace);

} // namespace horndis
