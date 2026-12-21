// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "InterfaceSelection.hpp"

namespace horndis {

class VirtualEthernet {
public:
    VirtualEthernet();
    ~VirtualEthernet();
    VirtualEthernet(const VirtualEthernet&) = delete;
    VirtualEthernet& operator=(const VirtualEthernet&) = delete;

    bool open(const std::string& hostInterface,
              const std::string& transportInterface,
              std::string& error);
    bool adoptDescriptor(int descriptor,
                         const std::string& hostInterface,
                         const std::string& transportInterface,
                         std::string& error);
    bool refreshDHCP(std::string& error);
    bool suspendNetwork(std::string& error);
    bool flush(std::string& error);
    void interruptRead();
    // Borrowed until the next read, flush, or close.
    bool readFrame(std::span<const uint8_t>& frame, bool& timedOut, std::string& error);
    bool hasBufferedFrames() const { return !pendingRecords_.empty(); }
    bool writeFrame(std::span<const uint8_t> frame, std::string& error);
    void close();

    const std::string& hostInterface() const { return hostInterface_; }
    const std::string& transportInterface() const { return transportInterface_; }
    int descriptor() const { return bpf_; }

private:
    int bpf_ = -1;
    int wake_[2] = {-1, -1};
    std::string hostInterface_;
    std::string memberInterface_;
    std::string transportInterface_;
    std::vector<uint8_t> readBuffer_;
    std::span<const uint8_t> pendingRecords_;
    bool ownsInterfaces_ = false;

    bool createPair(const EthernetInterfacePair& pair, std::string& error);
    bool syncBridgeMember(bool attach, std::string& error);
};

} // namespace horndis
