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

#include "decoder.h"
#include "tn5250/erase_to_address.h"
#include "tn5250/start_field.h"
#include "tn5250/write_display_structured_field.h"
#include "tn5250/protocol_constants.h"

#include <algorithm>
#include <cstdio>

namespace tn5250::client {

Decoder::Decoder(const DecoderCallbacks &callbacks)
    : m_state(ParserState::WaitingForCommand), m_callbacks(callbacks) {}

void Decoder::parseData(const std::vector<uint8_t> &data) {
    m_buffer.insert(m_buffer.end(), data.begin(), data.end());

    using namespace tn5250::protocol;
    while (!m_inputPaused) {
        if (static_cast<int>(m_buffer.size()) < GDS_MIN_RECORD_LEN) break;

        const uint8_t b0 = m_buffer[0];
        const uint8_t b1 = m_buffer[1];
        const int recLen = (static_cast<int>(b0) << 8) | static_cast<int>(b1);

        if (recLen < GDS_MIN_RECORD_LEN || recLen > GDS_MAX_RECORD_LEN) {
            m_buffer.erase(m_buffer.begin());
            continue;
        }
        if (static_cast<int>(m_buffer.size()) < recLen) break;

        std::vector<uint8_t> rec(m_buffer.begin(), m_buffer.begin() + recLen);
        m_buffer.erase(m_buffer.begin(), m_buffer.begin() + recLen);

        if (static_cast<int>(rec.size()) < 7) {
            if (m_callbacks.onParseError) m_callbacks.onParseError("TN5250: record too short");
            continue;
        }

        const uint8_t r2 = rec[2];
        const uint8_t r3 = rec[3];
        if (!(r2 == GDS_RECORD_TYPE_HI && r3 == GDS_RECORD_TYPE_LO)) {
            if (m_callbacks.onRawScreenData) m_callbacks.onRawScreenData(rec);
            if (m_callbacks.onRecordComplete) m_callbacks.onRecordComplete();
            continue;
        }

        const int varHdrStart = 6;
        const int varLen = rec[varHdrStart];
        // The variable header length counts its own byte (RFC 1205: 4 =
        // length + flags(2) + opcode), so a record without data is exactly
        // varHdrStart + varLen bytes long (Save Screen, Invite, ...).
        if (static_cast<int>(rec.size()) < varHdrStart + varLen) {
            if (m_callbacks.onParseError) m_callbacks.onParseError("TN5250: incomplete variable header");
            continue;
        }
        if (varLen < 4) {
            if (m_callbacks.onParseError) m_callbacks.onParseError("TN5250: variable header too short");
            continue;
        }

        [[maybe_unused]] const uint8_t flagsHi = rec[varHdrStart + 1];
        [[maybe_unused]] const uint8_t flagsLo = rec[varHdrStart + 2];
        const uint8_t opcode = rec[varHdrStart + 3];

        const int payloadStart = varHdrStart + varLen;
        int payloadLen = static_cast<int>(rec.size()) - payloadStart;
        if (payloadLen < 0) payloadLen = 0;
        std::vector<uint8_t> payload(rec.begin() + payloadStart, rec.begin() + payloadStart + payloadLen);

        if (opcode == GDS_OPCODE_SAVE_SCREEN) {
            if (m_callbacks.onSaveScreen) m_callbacks.onSaveScreen();
            // Fall through to process payload commands (e.g. Clear Unit, Write To Display)
            // which may unlock the keyboard or update the screen.
        }
        if (opcode == GDS_OPCODE_INVITE) {
            if (m_callbacks.onInvite) m_callbacks.onInvite();
        } else if (opcode == GDS_OPCODE_CANCEL_INVITE) {
            if (m_callbacks.onCancelInvite) m_callbacks.onCancelInvite();
        } else if (opcode == GDS_OPCODE_MSG_LIGHT_ON) {
            if (m_callbacks.onMessageLightOn) m_callbacks.onMessageLightOn();
        } else if (opcode == GDS_OPCODE_MSG_LIGHT_OFF) {
            if (m_callbacks.onMessageLightOff) m_callbacks.onMessageLightOff();
        } else if (opcode == GDS_OPCODE_OUTPUT_ONLY || opcode == GDS_OPCODE_PUT_GET ||
                   opcode == GDS_OPCODE_RESTORE || opcode == GDS_OPCODE_SAVE_SCREEN ||
                   opcode == GDS_OPCODE_READ_IMMEDIATE || opcode == GDS_OPCODE_READ_SCREEN) {
            bool needsRecordCompletion = true;
            for (int i = 0; i < static_cast<int>(payload.size());) {
                uint8_t ch = payload[i];
                if (ch == ESC) {
                    if (i + 1 >= static_cast<int>(payload.size())) break;
                    uint8_t cc = payload[i + 1];

                    if (cc == CC_CLEAR_UNIT) {
                        if (m_callbacks.onClearScreen) m_callbacks.onClearScreen();
                        i += 2; continue;
                    }
                    if (cc == CC_CLEAR_UNIT_ALTERNATE) {
                        if (m_callbacks.onClearScreenAlternate) m_callbacks.onClearScreenAlternate();
                        i += 2; continue;
                    }
                    if (cc == CC_WRITE_ERROR_CODE) {
                        int j = i + 2;
                        std::vector<uint8_t> errData;
                        while (j < static_cast<int>(payload.size())) {
                            if (payload[j] == ESC) break;
                            errData.push_back(payload[j]);
                            j++;
                        }
                        if (m_callbacks.onWriteErrorCode) m_callbacks.onWriteErrorCode(errData);
                        i = j; continue;
                    }
                    if (cc == CC_ROLL) {
                        if (i + 4 >= static_cast<int>(payload.size())) {
                            if (m_callbacks.onParseError)
                                m_callbacks.onParseError("TN5250: missing Roll operands");
                            break;
                        }
                        const uint8_t direction = payload[i + 2];
                        const uint8_t topRow = payload[i + 3];
                        const uint8_t bottomRow = payload[i + 4];
                        if (topRow == 0 || bottomRow < topRow) {
                            if (m_callbacks.onParseError)
                                m_callbacks.onParseError("TN5250: invalid Roll row range");
                        } else if (m_callbacks.onRoll) {
                            m_callbacks.onRoll(topRow - 1, bottomRow - 1, direction & 0x1F,
                                               (direction & 0x80) == 0);
                        }
                        i += 5;
                        continue;
                    }
                    if (cc == CC_WRITE_ERROR_CODE_TO_WINDOW) {
                        int j = i + 2;
                        std::vector<uint8_t> errData;
                        while (j < static_cast<int>(payload.size())) {
                            if (payload[j] == ESC) break;
                            errData.push_back(payload[j]);
                            j++;
                        }
                        if (m_callbacks.onWriteErrorCode) m_callbacks.onWriteErrorCode(errData);
                        i = j; continue;
                    }
                    if (cc == CC_CLEAR_FORMAT_TABLE) {
                        if (m_callbacks.onClearFormatTable) m_callbacks.onClearFormatTable();
                        i += 2; continue;
                    }
                    if (cc == CC_READ_INPUT_FIELDS || cc == CC_READ_MDT_FIELDS ||
                        cc == CC_READ_MDT_FIELDS_ALT) {
                        if (i + 3 >= static_cast<int>(payload.size())) {
                            if (m_callbacks.onParseError)
                                m_callbacks.onParseError("TN5250: missing Read Fields control characters");
                            break;
                        }
                        if (m_callbacks.onCommandReceived)
                            m_callbacks.onCommandReceived(static_cast<TN5250Command>(cc),
                                                          {payload[i + 2], payload[i + 3]});
                        i += 4; continue;
                    }
                    // Read Immediate, Read Modified Immediate Alternate and the
                    // Read Screen family carry no CC1/CC2: the next command
                    // starts right after the command code.
                    if (cc == CC_READ_IMMEDIATE) {
                        if (m_callbacks.onCommandReceived)
                            m_callbacks.onCommandReceived(TN5250Command::READ_IMMEDIATE, {});
                        i += 2; continue;
                    }
                    if (cc == CC_READ_MODIFIED_IMMEDIATE_ALT) {
                        if (m_callbacks.onCommandReceived)
                            m_callbacks.onCommandReceived(TN5250Command::READ_MODIFIED_IMMEDIATE_ALT, {});
                        i += 2; continue;
                    }
                    if (cc == CC_READ_SCREEN || cc == CC_READ_SCREEN_EXT_ATTR ||
                        cc == CC_READ_SCREEN_TO_PRINT || cc == CC_READ_SCREEN_TO_PRINT_EXT_ATTR) {
                        bool includeAttrs = (cc == CC_READ_SCREEN_EXT_ATTR ||
                                             cc == CC_READ_SCREEN_TO_PRINT_EXT_ATTR);
                        if (m_callbacks.onReadScreen) m_callbacks.onReadScreen(includeAttrs);
                        i += 2; continue;
                    }
                    if (cc == CC_WRITE_STRUCTURED_FIELD) {
                        // RFC 1205 §12.5.1: a WSF stream contains one or more
                        // structured fields, each prefixed with a big-endian
                        // 2-byte length covering the entire SF (length + class
                        // + type + data). SF data is binary and may contain
                        // 0x04 bytes, so we must not use ESC as a terminator.
                        // Walk every SF using its length, stop at the next ESC
                        // (start of another command) or end of payload, and
                        // hand the raw SF bytes to the caller.
                        int j = i + 2;
                        const int wsfStart = j;
                        bool malformed = false;
                        while (j + 1 < static_cast<int>(payload.size())) {
                            const int sfLen = (static_cast<int>(payload[j]) << 8) |
                                              static_cast<int>(payload[j + 1]);
                            if (payload[j] == ESC) {
                                // 0x04 can also be the length high byte. A following
                                // error message can start with EBCDIC R (0xD9), so
                                // check the field type as well for those commands.
                                if (j + 3 >= static_cast<int>(payload.size()) ||
                                    payload[j + 2] != SF_CLASS_5250)
                                    break;
                                const uint8_t type = payload[j + 3];
                                const bool errorCommand = payload[j + 1] == CC_WRITE_ERROR_CODE ||
                                                          payload[j + 1] == CC_WRITE_ERROR_CODE_TO_WINDOW;
                                // IBM 5494 Functions Reference, Table 15-43.
                                const bool knownType = (type >= 0x30 && type <= 0x3B) ||
                                                       type == 0x3F || type == 0x70 || type == 0x72;
                                if (errorCommand && (!knownType || j + sfLen > static_cast<int>(payload.size())))
                                    break;
                            }
                            if (sfLen < 4 || j + sfLen > static_cast<int>(payload.size())) {
                                if (m_callbacks.onParseError)
                                    m_callbacks.onParseError("TN5250: WSF structured-field length out of range");
                                malformed = true;
                                break;
                            }
                            j += sfLen;
                        }
                        if (m_callbacks.onWriteStructuredField) {
                            std::vector<uint8_t> sfData(payload.begin() + wsfStart,
                                                        payload.begin() + j);
                            m_callbacks.onWriteStructuredField(sfData);
                        }
                        i = malformed ? static_cast<int>(payload.size()) : j;
                        continue;
                    }
                    if (cc == CC_WRITE_TO_DISPLAY) {
                        if (i + 3 >= static_cast<int>(payload.size())) break;
                        std::vector<uint8_t> display;
                        uint8_t ctrl1 = payload[i + 2];
                        uint8_t ctrl2 = payload[i + 3];
                        if (m_callbacks.onControlCharacters) m_callbacks.onControlCharacters(ctrl1, ctrl2);
                        if (ctrl2 & 0x08) {
                            if (m_callbacks.onKeyboardUnlock) m_callbacks.onKeyboardUnlock();
                        }
                        int j = i + 4;
                        while (j < static_cast<int>(payload.size())) {
                            uint8_t ob = payload[j];
                            if (ob == ESC) break;
                            if (ob == SOH) {
                                if (j + 1 >= static_cast<int>(payload.size())) { j = payload.size(); break; }
                                uint8_t sohLen = payload[j + 1];
                                if (sohLen >= 4) {
                                    uint8_t errorRow = (j + 5 < static_cast<int>(payload.size())) ? payload[j + 5] : 0;
                                    uint8_t ckm1 = (sohLen >= 5 && j + 6 < static_cast<int>(payload.size())) ? payload[j + 6] : 0;
                                    uint8_t ckm2 = (sohLen >= 6 && j + 7 < static_cast<int>(payload.size())) ? payload[j + 7] : 0;
                                    uint8_t ckm3 = (sohLen >= 7 && j + 8 < static_cast<int>(payload.size())) ? payload[j + 8] : 0;
                                    if (m_callbacks.onSoh) m_callbacks.onSoh(errorRow, ckm1, ckm2, ckm3);
                                }
                                j += 2 + sohLen;
                                if (j > static_cast<int>(payload.size())) j = payload.size();
                                continue;
                            }
                            if (ob == ORDER_SBA || ob == ORDER_IC || ob == ORDER_MC) {
                                int n = std::min(3, static_cast<int>(payload.size()) - j);
                                display.insert(display.end(), payload.begin() + j, payload.begin() + j + n);
                                j += n; continue;
                            }
                            if (ob == ORDER_RA) {
                                int n = std::min(4, static_cast<int>(payload.size()) - j);
                                display.insert(display.end(), payload.begin() + j, payload.begin() + j + n);
                                j += n; continue;
                            }
                            if (ob == ORDER_WEA) {
                                constexpr int orderSize = 3;
                                if (static_cast<int>(payload.size()) - j < orderSize) {
                                    if (m_callbacks.onParseError)
                                        m_callbacks.onParseError("TN5250: incomplete Write Extended Attribute order");
                                    j = payload.size();
                                    break;
                                }
                                display.insert(display.end(), payload.begin() + j, payload.begin() + j + orderSize);
                                j += orderSize;
                                continue;
                            }
                            if (ob == ORDER_EA) {
                                const auto size = eraseToAddressOrderSize(payload.data() + j, payload.size() - j);
                                if (size == 0) {
                                    if (m_callbacks.onParseError)
                                        m_callbacks.onParseError("TN5250: invalid Erase to Address length");
                                    j = payload.size();
                                    break;
                                }
                                const int end = j + static_cast<int>(size);
                                display.insert(display.end(), payload.begin() + j, payload.begin() + end);
                                j = end;
                                continue;
                            }
                            if (ob == ORDER_TD) {
                                const int remaining = static_cast<int>(payload.size()) - j;
                                const int size = remaining >= 3
                                    ? 3 + ((payload[j + 1] << 8) | payload[j + 2]) : 0;
                                if (size == 0 || size > remaining) {
                                    if (m_callbacks.onParseError)
                                        m_callbacks.onParseError("TN5250: invalid Transparent Data length");
                                    j = payload.size();
                                    break;
                                }
                                display.insert(display.end(), payload.begin() + j, payload.begin() + j + size);
                                j += size;
                                continue;
                            }
                            if (ob == ORDER_WDSF) {
                                const auto size = writeDisplayStructuredFieldOrderSize(payload.data() + j,
                                                                                      payload.size() - j);
                                if (size == 0) {
                                    if (m_callbacks.onParseError)
                                        m_callbacks.onParseError("TN5250: invalid Write to Display Structured Field length");
                                    j = payload.size();
                                    break;
                                }
                                const int end = j + static_cast<int>(size);
                                display.insert(display.end(), payload.begin() + j, payload.begin() + end);
                                j = end;
                                continue;
                            }
                            if (ob == STRPCCMD_TRIGGER &&
                                j + STRPCCMD_MARKER_LEN <= static_cast<int>(payload.size()) &&
                                std::equal(STRPCCMD_SIGNATURE,
                                           STRPCCMD_SIGNATURE + sizeof(STRPCCMD_SIGNATURE),
                                           payload.begin() + j + 1)) {
                                // STRPCCMD marker: 0x80 trigger + 9-byte PCO
                                // signature, followed by a 1-byte wait flag and
                                // up to 123 EBCDIC command bytes per
                                // SA21-9247-6 §15.7. Reading the command from
                                // the wire here avoids the screen-buffer
                                // round-trip the consumer would otherwise need
                                // (which is fragile across OS/400 versions —
                                // V5R4 places the bytes inline rather than at
                                // tn5250j's hard-coded position 11).
                                int p = j + STRPCCMD_MARKER_LEN;
                                bool noWait = false;
                                std::vector<uint8_t> commandBytes;
                                if (p < static_cast<int>(payload.size()) &&
                                    payload[p] != ESC) {
                                    // EBCDIC 'a' = 0x81 → no-wait; any other
                                    // non-ESC byte means wait. Treat ESC at the
                                    // wait-flag position as "no payload";
                                    // commandBytes remains empty and the
                                    // consumer can decide how to handle that.
                                    noWait = (payload[p] == 0x81);
                                    p++;
                                    // Read up to STRPCCMD_MAX_COMMAND_LEN
                                    // bytes, but stop at the first byte < 0x40.
                                    // Printable EBCDIC always lies in 0x40..0xFE;
                                    // any byte below that boundary is either an
                                    // EBCDIC control character or the first byte
                                    // of the next 5250 order (e.g. RA = 0x02,
                                    // SBA = 0x11, SF = 0x1D). OS/400 V4R5 and
                                    // V5R4 do not pad the PCCMD region — they
                                    // write the next order immediately after the
                                    // command — so the 0x40 floor is the only
                                    // reliable end-of-command signal.
                                    const int payloadEnd =
                                        std::min(p + STRPCCMD_MAX_COMMAND_LEN,
                                                 static_cast<int>(payload.size()));
                                    while (p < payloadEnd && payload[p] >= 0x40) {
                                        commandBytes.push_back(payload[p]);
                                        p++;
                                    }
                                }
                                if (m_callbacks.onStrpccmdRequested) {
                                    m_callbacks.onStrpccmdRequested(noWait, commandBytes);
                                }
                                j = p;
                                continue;
                            }
                            if (ob == ORDER_SF) {
                                const auto field = readStartFieldHeader(payload.data() + j, payload.size() - j);
                                if (!field) {
                                    if (m_callbacks.onParseError)
                                        m_callbacks.onParseError("TN5250: incomplete Start Field order");
                                    j = payload.size();
                                    break;
                                }
                                const int end = j + static_cast<int>(field->size());
                                display.insert(display.end(), payload.begin() + j, payload.begin() + end);
                                j = end;
                                continue;
                            }
                            display.push_back(ob);
                            j++;
                        }
                        // Finish this write before the next command runs. An empty
                        // write also completes so the consumer can apply deferred CC2.
                        if (m_callbacks.onRawScreenData) m_callbacks.onRawScreenData(display);
                        needsRecordCompletion = j < static_cast<int>(payload.size());
                        i = j;
                        continue;
                    }
                    // Unknown ESC command. We do not know its payload length,
                    // so resync by advancing to the next ESC byte (start of
                    // another command) or to the end of the payload. This
                    // avoids leaking the unknown command's payload bytes into
                    // the display vector via the loose-byte fallthrough below,
                    // which would otherwise be re-parsed as 5250 orders by the
                    // downstream renderer and corrupt the screen.
                    if (m_callbacks.onParseError) {
                        char buf[64];
                        std::snprintf(buf, sizeof(buf),
                                      "TN5250: unknown ESC command 0x%02X", cc);
                        m_callbacks.onParseError(buf);
                    }
                    int k = i + 2;
                    while (k < static_cast<int>(payload.size()) &&
                           payload[k] != ESC) {
                        k++;
                    }
                    i = k;
                    continue;
                }
                if (ch == SOH) {
                    if (i + 1 >= static_cast<int>(payload.size())) break;
                    uint8_t sohLen = payload[i + 1];
                    if (sohLen >= 4) {
                        uint8_t errorRow = (i + 5 < static_cast<int>(payload.size())) ? payload[i + 5] : 0;
                        uint8_t ckm1 = (sohLen >= 5 && i + 6 < static_cast<int>(payload.size())) ? payload[i + 6] : 0;
                        uint8_t ckm2 = (sohLen >= 6 && i + 7 < static_cast<int>(payload.size())) ? payload[i + 7] : 0;
                        uint8_t ckm3 = (sohLen >= 7 && i + 8 < static_cast<int>(payload.size())) ? payload[i + 8] : 0;
                        if (m_callbacks.onSoh) m_callbacks.onSoh(errorRow, ckm1, ckm2, ckm3);
                    }
                    i += 2 + sohLen;
                    if (i > static_cast<int>(payload.size())) i = payload.size();
                    continue;
                }
                // A non-ESC, non-SOH byte at this level is not part of any
                // recognised command — display data lives inside the WTD/WEC
                // inner loops, not at the top level. Skip the byte rather than
                // emitting it as raw screen data, which would be re-parsed as
                // 5250 orders and corrupt the rendered screen.
                if (m_callbacks.onParseError) {
                    char buf[64];
                    std::snprintf(buf, sizeof(buf),
                                  "TN5250: stray byte 0x%02X outside any command",
                                  static_cast<unsigned>(ch));
                    m_callbacks.onParseError(buf);
                }
                i++;
            }
            // Let consumers observe presentation changes from records with
            // no complete write and from commands following the last write.
            if (needsRecordCompletion && m_callbacks.onRawScreenData)
                m_callbacks.onRawScreenData({});
        }
        if (m_callbacks.onRecordComplete) m_callbacks.onRecordComplete();
    }
}

void Decoder::reset() {
    m_state = ParserState::WaitingForCommand;
    m_buffer.clear();
    m_inputPaused = false;
}

} // namespace tn5250::client
