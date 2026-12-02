// protocol-tn5250 - Standalone TN5250 protocol library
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

#include "codepage.h"

namespace tn5250::codepage {

#include "codepage_tables.inc"

CodePage::CodePage(ID id) : m_id(id) {
    m_toUnicode.fill(0x0000);
    for (int i = 0; i < 0x40; ++i) {
        m_toUnicode[i] = static_cast<uint16_t>(i);
    }

    switch (id) {
    case ID::CP037: loadGraphicRange(kCP037); break;
    case ID::CP273: loadGraphicRange(kCP273); break;
    case ID::CP277: loadGraphicRange(kCP277); break;
    case ID::CP278: loadGraphicRange(kCP278); break;
    case ID::CP280: loadGraphicRange(kCP280); break;
    case ID::CP284: loadGraphicRange(kCP284); break;
    case ID::CP285: loadGraphicRange(kCP285); break;
    case ID::CP297: loadGraphicRange(kCP297); break;
    case ID::CP500: loadGraphicRange(kCP500); break;
    case ID::CP870: loadGraphicRange(kCP870); break;
    case ID::CP420: loadGraphicRange(kCP420); break;
    case ID::CP424: loadGraphicRange(kCP424); break;
    case ID::CP838: loadGraphicRange(kCP838); break;
    }
}

std::string CodePage::name() const { return codepageName(m_id); }

std::string CodePage::codepageName(ID id) {
    switch (id) {
    case ID::CP037: return "037 - US/Canada";
    case ID::CP273: return "273 - Germany/Austria";
    case ID::CP277: return "277 - Denmark/Norway";
    case ID::CP278: return "278 - Finland/Sweden";
    case ID::CP280: return "280 - Italy";
    case ID::CP284: return "284 - Spain/Latin America";
    case ID::CP285: return "285 - UK";
    case ID::CP297: return "297 - France";
    case ID::CP500: return "500 - International";
    case ID::CP870: return "870 - Eastern Europe (Latin-2)";
    case ID::CP420: return "420 - Arabic";
    case ID::CP424: return "424 - Hebrew";
    case ID::CP838: return "838 - Thai";
    }
    return "Unknown";
}

std::vector<CodePage::ID> CodePage::supportedCodePages() {
    return {
        ID::CP037, ID::CP273, ID::CP277, ID::CP278,
        ID::CP280, ID::CP284, ID::CP285, ID::CP297, ID::CP500,
        ID::CP870, ID::CP420, ID::CP424, ID::CP838
    };
}

char32_t CodePage::toUnicode(uint8_t ebcdic) const {
    uint16_t u = m_toUnicode[ebcdic];
    if (u == 0 && ebcdic != 0) return U'\xFFFD';
    return static_cast<char32_t>(u);
}

uint8_t CodePage::fromUnicode(char32_t ch) const {
    if (!m_reverseBuilt) buildReverseTable();
    if (ch > 0xFFFF) return 0x40;
    uint16_t code = static_cast<uint16_t>(ch);
    uint8_t result = m_fromUnicodeTable[code];
    return (result != 0 || code == 0) ? result : 0x40;
}

std::vector<uint8_t> CodePage::fromUnicodeString(const std::string &utf8) const {
    // Simple UTF-8 decoder + EBCDIC conversion
    std::vector<uint8_t> result;
    result.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        char32_t cp;
        uint8_t c = static_cast<uint8_t>(utf8[i]);
        if (c < 0x80) {
            cp = c;
            i += 1;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            if (i + 1 < utf8.size()) cp = (cp << 6) | (static_cast<uint8_t>(utf8[i+1]) & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            if (i + 1 < utf8.size()) cp = (cp << 6) | (static_cast<uint8_t>(utf8[i+1]) & 0x3F);
            if (i + 2 < utf8.size()) cp = (cp << 6) | (static_cast<uint8_t>(utf8[i+2]) & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            if (i + 1 < utf8.size()) cp = (cp << 6) | (static_cast<uint8_t>(utf8[i+1]) & 0x3F);
            if (i + 2 < utf8.size()) cp = (cp << 6) | (static_cast<uint8_t>(utf8[i+2]) & 0x3F);
            if (i + 3 < utf8.size()) cp = (cp << 6) | (static_cast<uint8_t>(utf8[i+3]) & 0x3F);
            i += 4;
        } else {
            cp = 0xFFFD;
            i += 1;
        }
        result.push_back(fromUnicode(cp));
    }
    return result;
}

void CodePage::buildReverseTable() const {
    m_fromUnicodeTable.fill(0x00);
    // Control bytes are protocol orders. Only NUL may encode below 0x40.
    for (int i = 0x40; i < 256; ++i) {
        const uint16_t character = m_toUnicode[i];
        if (character != 0) {
            m_fromUnicodeTable[character] = static_cast<uint8_t>(i);
        }
    }
    if (m_id == ID::CP838) {
        for (const auto &preferred : kCP838Preferred) {
            m_fromUnicodeTable[preferred[0]] = static_cast<uint8_t>(preferred[1]);
        }
    }
    m_reverseBuilt = true;
}

void CodePage::loadGraphicRange(const uint16_t *table) {
    for (int i = 0; i < 192; ++i) {
        m_toUnicode[0x40 + i] = table[i];
    }
}

} // namespace tn5250::codepage
