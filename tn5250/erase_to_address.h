// 5250ng - A modern IBM TN5250 terminal emulator
// Copyright (C) 2025-2026 Remi GASCOU (Podalirius)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>

namespace tn5250::protocol {

// IBM SC30-3533-04 §15.6.8: opcode, row, column, then the length
// byte and 1–4 attribute types. The length includes itself.
inline std::size_t eraseToAddressOrderSize(const uint8_t *order, std::size_t available) {
    constexpr std::size_t lengthOffset = 3;
    if (available <= lengthOffset)
        return 0;
    const std::size_t length = order[lengthOffset];
    if (length < 2 || length > 5 || length > available - lengthOffset)
        return 0;
    return lengthOffset + length;
}

} // namespace tn5250::protocol
