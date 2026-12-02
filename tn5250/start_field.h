// 5250ng - A modern IBM TN5250 terminal emulator
// Copyright (C) 2025-2026 Remi GASCOU (Podalirius)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace tn5250::protocol {

struct StartFieldHeader {
    std::size_t attributeOffset;
    uint8_t attribute;
    uint16_t fieldLength;
    bool hasFormatWord;

    std::size_t size() const { return attributeOffset + 3; }
};

// IBM SA21-9247-6 §2-138: the attribute follows optional two-byte FFW
// and FCW pairs. The field length counts screen cells, not order bytes.
inline std::optional<StartFieldHeader> readStartFieldHeader(const uint8_t *order, std::size_t available) {
    constexpr auto isAttribute = [](uint8_t byte) { return (byte & 0xE0) == 0x20; };
    if (available < 4)
        return std::nullopt;

    const bool hasFormatWord = !isAttribute(order[1]);
    std::size_t offset = hasFormatWord ? 3 : 1;
    while (available - offset >= 3 && !isAttribute(order[offset]))
        offset += 2;
    if (available - offset < 3)
        return std::nullopt;

    const auto length = static_cast<uint16_t>((uint16_t(order[offset + 1]) << 8) | order[offset + 2]);
    return StartFieldHeader{offset, order[offset], length, hasFormatWord};
}

} // namespace tn5250::protocol
