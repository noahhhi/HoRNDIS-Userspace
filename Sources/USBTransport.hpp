// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "RNDISProtocol.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace horndis {

enum class USBNetworkProtocol {
    RNDIS,
    CDC_ECM,
    CDC_NCM,
};

struct USBDeviceInfo {
    USBNetworkProtocol protocol = USBNetworkProtocol::RNDIS;
    uint32_t locationId = 0;
    uint16_t vendorId = 0;
    uint16_t productId = 0;
    uint8_t controlInterfaceNumber = 0;
    uint8_t dataInterfaceNumber = 0;
    std::string product;
    std::string serial;
    bool supported = false;
};

class RNDISUSBTransport {
public:
    RNDISUSBTransport();
    ~RNDISUSBTransport();
    RNDISUSBTransport(const RNDISUSBTransport&) = delete;
    RNDISUSBTransport& operator=(const RNDISUSBTransport&) = delete;

    static std::vector<USBDeviceInfo> scan();

    bool open(const USBDeviceInfo& device, std::string& error);
    bool initialize(std::vector<uint8_t>& deviceAddress, std::string& error);
    // The input view is valid until the next read or close. Writes copy into
    // an owned USB buffer before returning, even though completion is async.
    bool readEthernetFrame(std::span<const uint8_t>& frame, bool& timedOut, std::string& error);
    bool writeEthernetFrame(std::span<const uint8_t> frame, std::string& error);
    bool writeEthernetFrames(std::span<const rndis::Frame> frames, std::string& error);
    uint64_t transmittedBytes() const;
    bool hasWriteError(std::string& error) const;
    // May interrupt active I/O. Join all workers before close or reopening.
    void cancel();
    void close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    uint32_t nextRequestId_ = 1;
    std::vector<rndis::Frame> inputFrames_;
    size_t nextInputFrame_ = 0;

    bool submitRead(size_t slot, std::string& error);
    bool exchangeControl(const std::vector<uint8_t>& request,
                         std::vector<uint8_t>& response,
                         std::string& error);
};

const char* protocolName(USBNetworkProtocol protocol);

} // namespace horndis
