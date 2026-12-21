// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>

namespace horndis {

// One producer and USB completion callbacks. Each open gets a new queue so a
// delayed callback can never release a slot or change counters in a new session.
class USBWriteQueue {
public:
    static constexpr size_t depth = 8;

    std::optional<size_t> reserve(size_t frameBytes, size_t packetBytes, std::string& error,
                                  std::chrono::milliseconds timeout = std::chrono::seconds(6)) {
        std::unique_lock lock(mutex_);
        if (inFlight_ == depth && !changed_.wait_for(lock, timeout, [&] {
                return stopping_ || failed_ || inFlight_ < depth;
            })) {
            fail("timed out waiting for an RNDIS bulk write slot");
        }
        if (failed_ || stopping_) {
            error = failed_ ? error_ : "RNDIS bulk write cancelled";
            return std::nullopt;
        }
        while (slots_[next_].busy) next_ = (next_ + 1) % depth;
        const size_t index = next_;
        next_ = (index + 1) % depth;
        slots_[index] = {true, frameBytes, packetBytes};
        ++inFlight_;
        return index;
    }

    void complete(size_t index, uint32_t status, size_t transferred, bool aborted) {
        std::lock_guard lock(mutex_);
        const auto& slot = slots_[index];
        if (status == 0) {
            if (transferred == slot.packetBytes) {
                transmitted_.fetch_add(slot.frameBytes, std::memory_order_relaxed);
            } else {
                fail("RNDIS bulk write was only partially transferred");
            }
        } else if (!(aborted && stopping_)) {
            std::ostringstream message;
            message << "RNDIS bulk write failed asynchronously (status 0x" << std::hex << status << ')';
            fail(message.str());
        }
        release(index);
    }

    // The request was never submitted, so the framework owes no callback.
    void reject(size_t index, const std::string& error) {
        std::lock_guard lock(mutex_);
        if (!stopping_) fail(error);
        release(index);
    }

    bool stop() {
        std::lock_guard lock(mutex_);
        if (stopping_) return false;
        stopping_ = true;
        changed_.notify_all();
        return true;
    }

    bool stopping() const { return stopping_.load(); }

    void drain(std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        if (!changed_.wait_for(lock, timeout, [&] { return inFlight_ == 0; })) {
            fail("timed out draining RNDIS bulk writes");
        }
    }

    uint64_t transmittedBytes() const { return transmitted_.load(std::memory_order_relaxed); }

    bool hasError(std::string& error) const {
        // The first failure is published once and never modified.
        if (!failed_.load(std::memory_order_acquire)) return false;
        error = error_;
        return true;
    }

private:
    void fail(const std::string& message) {
        if (failed_) return;
        error_ = message;
        failed_.store(true, std::memory_order_release);
    }

    void release(size_t index) {
        slots_[index].busy = false;
        --inFlight_;
        changed_.notify_all();
    }

    struct Slot {
        bool busy = false;
        size_t frameBytes = 0;
        size_t packetBytes = 0;
    };
    std::array<Slot, depth> slots_{};
    size_t inFlight_ = 0;
    size_t next_ = 0;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> failed_{false};
    std::atomic<uint64_t> transmitted_{0};
    std::string error_;
};

} // namespace horndis
