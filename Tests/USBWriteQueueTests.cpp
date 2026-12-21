// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "USBWriteQueue.hpp"

#include <cassert>
#include <future>
#include <iostream>
#include <memory>

using namespace std::chrono_literals;
using horndis::USBWriteQueue;

namespace {

static_assert(USBWriteQueue::depth == 8);

void fill(USBWriteQueue& queue) {
    std::string error;
    for (size_t i = 0; i < USBWriteQueue::depth; ++i) {
        assert(queue.reserve(100 + i, 144 + i, error) == i);
    }
    assert(queue.transmittedBytes() == 0);
}

void testBackpressureAndAccounting() {
    USBWriteQueue queue;
    fill(queue);
    std::string error;
    auto producer = std::async(std::launch::async, [&] { return queue.reserve(600, 644, error); });
    assert(producer.wait_for(5ms) == std::future_status::timeout);
    queue.complete(5, 0, 149, false);
    assert(producer.get() == 5);
    assert(queue.transmittedBytes() == 105);
    for (size_t i = 0; i < USBWriteQueue::depth; ++i) {
        queue.complete(i, 0, i == 5 ? 644 : 144 + i, false);
    }
    queue.stop();
    queue.drain(0ms);
    assert(!queue.hasError(error));
    assert(queue.transmittedBytes() == 828 + 600);
}

void testStopWakesProducer() {
    USBWriteQueue queue;
    fill(queue);
    std::string error;
    auto producer = std::async(std::launch::async, [&] { return queue.reserve(1, 45, error); });
    assert(producer.wait_for(5ms) == std::future_status::timeout);
    assert(queue.stop());
    assert(!queue.stop());
    assert(producer.wait_for(1s) == std::future_status::ready);
    assert(!producer.get());
    for (size_t i = 0; i < USBWriteQueue::depth; ++i) {
        queue.complete(i, 1, 0, true);
    }
    queue.drain(0ms);
    assert(!queue.hasError(error));
    assert(queue.transmittedBytes() == 0);
}

void testErrorWakesProducer() {
    USBWriteQueue queue;
    fill(queue);
    std::string error;
    auto producer = std::async(std::launch::async, [&] { return queue.reserve(1, 45, error); });
    assert(producer.wait_for(5ms) == std::future_status::timeout);
    queue.complete(0, 42, 0, false);
    assert(producer.wait_for(1s) == std::future_status::ready);
    assert(!producer.get() && error.find("2a") != std::string::npos);
    const auto firstError = error;
    queue.stop();
    for (size_t i = 1; i < USBWriteQueue::depth; ++i) {
        queue.complete(i, 0, 1, false);
    }
    queue.drain(0ms);
    assert(queue.hasError(error) && error == firstError);
    assert(queue.transmittedBytes() == 0);
}

void testLastRequestError() {
    USBWriteQueue queue;
    std::string error;
    auto first = queue.reserve(60, 104, error);
    auto last = queue.reserve(80, 124, error);
    assert(first && last);
    queue.complete(*first, 0, 104, false);
    queue.complete(*last, 0, 123, false);
    // No subsequent frame needed to surface an asynchronous failure.
    assert(queue.hasError(error) && error.find("partially") != std::string::npos);
    assert(queue.transmittedBytes() == 60);
    assert(!queue.reserve(10, 54, error));
    queue.stop();
    queue.drain(0ms);
    assert(queue.hasError(error));

    USBWriteQueue disconnected;
    auto request = disconnected.reserve(10, 54, error);
    assert(request);
    disconnected.complete(*request, 0x1234, 54, false);
    assert(disconnected.hasError(error) && error.find("1234") != std::string::npos);
    assert(disconnected.transmittedBytes() == 0);

    USBWriteQueue rejected;
    auto slot = rejected.reserve(10, 54, error);
    assert(slot);
    rejected.reject(*slot, "enqueue failed");
    rejected.drain(0ms);
    assert(rejected.hasError(error) && error == "enqueue failed");
    assert(rejected.transmittedBytes() == 0);
}

void testMissingAndLateCompletion() {
    std::string error;
    USBWriteQueue blocked;
    fill(blocked);
    assert(!blocked.reserve(1, 45, error, 2ms));
    assert(blocked.hasError(error) && error.find("timed out") != std::string::npos);

    auto session = std::make_shared<USBWriteQueue>();
    auto slot = session->reserve(10, 54, error);
    assert(slot);
    std::weak_ptr<USBWriteQueue> oldSession = session;
    {
        auto complete = [session, slot] { session->complete(*slot, 0, 54, false); };
        session->stop();
        session->drain(2ms);
        assert(session->hasError(error) && error.find("draining") != std::string::npos);
        session = std::make_shared<USBWriteQueue>();
        complete();
        assert(session->transmittedBytes() == 0 && !session->hasError(error));
    }
    assert(oldSession.expired());
}

} // namespace

int main() {
    testBackpressureAndAccounting();
    testStopWakesProducer();
    testErrorWakesProducer();
    testLastRequestError();
    testMissingAndLateCompletion();
    std::cout << "USB write queue tests passed\n";
}
