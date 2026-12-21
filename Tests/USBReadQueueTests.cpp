// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "USBReadQueue.hpp"

#include <array>
#include <cassert>
#include <condition_variable>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>

using namespace std::chrono_literals;
using horndis::USBReadQueue;
using Result = USBReadQueue::Result;

namespace {

void testSubmissionOrder() {
    USBReadQueue queue(3);
    uint32_t status = 0;
    size_t length = 42;
    queue.complete(2, 0xdeadbeef, 7);
    queue.complete(1, 0, 0);
    assert(queue.wait(0, status, length, 2ms) == Result::timeout);
    assert(status == 0 && length == 42);
    queue.complete(0, 0, 4096);
    assert(queue.wait(0, status, length, 0ms) == Result::ready);
    assert(status == 0 && length == 4096);
    assert(queue.wait(0, status, length, 0ms) == Result::timeout);
    queue.complete(0, 0, 512);
    assert(queue.wait(1, status, length, 0ms) == Result::ready);
    assert(status == 0 && length == 0);
    assert(queue.wait(2, status, length, 0ms) == Result::ready);
    assert(status == 0xdeadbeef && length == 7);
    assert(queue.wait(0, status, length, 0ms) == Result::ready);
    assert(status == 0 && length == 512);
}

void testCancellation() {
    auto queue = std::make_shared<USBReadQueue>(2);
    std::weak_ptr<USBReadQueue> old = queue;
    {
        auto lateCallback = [queue] { queue->complete(0, 0, 1024); };
        auto reader = std::async(std::launch::async, [queue] {
            uint32_t status = 0;
            size_t length = 0;
            return queue->wait(0, status, length, 5s);
        });
        queue->complete(1, 0, 100);
        assert(reader.wait_for(5ms) == std::future_status::timeout);
        assert(queue->stop());
        assert(!queue->stop() && queue->stopping());
        assert(reader.wait_for(1s) == std::future_status::ready);
        assert(reader.get() == Result::stopped);
        uint32_t status = 0;
        size_t length = 0;
        assert(queue->wait(1, status, length, 0ms) == Result::stopped);
        queue = std::make_shared<USBReadQueue>(2);
        lateCallback();
        assert(queue->wait(0, status, length, 0ms) == Result::timeout);
        assert(!queue->stopping());
    }
    assert(old.expired());
}

void testConcurrentReuse(size_t depth) {
    USBReadQueue queue(depth);
    std::array<size_t, USBReadQueue::maxDepth> buffers{};
    std::array<std::thread, USBReadQueue::maxDepth> callbacks;
    std::mutex mutex;
    std::condition_variable submitted;
    size_t consumed = 0;
    constexpr size_t rounds = 1024;
    for (size_t slot = 0; slot < depth; ++slot) {
        callbacks[slot] = std::thread([&, slot] {
            for (size_t i = slot; i < rounds * depth; i += depth) {
                // Do not refill a buffer until the reader releases it.
                if (i >= depth) {
                    std::unique_lock lock(mutex);
                    submitted.wait(lock, [&] { return consumed > i - depth; });
                }
                buffers[slot] = i;
                queue.complete(slot, 0, i + 1);
            }
        });
    }
    for (size_t i = 0; i < rounds * depth; ++i) {
        const auto slot = i % depth;
        uint32_t status = 0;
        size_t length = 0;
        assert(queue.wait(slot, status, length, 2s) == Result::ready);
        assert(status == 0 && length == i + 1 && buffers[slot] == i);
        {
            std::lock_guard lock(mutex);
            ++consumed;
        }
        submitted.notify_all();
    }
    for (size_t i = 0; i < depth; ++i) callbacks[i].join();
}

} // namespace

int main() {
    assert(USBReadQueue(0).stopping());
    assert(USBReadQueue(USBReadQueue::maxDepth + 1).stopping());
    testSubmissionOrder();
    testCancellation();
    for (size_t depth = 1; depth <= USBReadQueue::maxDepth; depth *= 2)
        testConcurrentReuse(depth);
    std::cout << "USB read queue tests passed\n";
}
