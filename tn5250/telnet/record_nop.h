// 5250ng - A modern IBM TN5250 terminal emulator
// Copyright (C) 2025-2026 Remi GASCOU (Podalirius)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "tn5250/protocol_constants.h"
#include <cstddef>
#include <cstring>
#include <vector>

namespace tn5250::protocol {

// The reader records only undoubled IAC NOP pairs. For old peers that send
// bare IAC data (HIS 2000 before KB Q327297), keep the bytes if the GDS
// lengths already account for them at EOR. Otherwise apply Telnet semantics
// before attempting to repair a malformed GDS length.
template <typename Buffer>
void discardInterleavedNops(Buffer &record, const std::vector<std::size_t> &offsets) {
    if (offsets.empty())
        return;

    const auto *input = reinterpret_cast<const unsigned char *>(static_cast<const Buffer &>(record).data());
    const std::size_t size = record.size();
    constexpr std::size_t minimum = GDS_HEADER_SIZE;
    std::size_t pos = 0;
    while (size - pos >= minimum) {
        const std::size_t length = (std::size_t(input[pos]) << 8) | input[pos + 1];
        if (length < minimum || length > size - pos
            || input[pos + 2] != GDS_RECORD_TYPE_HI || input[pos + 3] != GDS_RECORD_TYPE_LO)
            break;
        pos += length;
    }
    if (pos == size)
        return;

    auto *bytes = record.data();
    std::size_t source = 0;
    std::size_t target = 0;
    for (const std::size_t offset : offsets) {
        const std::size_t length = offset - source;
        std::memmove(bytes + target, bytes + source, length);
        target += length;
        source = offset + 2;
    }
    std::memmove(bytes + target, bytes + source, size - source);
    record.resize(target + size - source);
}

} // namespace tn5250::protocol
