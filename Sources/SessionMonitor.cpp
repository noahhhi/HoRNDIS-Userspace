// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "SessionMonitor.hpp"

#include <SystemConfiguration/SystemConfiguration.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <sys/event.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace horndis {
namespace {

bool systemError(std::string& error, const char* operation) {
    error = std::string(operation) + ": " + std::strerror(errno);
    return false;
}

void signalChange(int events) {
    struct kevent trigger;
    EV_SET(&trigger, 1, EVFILT_USER, 0, NOTE_TRIGGER, 0, nullptr);
    while (kevent(events, &trigger, 1, nullptr, 0, nullptr) < 0 && errno == EINTR) {}
}

void consoleChanged(SCDynamicStoreRef, CFArrayRef, void* info) {
    // An empty change list means configd restarted. Recheck in either case.
    signalChange(*static_cast<const int*>(info));
}

} // namespace

struct SessionMonitor::State {
    int events = -1;
    SCDynamicStoreRef store = nullptr;
    dispatch_queue_t callbacks = nullptr;

    ~State() {
        if (store) {
            SCDynamicStoreSetDispatchQueue(store, nullptr);
            CFRelease(store);
        }
        if (callbacks) {
            // Drain any in-progress notification before closing the kqueue.
            dispatch_sync_f(callbacks, nullptr, [](void*) {});
            dispatch_release(callbacks);
        }
        if (events >= 0) close(events);
    }
};

SessionMonitor::SessionMonitor() : state_(std::make_unique<State>()) {}
SessionMonitor::~SessionMonitor() = default;

bool SessionMonitor::start(int supervisorDescriptor, pid_t agent, std::string& error) {
    if (state_->events >= 0 || supervisorDescriptor < 0 || agent <= 1) {
        error = "invalid agent or session monitor state";
        return false;
    }
    state_->events = kqueue();
    if (state_->events < 0 || fcntl(state_->events, F_SETFD, FD_CLOEXEC) < 0) {
        return systemError(error, "cannot create session monitor");
    }
    // Requests and responses are single bytes. Do not allow a stalled peer
    // to block the supervisor while a console switch or shutdown is pending.
    const int flags = fcntl(supervisorDescriptor, F_GETFL);
    if (flags < 0 || fcntl(supervisorDescriptor, F_SETFL, flags | O_NONBLOCK) < 0) {
        return systemError(error, "cannot configure supervisor channel");
    }
    struct kevent changes[5];
    EV_SET(&changes[0], supervisorDescriptor, EVFILT_READ, EV_ADD, 0, 0, nullptr);
    EV_SET(&changes[1], agent, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, nullptr);
    EV_SET(&changes[2], SIGTERM, EVFILT_SIGNAL, EV_ADD, 0, 0, nullptr);
    EV_SET(&changes[3], SIGINT, EVFILT_SIGNAL, EV_ADD, 0, 0, nullptr);
    EV_SET(&changes[4], 1, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, nullptr);
    if (kevent(state_->events, changes, 5, nullptr, 0, nullptr) < 0) {
        return systemError(error, "cannot register session events");
    }

    SCDynamicStoreContext context{0, &state_->events, nullptr, nullptr, nullptr};
    state_->store = SCDynamicStoreCreate(nullptr, CFSTR("HoRNDIS Console User"),
                                         consoleChanged, &context);
    state_->callbacks = dispatch_queue_create("io.github.noahhhi.horndis.console",
                                               DISPATCH_QUEUE_SERIAL);
    CFStringRef key = SCDynamicStoreKeyCreateConsoleUser(nullptr);
    const void* values[] = {key};
    CFArrayRef keys = key ? CFArrayCreate(nullptr, values, 1, &kCFTypeArrayCallBacks) : nullptr;
    const bool ready = state_->store && state_->callbacks && keys &&
                       SCDynamicStoreSetNotificationKeys(state_->store, keys, nullptr) &&
                       SCDynamicStoreSetDispatchQueue(state_->store, state_->callbacks);
    if (keys) CFRelease(keys);
    if (key) CFRelease(key);
    if (!ready) {
        error = "cannot monitor macOS console user changes";
        return false;
    }
    return true;
}

void SessionMonitor::notifyConsoleChange() const {
    signalChange(state_->events);
}

SessionEvent SessionMonitor::wait(std::string& error) {
    struct kevent events[5];
    int count;
    do {
        count = kevent(state_->events, nullptr, 0, events, 5, nullptr);
    } while (count < 0 && errno == EINTR);
    if (count < 0) {
        systemError(error, "cannot wait for session events");
        return SessionEvent::failed;
    }
    // EVFILT_READ is level-triggered. If a change and a request arrive
    // together, revalidate the user before accepting another privileged action.
    bool changed = false;
    bool exited = false;
    for (int i = 0; i < count; ++i) {
        const auto& event = events[i];
        if (event.flags & EV_ERROR) {
            error = "session event failed: " + std::string(std::strerror(event.data));
            return SessionEvent::failed;
        }
        if (event.filter == EVFILT_SIGNAL) return SessionEvent::stopping;
        if (event.filter == EVFILT_USER) changed = true;
        if (event.filter == EVFILT_PROC || (event.flags & EV_EOF)) exited = true;
    }
    if (exited) return SessionEvent::agentExited;
    return changed ? SessionEvent::consoleChanged : SessionEvent::channel;
}

bool terminateAgent(pid_t agent, int& childStatus, std::string& error,
                    std::chrono::milliseconds grace) {
    if (agent <= 1) {
        error = "invalid data agent process";
        return false;
    }
    bool stopping = false;
    bool forced = false;
    std::chrono::steady_clock::time_point deadline;
    for (;;) {
        // Validate parenthood before signaling. This function is the sole
        // reaper, so a live child's PID cannot be recycled between calls.
        const pid_t result = waitpid(agent, &childStatus, WNOHANG);
        if (result == agent) return true;
        if (result < 0) {
            if (errno == EINTR) continue;
            return systemError(error, "cannot reap data agent");
        }
        const auto now = std::chrono::steady_clock::now();
        if (!stopping || now >= deadline) {
            if (forced) {
                error = "data agent did not exit after SIGKILL";
                return false;
            }
            if (kill(agent, stopping ? SIGKILL : SIGTERM) != 0 && errno != ESRCH) {
                return systemError(error, "cannot stop data agent");
            }
            forced = stopping;
            deadline = now + (forced ? kAgentKillGrace : grace);
            stopping = true;
        }
        // This short bounded retry is confined to teardown. An active
        // session sleeps in kevent without a timer.
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

} // namespace horndis
