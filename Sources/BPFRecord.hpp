// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include <sys/types.h>
#include <sys/time.h>
#include <net/bpf.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace horndis {

// The last record may omit trailing alignment padding. Never expose spare
// space from the backing buffer, even after a short read.
inline bool takeBPFRecord(std::span<const uint8_t>& records, std::span<const uint8_t>& frame) {
    frame = {};
    bpf_hdr header{};
    constexpr size_t fields = offsetof(bpf_hdr, bh_hdrlen) + sizeof(header.bh_hdrlen);
    if (records.size() < fields) return false;
    std::memcpy(&header, records.data(), fields);
    const size_t offset = header.bh_hdrlen;
    const size_t length = header.bh_caplen;
    if (offset < fields || offset > records.size() ||
        length == 0 || length > records.size() - offset || length != header.bh_datalen) {
        return false;
    }
    frame = records.subspan(offset, length);
    const size_t next = BPF_WORDALIGN(offset + length);
    records = next < records.size() ? records.subspan(next) : std::span<const uint8_t>{};
    return true;
}

} // namespace horndis
