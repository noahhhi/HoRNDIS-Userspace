// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "BPFRecord.hpp"
#include <array>
#include <cassert>
#include <iostream>

int main() {
    using View = std::span<const uint8_t>;
    std::array<uint8_t, 256> buffer{};
    bpf_hdr header{};
    header.bh_hdrlen = sizeof(header) + 2;
    header.bh_caplen = header.bh_datalen = 61;
    const size_t raw = header.bh_hdrlen + header.bh_caplen;
    const size_t aligned = BPF_WORDALIGN(raw);
    std::memcpy(buffer.data(), &header, sizeof(header));
    std::memcpy(buffer.data() + aligned, &header, sizeof(header));
    auto records = View(buffer).first(aligned + raw);
    View frame;
    assert(horndis::takeBPFRecord(records, frame));
    assert(frame.size() == 61 && frame.data() == buffer.data() + header.bh_hdrlen);
    assert(horndis::takeBPFRecord(records, frame));
    assert(frame.data() == buffer.data() + aligned + header.bh_hdrlen);
    assert(records.empty());
    for (size_t length = 0; length < raw; ++length) {
        records = View(buffer).first(length);
        assert(!horndis::takeBPFRecord(records, frame) && frame.empty());
    }
    records = View(buffer).first(raw);
    ++header.bh_datalen;
    std::memcpy(buffer.data(), &header, sizeof(header));
    assert(!horndis::takeBPFRecord(records, frame));
    header.bh_hdrlen = 1;
    header.bh_datalen = header.bh_caplen;
    std::memcpy(buffer.data(), &header, sizeof(header));
    assert(!horndis::takeBPFRecord(records, frame));
    std::cout << "BPF batch and short read tests passed\n";
}
