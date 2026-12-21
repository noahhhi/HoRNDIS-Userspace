// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace horndis {

// Per-open completion slots. The single reader waits in submission order,
// then resubmits a slot only after consuming every frame in its buffer.
// Callbacks may arrive out of order and retain this session across close.
class USBReadQueue {
public:
    static constexpr size_t maxDepth = 8;
    enum class Result { ready, timeout, stopped };

    explicit USBReadQueue(size_t depth)
        : depth_(depth), stopping_(depth == 0 || depth > maxDepth) {}

    void complete(size_t index, uint32_t status, size_t transferred) {
        std::unique_lock lock(mutex_);
        if (stopping_ || index >= depth_) return;
        slots_[index] = {transferred, status, true};
        if (waiting_ == index) {
            lock.unlock();
            changed_.notify_one();
        }
    }

    Result wait(size_t index, uint32_t& status, size_t& transferred,
                std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        if (stopping_ || index >= depth_) return Result::stopped;
        auto& slot = slots_[index];
        // A completed request needs neither a clock read nor a wakeup.
        if (!slot.ready) {
            waiting_ = index;
            const bool signalled = changed_.wait_for(lock, timeout, [&] {
                return slot.ready || stopping_;
            });
            waiting_ = maxDepth;
            if (!signalled) return Result::timeout;
            if (stopping_) return Result::stopped;
        }
        status = slot.status;
        transferred = slot.transferred;
        slot.ready = false;
        return Result::ready;
    }

    bool stop() {
        {
            std::lock_guard lock(mutex_);
            if (stopping_) return false;
            stopping_ = true;
        }
        changed_.notify_all();
        return true;
    }

    bool stopping() const { return stopping_.load(); }

private:
    struct Slot {
        size_t transferred = 0;
        uint32_t status = 0;
        bool ready = false;
    };

    const size_t depth_;
    std::atomic<bool> stopping_;
    std::array<Slot, maxDepth> slots_{};
    size_t waiting_ = maxDepth;
    std::mutex mutex_;
    std::condition_variable changed_;
};

} // namespace horndis
