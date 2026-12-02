// 5250ng - A modern IBM TN5250 terminal emulator
// Copyright (C) 2025-2026 Remi GASCOU (Podalirius)
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

#include "order_sf_start_field.h"
#include "tn5250/start_field.h"

namespace tn5250::message::command::order {

/**
 * Unmarshal the order from a byte buffer.
 *
 * @param buffer Input bytes; must contain at least the order code and attributes.
 * @param error  Optional error string; set on failure.
 * @return bytes read on success; 0 on failure.
 */
uint32_t OrderSfStartField::unmarshal(const std::vector<uint8_t> &buffer, std::string *error) {
    if (buffer.empty() || buffer[0] != OrderCode::START_FIELD) {
        if (error)
            *error = "OrderSfStartField: invalid order code";
        return 0;
    }
    const auto header = protocol::readStartFieldHeader(buffer.data(), buffer.size());
    if (!header) {
        if (error)
            *error = "OrderSfStartField: incomplete order header";
        return 0;
    }

    code = OrderCode(buffer[0]);
    hasFormatWord = header->hasFormatWord;
    formatWord1 = hasFormatWord ? buffer[1] : 0;
    formatWord2 = hasFormatWord ? buffer[2] : 0;
    controlWords.clear();
    for (std::size_t offset = 3; offset < header->attributeOffset; offset += 2)
        controlWords.push_back((uint16_t(buffer[offset]) << 8) | buffer[offset + 1]);

    attributes = header->attribute;
    length = header->fieldLength;
    uint32_t read_bytes = static_cast<uint32_t>(header->size());
    // The logical field can be longer than the inline data. Leave the
    // next display order for its own parser.
    repeatedCharacter.clear();
    for (uint16_t i = 0; i < length && read_bytes < buffer.size(); ++i) {
        const uint8_t byte = buffer[read_bytes];
        if (byte < 0x20 && byte != 0x00 && byte != 0x1C) // null and DUP are field data
            break;
        repeatedCharacter.push_back(static_cast<char>(byte));
        ++read_bytes;
    }

    return read_bytes;
}

/**
 * Marshal the order to a byte buffer.
 *
 * @param error Optional error string; unused for now (reserved for future validation).
 * @return A vector containing the encoded order.
 */
std::vector<uint8_t> OrderSfStartField::marshal(std::string *error) const {
    std::vector<uint8_t> buffer;

    buffer.push_back(code.value);

    if (hasFormatWord) {
        buffer.push_back(formatWord1);
        buffer.push_back(formatWord2);
        for (const auto &controlWord : controlWords) {
            buffer.push_back(controlWord >> 8);
            buffer.push_back(controlWord & 0xFF);
        }
    }

    buffer.push_back(attributes);

    const uint16_t wireLength = length != 0 ? length : static_cast<uint16_t>(repeatedCharacter.size());
    buffer.push_back(static_cast<uint8_t>((wireLength >> 8) & 0xFF));
    buffer.push_back(static_cast<uint8_t>(wireLength & 0xFF));

    for (const auto &ch : repeatedCharacter) {
        buffer.push_back(static_cast<uint8_t>(ch));
    }

    return buffer;
}

/**
 * Write a human-readable representation of the order to an output stream.
 *
 * Example:
 *   <OrderSfStartField>
 *    │ formatWord1     : 0x01 (1)
 *    │ formatWord2     : 0x02 (2)
 *    │ controlWords    : [0x03, 0x04] (3, 4)
 *    │ attributes      : 0x02 (2)
 *    │ length          : 0x03 (3)
 *    │ repeatedCharacter : ["\u0080"]
 *    └───
 *
 * @param out    Output stream to write to.
 * @param indent Indentation level for pretty-printing.
 */
void OrderSfStartField::describe(std::ostream &out, int indent) const {
    std::string indentPrompt;
    indentPrompt.reserve(static_cast<size_t>(indent) * 3);
    for (int i = 0; i < std::max(0, indent); ++i) {
        indentPrompt += "  │ ";
    }

    out << indentPrompt << "<OrderSfStartField>\n";
    out << indentPrompt << "  │ code     : 0x"
        << utils::hex::to_hex_string_padded_2(OrderCode::START_FIELD)
        << " (" << OrderCode(OrderCode::START_FIELD).description() << ")"
        << "\n";
    out << indentPrompt << "  │ formatWord1     : 0x" << utils::hex::to_hex_string_padded_2(formatWord1) << " (" << utils::binary::to_binary_string_padded_8(formatWord1) << ")" << "\n";
    out << indentPrompt << "  │ formatWord2     : 0x" << utils::hex::to_hex_string_padded_2(formatWord2) << " (" << utils::binary::to_binary_string_padded_8(formatWord2) << ")" << "\n";
    out << indentPrompt << "  │ controlWords    : [";
    for (const auto &controlWord : controlWords) {
        out << "0x" << utils::hex::to_hex_string_padded_2(controlWord) << " (" << utils::binary::to_binary_string_padded_16(controlWord) << "), ";
    }
    out << "]\n";
    out << indentPrompt << "  │ attributes      : 0x" << utils::hex::to_hex_string_padded_2(attributes) << " (" << utils::binary::to_binary_string_padded_8(attributes) << ")" << "\n";
    out << indentPrompt << "  │ length          : 0x" << utils::hex::to_hex_string_padded_2(length >> 8) << utils::hex::to_hex_string_padded_2(length & 0xFF) << " (" << static_cast<int>(length) << ")" << "\n";
    out << indentPrompt << "  │ repeatedCharacter : [" << repeatedCharacter << "]" << "\n";
    out << indentPrompt << "  └───\n";
}

} // namespace tn5250::message::command::order
