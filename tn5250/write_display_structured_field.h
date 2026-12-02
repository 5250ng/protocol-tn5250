// protocol-tn5250 - TN5250 protocol library
// Copyright (C) 2025-2026 Remi GASCOU (Podalirius)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>

namespace tn5250::protocol {

// The length includes its own two bytes, the class, the type, and field
// data. The WDSF order code precedes the field and is outside that length.
constexpr std::size_t writeDisplayStructuredFieldOrderSize(const uint8_t *order,
                                                            std::size_t available) {
    if (available < 5)
        return 0;
    const std::size_t length = (std::size_t(order[1]) << 8) | order[2];
    return length >= 4 && length <= 8191 && length < available ? 1 + length : 0;
}

} // namespace tn5250::protocol
