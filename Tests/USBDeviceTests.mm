// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Explicit hardware test. Pause the installed service, leave Android USB
// tethering enabled, then run usb-device-tests --device as the console user.
// Only DHCPDISCOVER is sent. No lease is requested or applied to the Mac.
#import "USBTransport.hpp"
#import <Foundation/Foundation.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <string_view>
#include <thread>
#include <unistd.h>

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Bytes = std::span<const uint8_t>;
using horndis::RNDISUSBTransport;

constexpr size_t ethernetSize = 14;
constexpr size_t ipv4Size = 20;
constexpr size_t udpSize = 8;
constexpr size_t dhcpSize = 300;
constexpr std::array<uint8_t, 4> cookie{99, 130, 83, 99};
using Transaction = std::array<uint8_t, 4>;

uint16_t load16(Bytes bytes, size_t offset) {
    return (static_cast<uint16_t>(bytes[offset]) << 8) | bytes[offset + 1];
}

void store16(std::span<uint8_t> bytes, size_t offset, uint16_t value) {
    bytes[offset] = value >> 8;
    bytes[offset + 1] = value & 0xff;
}

std::vector<uint8_t> discover(Bytes address, const Transaction& xid) {
    std::vector<uint8_t> frame(ethernetSize + ipv4Size + udpSize + dhcpSize);
    std::fill_n(frame.begin(), 6, 0xff);
    std::copy(address.begin(), address.end(), frame.begin() + 6);
    store16(frame, 12, 0x0800);

    auto ip = std::span(frame).subspan(ethernetSize);
    ip[0] = 0x45;
    store16(ip, 2, ip.size());
    ip[8] = 64;
    ip[9] = 17;
    std::fill_n(ip.begin() + 16, 4, 0xff);
    uint32_t sum = 0;
    for (size_t i = 0; i < ipv4Size; i += 2) sum += load16(ip, i);
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    store16(ip, 10, static_cast<uint16_t>(~sum));

    auto udp = ip.subspan(ipv4Size);
    store16(udp, 0, 68);
    store16(udp, 2, 67);
    store16(udp, 4, udp.size()); // IPv4 permits the zero UDP checksum.
    auto dhcp = udp.subspan(udpSize);
    dhcp[0] = 1; // BOOTREQUEST
    dhcp[1] = 1;
    dhcp[2] = 6;
    std::copy(xid.begin(), xid.end(), dhcp.begin() + 4);
    dhcp[10] = 0x80; // Request a broadcast response.
    std::copy(address.begin(), address.end(), dhcp.begin() + 28);
    std::copy(cookie.begin(), cookie.end(), dhcp.begin() + 236);
    constexpr uint8_t options[] = {53, 1, 1, 55, 3, 1, 3, 6, 255};
    std::copy(std::begin(options), std::end(options), dhcp.begin() + 240);
    return frame;
}

bool matchesOffer(Bytes frame, Bytes address, const Transaction& xid) {
    if (frame.size() < ethernetSize + ipv4Size || load16(frame, 12) != 0x0800) return false;
    auto ip = frame.subspan(ethernetSize);
    const size_t header = (ip[0] & 0xf) * 4;
    const size_t length = load16(ip, 2);
    if ((ip[0] >> 4) != 4 || header < ipv4Size || length < header + udpSize ||
        length > ip.size() || ip[9] != 17 || (load16(ip, 6) & 0x3fff) != 0) return false;
    const auto udp = ip.first(length).subspan(header);
    const size_t udpLength = load16(udp, 4);
    if (load16(udp, 0) != 67 || load16(udp, 2) != 68 ||
        udpLength < udpSize + 240 || udpLength > udp.size()) return false;
    const auto dhcp = udp.first(udpLength).subspan(udpSize);
    if (dhcp[0] != 2 || dhcp[1] != 1 || dhcp[2] != 6 ||
        !std::equal(xid.begin(), xid.end(), dhcp.begin() + 4) ||
        !std::equal(address.begin(), address.end(), dhcp.begin() + 28) ||
        !std::equal(cookie.begin(), cookie.end(), dhcp.begin() + 236)) return false;
    for (size_t offset = 240; offset < dhcp.size();) {
        const auto tag = dhcp[offset++];
        if (tag == 0) continue;
        if (tag == 255 || offset == dhcp.size()) break;
        const auto count = dhcp[offset++];
        if (count > dhcp.size() - offset) break;
        if (tag == 53) return count == 1 && dhcp[offset] == 2;
        offset += count;
    }
    return false;
}

bool fail(const char* stage) {
    // Framework errors and raw frames may contain device-identifying data.
    std::cerr << "USB hardware test failed at " << stage << '\n';
    return false;
}

bool runSession(RNDISUSBTransport& usb, const horndis::USBDeviceInfo& device) {
    std::string error;
    std::vector<uint8_t> address;
    if (!usb.open(device, error)) return fail("claim (pause the installed service first)");
    if (!usb.initialize(address, error) || address.size() != 6) return fail("RNDIS initialization");
    if (usb.transmittedBytes() != 0 || usb.hasWriteError(error)) return fail("fresh session");
    Transaction xid;
    arc4random_buf(xid.data(), xid.size());
    const auto frame = discover(address, xid);
    uint64_t expected = 0;
    bool received = false;
    for (int attempt = 0; attempt < 3 && !received; ++attempt) {
        if (!usb.writeEthernetFrame(frame, error)) return fail("DHCP discovery");
        expected += frame.size();
        const auto deadline = Clock::now() + 2s;
        while (!received && Clock::now() < deadline) {
            Bytes reply;
            bool timedOut = false;
            if (usb.hasWriteError(error)) return fail("asynchronous completion");
            if (usb.readEthernetFrame(reply, timedOut, error)) {
                received = matchesOffer(reply, address, xid);
            } else if (!timedOut) {
                return fail("USB receive");
            }
        }
    }
    if (!received) return fail("matching DHCP offer");
    const auto deadline = Clock::now() + 1s;
    while (usb.transmittedBytes() < expected && !usb.hasWriteError(error) &&
           Clock::now() < deadline) std::this_thread::sleep_for(1ms);
    if (usb.transmittedBytes() != expected || usb.hasWriteError(error)) return fail("TX accounting");

    // Interrupt the input worker exactly as the pause path does.
    std::promise<void> started;
    auto ready = started.get_future();
    auto worker = std::async(std::launch::async, [&] {
        Bytes reply;
        std::string readError;
        const auto limit = Clock::now() + 3s;
        started.set_value();
        while (Clock::now() < limit) {
            bool timedOut = false;
            if (!usb.readEthernetFrame(reply, timedOut, readError) && !timedOut) return true;
        }
        return false;
    });
    ready.wait();
    std::this_thread::sleep_for(50ms);
    if (worker.wait_for(0ms) == std::future_status::ready) return fail("input before cancellation");
    const auto start = Clock::now();
    usb.cancel();
    const bool interrupted = worker.get();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
    if (!interrupted || elapsed >= 900ms) return fail("interrupting USB read");
    if (usb.writeEthernetFrame(frame, error)) return fail("write after cancellation");
    usb.close();
    if (usb.transmittedBytes() != expected || usb.hasWriteError(error)) return fail("final completion");
    std::cout << "Matched DHCP offer, confirmed " << expected << " Ethernet bytes, cancelled in "
              << elapsed.count() << " ms\n";
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || std::string_view(argv[1]) != "--device" || geteuid() == 0) {
        std::cerr << "Pause HoRNDIS, then run usb-device-tests --device without sudo.\n";
        return 2;
    }
    @autoreleasepool {
        const auto devices = RNDISUSBTransport::scan();
        const horndis::USBDeviceInfo* target = nullptr;
        for (const auto& device : devices) {
            if (device.protocol != horndis::USBNetworkProtocol::RNDIS) continue;
            if (target) {
                std::cerr << "Connect just one tethered RNDIS device.\n";
                return 2;
            }
            target = &device;
        }
        if (!target) {
            std::cerr << "No tethered RNDIS device found.\n";
            return 2;
        }
        RNDISUSBTransport usb;
        if (!runSession(usb, *target) || !runSession(usb, *target)) return 1;
        std::cout << "USB hardware test passed including reopen\n";
        return 0;
    }
}
