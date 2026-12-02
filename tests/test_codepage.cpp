#include "tn5250/codepage/codepage.h"

#include <cassert>

using tn5250::codepage::CodePage;

int main() {
    using ID = CodePage::ID;
    struct Mapping {
        ID page;
        uint8_t byte;
        char32_t character;
    };
    // Reference points from IBM's Java mappings and the IBM-supplied ICU tables.
    const Mapping anchors[] = {
        {ID::CP037, 0xAD, 0x00DD}, {ID::CP037, 0xBA, 0x005B},
        {ID::CP273, 0x7B, 0x0023}, {ID::CP273, 0x5B, 0x0024},
        {ID::CP277, 0x9C, 0x007B}, {ID::CP278, 0xEC, 0x0040},
        {ID::CP280, 0xE0, 0x00E7}, {ID::CP284, 0x7B, 0x00D1},
        {ID::CP285, 0xB1, 0x005B}, {ID::CP297, 0x44, 0x0040},
        {ID::CP500, 0xBA, 0x00AC}, {ID::CP870, 0x44, 0x0163},
        {ID::CP420, 0x9D, 0xFECC}, {ID::CP424, 0x71, 0x05EA},
        {ID::CP838, 0x42, 0x0E01},
    };
    for (const Mapping &anchor : anchors) {
        const CodePage page(anchor.page);
        assert(page.toUnicode(anchor.byte) == anchor.character);
        assert(page.fromUnicode(anchor.character) == anchor.byte);
    }

    for (const ID id : CodePage::supportedCodePages()) {
        const CodePage page(id);
        assert(page.fromUnicode(U'\0') == 0x00);
        assert(page.fromUnicode(U'\uFFFD') == 0x40);
        assert(page.fromUnicode(U'\U0001F600') == 0x40);
        for (int byte = 0; byte < 0x40; ++byte) {
            assert(page.toUnicode(static_cast<uint8_t>(byte)) == static_cast<char32_t>(byte));
        }
        for (char32_t character = 1; character <= 0xFFFF; ++character) {
            assert(page.fromUnicode(character) >= 0x40);
        }
        for (int byte = 0x40; byte < 256; ++byte) {
            const char32_t character = page.toUnicode(static_cast<uint8_t>(byte));
            if (character != U'\uFFFD') {
                assert(page.toUnicode(page.fromUnicode(character)) == character);
            }
        }
    }

    const CodePage thai(ID::CP838);
    assert(thai.fromUnicode(U'\u0E48') == 0xED);
    assert(thai.fromUnicode(U'\u0E49') == 0xEE);
    assert(thai.fromUnicode(U'\u0E4A') == 0xEF);
    assert(thai.fromUnicode(U'\u0E4B') == 0xFA);
    assert(thai.fromUnicode(U'\u0E4C') == 0xFB);

    const CodePage english(ID::CP037);
    const std::vector<uint8_t> expected{0xC1, 0xAD, 0xBA, 0x40};
    assert(english.fromUnicodeString(u8"A\u00DD[\U0001F600") == expected);
}
