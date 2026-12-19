#include <tn5250/client/decoder.h>
#include <cassert>
#include <cstdio>
#include <string>

using namespace tn5250::client;

static std::vector<uint8_t> makeGDS(uint8_t opcode, const std::vector<uint8_t> &payload) {
    std::vector<uint8_t> body;
    body.push_back(0x12);  // GDS type hi
    body.push_back(0xA0);  // GDS type lo
    body.push_back(0x00);  // reserved
    body.push_back(0x00);  // reserved
    body.push_back(0x04);  // varLen = 4
    body.push_back(0x00);  // flagsHi
    body.push_back(0x00);  // flagsLo
    body.push_back(opcode);
    body.insert(body.end(), payload.begin(), payload.end());

    uint16_t recLen = static_cast<uint16_t>(body.size() + 2);
    std::vector<uint8_t> rec;
    rec.push_back(static_cast<uint8_t>((recLen >> 8) & 0xFF));
    rec.push_back(static_cast<uint8_t>(recLen & 0xFF));
    rec.insert(rec.end(), body.begin(), body.end());
    return rec;
}

static std::vector<uint8_t> makeWTDPayload(const std::vector<uint8_t> &displayData) {
    std::vector<uint8_t> p;
    p.push_back(0x04);  // ESC
    p.push_back(0x11);  // Write To Display CC
    p.push_back(0x00);  // ctrl1
    p.push_back(0x00);  // ctrl2
    p.insert(p.end(), displayData.begin(), displayData.end());
    return p;
}

static std::vector<uint8_t> makeClearUnitPayload() {
    return {0x04, 0x40};
}

void testReset() {
    Decoder decoder;
    decoder.parseData({0x05});
    decoder.reset();
    assert(decoder.state() == ParserState::WaitingForCommand);
    std::printf("PASS: testReset\n");
}

void testPauseAtRecordBoundary() {
    Decoder decoder;
    int completed = 0;
    decoder.callbacks().onRecordComplete = [&] {
        if (++completed == 1)
            decoder.setInputPaused(true);
    };
    const auto record = makeGDS(0x02, makeClearUnitPayload());
    auto data = record;
    data.insert(data.end(), record.begin(), record.end());
    decoder.parseData(data);
    assert(completed == 1);
    assert(decoder.pendingBytes() == record.size());

    decoder.setInputPaused(false);
    decoder.parseData({});
    assert(completed == 2);
    assert(decoder.pendingBytes() == 0);

    decoder.setInputPaused(true);
    decoder.parseData(record);
    decoder.reset();
    decoder.parseData(record);
    assert(completed == 3);
    assert(decoder.pendingBytes() == 0);
    std::printf("PASS: testPauseAtRecordBoundary\n");
}

void testCommandWithData() {
    std::vector<uint8_t> lastRawData;
    DecoderCallbacks cb;
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) { lastRawData = data; };

    Decoder decoder(cb);
    std::vector<uint8_t> displayData = {0xC1, 0xC2, 0xC3, 0xC4, 0xC5};
    auto gds = makeGDS(0x02, makeWTDPayload(displayData));
    decoder.parseData(gds);

    assert(decoder.state() == ParserState::WaitingForCommand);
    assert(lastRawData.size() == 5);
    assert(lastRawData[0] == 0xC1);
    std::printf("PASS: testCommandWithData\n");
}

void testClearScreen() {
    int clearCount = 0;
    DecoderCallbacks cb;
    cb.onClearScreen = [&]() { clearCount++; };

    Decoder decoder(cb);
    auto gds = makeGDS(0x02, makeClearUnitPayload());
    decoder.parseData(gds);
    assert(clearCount == 1);
    std::printf("PASS: testClearScreen\n");
}

void testInvalidVarLen() {
    std::string lastError;
    DecoderCallbacks cb;
    cb.onParseError = [&](const std::string &err) { lastError = err; };

    Decoder decoder(cb);
    std::vector<uint8_t> body = {0x12, 0xA0, 0x00, 0x00, 0x02, 0x00, 0x00, 0x01, 0x02};
    uint16_t recLen = static_cast<uint16_t>(body.size() + 2);
    std::vector<uint8_t> rec;
    rec.push_back(static_cast<uint8_t>((recLen >> 8) & 0xFF));
    rec.push_back(static_cast<uint8_t>(recLen & 0xFF));
    rec.insert(rec.end(), body.begin(), body.end());

    decoder.parseData(rec);
    assert(!lastError.empty());
    std::printf("PASS: testInvalidVarLen\n");
}

// Read commands followed by a Write To Display in the same record: the reads
// without parameters (Read Immediate, Read Modified Immediate Alternate, the
// Read Screen family) are two bytes long and the field reads (Read Input
// Fields, Read MDT Fields, Read MDT Alternate) four, so the WTD after each is
// decoded whole.
void testReadCommandsLeaveTheNextCommandIntact() {
    struct Case {
        std::vector<uint8_t> read;
        int command;       // TN5250Command value expected, or -1
        int readScreen;    // onReadScreen argument expected (0/1), or -1
    };
    const std::vector<Case> cases = {
        {{0x04, 0x72}, 0x72, -1},
        {{0x04, 0x83}, 0x83, -1},
        {{0x04, 0x62}, -1, 0},
        {{0x04, 0x64}, -1, 1},
        {{0x04, 0x66}, -1, 0},
        {{0x04, 0x68}, -1, 1},
        {{0x04, 0x42, 0x40, 0x01}, 0x42, -1},
        {{0x04, 0x52, 0x60, 0x04}, 0x52, -1},
        {{0x04, 0x82, 0x80, 0x08}, 0x82, -1},
    };
    for (const auto &c : cases) {
        int command = -1, readScreen = -1, controls = 0, unlocks = 0;
        std::vector<uint8_t> raw, readControls;
        DecoderCallbacks cb;
        cb.onCommandReceived = [&](TN5250Command cmd, const std::vector<uint8_t> &data) {
            command = static_cast<int>(cmd);
            readControls = data;
        };
        cb.onReadScreen = [&](bool attrs) { readScreen = attrs ? 1 : 0; };
        cb.onControlCharacters = [&](uint8_t, uint8_t) { ++controls; };
        cb.onKeyboardUnlock = [&]() { ++unlocks; };
        cb.onRawScreenData = [&](const std::vector<uint8_t> &d) { raw = d; };

        Decoder decoder(cb);
        std::vector<uint8_t> payload = c.read;
        auto wtd = makeWTDPayload({0xD8});
        wtd[3] = 0x08;  // CC2: unlock the keyboard
        payload.insert(payload.end(), wtd.begin(), wtd.end());
        decoder.parseData(makeGDS(0x03, payload));

        assert(command == c.command);
        const std::vector<uint8_t> expectedControls(c.read.begin() + 2, c.read.end());
        assert(readControls == expectedControls);
        assert(readScreen == c.readScreen);
        assert(controls == 1 && unlocks == 1);
        assert(raw.size() == 1 && raw[0] == 0xD8);
    }
    std::printf("PASS: testReadCommandsLeaveTheNextCommandIntact\n");
}

void testReadImmediateGdsOpcode() {
    int reads = 0;
    DecoderCallbacks cb;
    cb.onCommandReceived = [&](TN5250Command command, const std::vector<uint8_t> &data) {
        assert(command == TN5250Command::READ_IMMEDIATE);
        assert(data.empty());
        ++reads;
    };
    Decoder decoder(cb);
    decoder.parseData(makeGDS(0x06, {0x04, 0x72}));
    assert(reads == 1);
}

void testTruncatedReadFieldsControlsAreRejected() {
    int commands = 0, errors = 0;
    DecoderCallbacks cb;
    cb.onCommandReceived = [&](TN5250Command, const std::vector<uint8_t> &) { ++commands; };
    cb.onParseError = [&](const std::string &) { ++errors; };
    Decoder decoder(cb);
    decoder.parseData(makeGDS(0x03, {0x04, 0x52, 0x40}));
    assert(commands == 0 && errors == 1);
    std::printf("PASS: testTruncatedReadFieldsControlsAreRejected\n");
}

// A record that is only the GDS header and the 4-byte variable header (no
// data) is complete: Save Screen, Invite, Cancel Invite and Message Light
// On/Off are sent that way. A record cut off inside its variable header is
// still rejected.
void testRecordsWithoutDataAreProcessed() {
    int save = 0, invite = 0, cancel = 0, lightOn = 0, lightOff = 0, errors = 0;
    DecoderCallbacks cb;
    cb.onSaveScreen = [&]() { ++save; };
    cb.onInvite = [&]() { ++invite; };
    cb.onCancelInvite = [&]() { ++cancel; };
    cb.onMessageLightOn = [&]() { ++lightOn; };
    cb.onMessageLightOff = [&]() { ++lightOff; };
    cb.onParseError = [&](const std::string &) { ++errors; };

    Decoder decoder(cb);
    for (uint8_t opcode : {0x04, 0x01, 0x0A, 0x0B, 0x0C}) {
        auto rec = makeGDS(opcode, {});
        assert(rec.size() == 10);
        decoder.parseData(rec);
    }
    assert(save == 1 && invite == 1 && cancel == 1 && lightOn == 1 && lightOff == 1);
    assert(errors == 0);

    decoder.parseData({0x00, 0x09, 0x12, 0xA0, 0x00, 0x00, 0x04, 0x00, 0x00});
    assert(errors == 1);
    std::printf("PASS: testRecordsWithoutDataAreProcessed\n");
}

void testStateTransitions() {
    int clearCount = 0;
    DecoderCallbacks cb;
    cb.onClearScreen = [&]() { clearCount++; };

    Decoder decoder(cb);
    auto gds = makeGDS(0x02, makeClearUnitPayload());

    // Send partial
    std::vector<uint8_t> partial(gds.begin(), gds.begin() + 4);
    decoder.parseData(partial);
    assert(clearCount == 0);

    // Send remainder
    std::vector<uint8_t> rest(gds.begin() + 4, gds.end());
    decoder.parseData(rest);
    assert(clearCount == 1);
    std::printf("PASS: testStateTransitions\n");
}

void testRollLeavesFollowingCommandIntact() {
    int rolls = 0, clears = 0, errors = 0;
    DecoderCallbacks cb;
    cb.onRoll = [&](uint8_t top, uint8_t bottom, uint8_t lines, bool up) {
        assert(top == 4 && bottom == 9 && lines == 1 && up == (rolls == 1));
        ++rolls;
    };
    cb.onClearScreen = [&] { ++clears; };
    cb.onParseError = [&](const std::string &) { ++errors; };
    Decoder decoder(cb);

    decoder.parseData(makeGDS(0x03, {0x04, 0x23, 0x81, 5, 10, 0x04, 0x40}));
    assert(rolls == 1 && clears == 1 && errors == 0);
    decoder.parseData(makeGDS(0x03, {0x04, 0x23, 0x01, 5, 10}));
    assert(rolls == 2 && clears == 1 && errors == 0);
    decoder.parseData(makeGDS(0x03, {0x04, 0x23, 0x81, 5}));
    assert(rolls == 2 && clears == 1 && errors == 1);
}

void testMultipleCommands() {
    int clearCount = 0;
    std::vector<uint8_t> lastRawData;
    DecoderCallbacks cb;
    cb.onClearScreen = [&]() { clearCount++; };
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) { lastRawData = data; };

    Decoder decoder(cb);
    std::vector<uint8_t> displayData = {0xCC, 0xDD};

    auto allData = makeGDS(0x02, makeClearUnitPayload());
    auto gds2 = makeGDS(0x02, makeWTDPayload(displayData));
    allData.insert(allData.end(), gds2.begin(), gds2.end());

    decoder.parseData(allData);
    assert(clearCount == 1);
    assert(lastRawData.size() == 2);
    assert(lastRawData[0] == 0xCC);
    std::printf("PASS: testMultipleCommands\n");
}

void testChainedWtdCallbacksPreserveOrder() {
    std::vector<std::string> events;
    DecoderCallbacks cb;
    cb.onControlCharacters = [&](uint8_t cc1, uint8_t cc2) {
        char event[16];
        std::snprintf(event, sizeof(event), "cc:%02x/%02x", cc1, cc2);
        events.emplace_back(event);
    };
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) {
        assert(data.size() == 1);
        char event[16];
        std::snprintf(event, sizeof(event), "data:%02x", data.front());
        events.emplace_back(event);
    };
    cb.onRecordComplete = [&]() { events.emplace_back("record complete"); };
    Decoder decoder(cb);
    auto payload = makeWTDPayload({0xC1});
    payload[2] = 0x20; // Lock.
    auto nextWrite = makeWTDPayload({0xC2});
    nextWrite[2] = 0x80; // Lock and null non-bypass fields from the first write.
    payload.insert(payload.end(), nextWrite.begin(), nextWrite.end());
    decoder.parseData(makeGDS(0x02, payload));

    const std::vector<std::string> expected = {
        "cc:20/00", "data:c1", "cc:80/00", "data:c2", "record complete",
    };
    assert(events == expected);
    std::printf("PASS: testChainedWtdCallbacksPreserveOrder\n");
}

void testEmptyWtdFinishesBeforeTheNextWrite() {
    std::vector<std::string> events;
    DecoderCallbacks cb;
    cb.onControlCharacters = [&](uint8_t, uint8_t cc2) {
        events.emplace_back(cc2 == 0x08 ? "unlock controls" : "write controls");
    };
    cb.onKeyboardUnlock = [&]() { events.emplace_back("unlock"); };
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) {
        events.emplace_back(data.empty() ? "empty write" : "display");
    };
    Decoder decoder(cb);
    auto payload = makeWTDPayload({});
    payload[3] = 0x08;
    const auto nextWrite = makeWTDPayload({0xC1});
    payload.insert(payload.end(), nextWrite.begin(), nextWrite.end());
    decoder.parseData(makeGDS(0x02, payload));

    const std::vector<std::string> expected = {
        "unlock controls", "unlock", "empty write", "write controls", "display",
    };
    assert(events == expected);
    std::printf("PASS: testEmptyWtdFinishesBeforeTheNextWrite\n");
}

void testTrailingClearPreservesRecordCompletion() {
    std::vector<std::string> events;
    DecoderCallbacks cb;
    cb.onClearScreen = [&]() { events.emplace_back("clear"); };
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) {
        events.emplace_back(data.empty() ? "empty update" : "display");
    };
    cb.onRecordComplete = [&]() { events.emplace_back("record complete"); };
    Decoder decoder(cb);
    auto payload = makeWTDPayload({0xC1});
    const auto clear = makeClearUnitPayload();
    payload.insert(payload.end(), clear.begin(), clear.end());
    auto records = makeGDS(0x02, payload);
    const auto clearRecord = makeGDS(0x02, clear);
    records.insert(records.end(), clearRecord.begin(), clearRecord.end());
    decoder.parseData(records);
    const std::vector<std::string> expected = {
        "display", "clear", "empty update", "record complete",
        "clear", "empty update", "record complete",
    };
    assert(events == expected);
    std::printf("PASS: testTrailingClearPreservesRecordCompletion\n");
}

// Regression test for protocol-tn5250#12 / 5250ng#103: a WSF whose data
// contains an embedded 0x04 byte was previously truncated at that byte by the
// scan-for-ESC heuristic. With the length-prefixed walk, the SF body is taken
// from its 2-byte big-endian length and the 0x04 byte is preserved verbatim.
void testWsfLengthPrefixHonoursEmbeddedEsc() {
    std::vector<uint8_t> sfData;
    int parseErrors = 0;
    DecoderCallbacks cb;
    cb.onWriteStructuredField = [&](const std::vector<uint8_t> &d) { sfData = d; };
    cb.onParseError = [&](const std::string &) { parseErrors++; };

    Decoder decoder(cb);
    // Single SF: length=0x0008 (covering length + class + type + data),
    // class=0xD9, type=0x70, 4 data bytes with an embedded 0x04
    std::vector<uint8_t> wsf = {0x04, 0xF3,
                                0x00, 0x08, 0xD9, 0x70, 0xAA, 0xCC, 0x04, 0xBB};
    auto gds = makeGDS(0x02, wsf);
    decoder.parseData(gds);

    // The callback receives the SF bytes including length and class/type,
    // with no length-validation error.
    assert(parseErrors == 0);
    assert(sfData.size() == 8);
    assert(sfData[0] == 0x00 && sfData[1] == 0x08);
    assert(sfData[2] == 0xD9 && sfData[3] == 0x70);
    assert(sfData[6] == 0x04);  // embedded ESC byte kept verbatim
    assert(sfData[7] == 0xBB);
    std::printf("PASS: testWsfLengthPrefixHonoursEmbeddedEsc\n");
}

// Regression test for protocol-tn5250#12 / 5250ng#103: an unknown ESC command
// code used to advance only 2 bytes, leaving the unknown command's payload to
// fall through into the display vector and corrupt the rendered screen via the
// raw-screen-data callback. The decoder must now resync to the next ESC and
// must not emit any raw screen data for the leaked bytes.
void testUnknownEscCommandDoesNotLeakIntoRawData() {
    bool gotRawData = false;
    std::string lastError;
    DecoderCallbacks cb;
    cb.onRawScreenData = [&](const std::vector<uint8_t> &d) {
        if (!d.empty()) gotRawData = true;
    };
    cb.onParseError = [&](const std::string &err) { lastError = err; };

    Decoder decoder(cb);
    // Payload: ESC + unknown CC 0x6E + bogus payload bytes that include 5250
    // order codes (0x11 SBA, 0x03 EA) which the renderer would otherwise treat
    // as orders if they leaked through.
    std::vector<uint8_t> payload = {0x04, 0x6E, 0xD9, 0x36, 0x00, 0x11, 0x03, 0x00};
    auto gds = makeGDS(0x02, payload);
    decoder.parseData(gds);

    assert(!gotRawData);
    assert(lastError.find("unknown ESC command") != std::string::npos);
    std::printf("PASS: testUnknownEscCommandDoesNotLeakIntoRawData\n");
}

// Regression test for protocol-tn5250#12 / 5250ng#103: the per-byte loop used
// to push any non-ESC, non-SOH byte at the outer level into the display vector
// and emit it as raw screen data. Bytes outside any recognised command are now
// reported as parse errors and dropped.
void testStrayBytesAreNotEmittedAsRawScreenData() {
    bool gotRawData = false;
    std::string lastError;
    DecoderCallbacks cb;
    cb.onRawScreenData = [&](const std::vector<uint8_t> &d) {
        if (!d.empty()) gotRawData = true;
    };
    cb.onParseError = [&](const std::string &err) { lastError = err; };

    Decoder decoder(cb);
    // Payload starts with a stray non-ESC, non-SOH byte before any command.
    std::vector<uint8_t> payload = {0xD9, 0x36, 0x04, 0x40};
    auto gds = makeGDS(0x02, payload);
    decoder.parseData(gds);

    assert(!gotRawData);
    assert(lastError.find("stray byte") != std::string::npos);
    std::printf("PASS: testStrayBytesAreNotEmittedAsRawScreenData\n");
}

// STRPCCMD marker detection: a WTD stream that contains the trigger byte 0x80
// followed by the fixed 9-byte PCO signature, a wait flag, and command bytes
// must fire onStrpccmdRequested exactly once with the wait flag and command
// bytes from the wire — and must remove all of the marker + payload from the
// rendered display data so they do not render as garbage on screen.
void testStrpccmdMarkerFiresCallbackAndIsStrippedFromDisplay() {
    int strpccmdCount = 0;
    bool gotNoWait = true;
    std::vector<uint8_t> gotCommand;
    std::vector<uint8_t> rawData;
    DecoderCallbacks cb;
    cb.onStrpccmdRequested = [&](bool noWait, const std::vector<uint8_t> &cmd) {
        strpccmdCount++;
        gotNoWait = noWait;
        gotCommand = cmd;
    };
    cb.onRawScreenData = [&](const std::vector<uint8_t> &d) { rawData = d; };

    Decoder decoder(cb);
    // WTD payload: a printable EBCDIC byte; then the 10-byte STRPCCMD marker;
    // then a wait-flag byte (0x82 = anything-but-'a' → wait); then 4 EBCDIC
    // command bytes "echo" (0x85 0x83 0x88 0x96); then another printable
    // byte. Only the two printable bytes should reach the rendered display;
    // the marker, wait flag, and command bytes are all consumed silently.
    std::vector<uint8_t> displayData = {
        0xC1,
        0x80, 0xFC, 0xD7, 0xC3, 0xD6, 0x40, 0x83, 0x80, 0xA1, 0x80,
        0x82,
        0x85, 0x83, 0x88, 0x96,
        0xC2
    };
    auto gds = makeGDS(0x02, makeWTDPayload(displayData));
    decoder.parseData(gds);

    assert(strpccmdCount == 1);
    assert(gotNoWait == false);  // wait flag != 0x81 → wait mode
    assert(gotCommand.size() == 5);  // 4 EBCDIC bytes + the trailing 0xC2
    assert(gotCommand[0] == 0x85);
    assert(gotCommand[1] == 0x83);
    assert(gotCommand[2] == 0x88);
    assert(gotCommand[3] == 0x96);
    assert(gotCommand[4] == 0xC2);
    // The first byte (0xC1) lands in display; everything after the marker is
    // consumed by STRPCCMD payload extraction up to the cap or next ESC.
    assert(rawData.size() == 1);
    assert(rawData[0] == 0xC1);
    std::printf("PASS: testStrpccmdMarkerFiresCallbackAndIsStrippedFromDisplay\n");
}

// EBCDIC 'a' = 0x81 in the wait-flag position must be reported as no-wait.
void testStrpccmdNoWaitFlagIsReported() {
    bool gotNoWait = false;
    DecoderCallbacks cb;
    cb.onStrpccmdRequested = [&](bool noWait, const std::vector<uint8_t> &) {
        gotNoWait = noWait;
    };

    Decoder decoder(cb);
    std::vector<uint8_t> displayData = {
        0x80, 0xFC, 0xD7, 0xC3, 0xD6, 0x40, 0x83, 0x80, 0xA1, 0x80,
        0x81,           // wait flag = EBCDIC 'a' → no-wait
        0x85, 0x83, 0x88, 0x96
    };
    auto gds = makeGDS(0x02, makeWTDPayload(displayData));
    decoder.parseData(gds);

    assert(gotNoWait == true);
    std::printf("PASS: testStrpccmdNoWaitFlagIsReported\n");
}

// Any byte < 0x40 in the command region terminates extraction. OS/400 V4R5
// and V5R4 do not pad PCCMD to 123 bytes — they write the next 5250 order
// (typically RA = 0x02) immediately after the command. Without this floor
// the decoder reads the order header into the command bytes and produces
// commands like "echo v4r5-fix-test  7" instead of "echo v4r5-fix-test".
void testStrpccmdStopsAtControlByteFloor() {
    std::vector<uint8_t> gotCommand;
    DecoderCallbacks cb;
    cb.onStrpccmdRequested = [&](bool, const std::vector<uint8_t> &cmd) {
        gotCommand = cmd;
    };

    Decoder decoder(cb);
    // Marker, wait flag, four EBCDIC command bytes "echo", then an RA order
    // (0x02 0x02 0x37 0x00) sitting where padding would be on a host that
    // pads with EBCDIC blanks. Only the four command bytes should be in
    // gotCommand — the RA bytes must not leak through.
    std::vector<uint8_t> displayData = {
        0x80, 0xFC, 0xD7, 0xC3, 0xD6, 0x40, 0x83, 0x80, 0xA1, 0x80,
        0x82,
        0x85, 0x83, 0x88, 0x96,
        0x02, 0x02, 0x37, 0x00
    };
    auto gds = makeGDS(0x02, makeWTDPayload(displayData));
    decoder.parseData(gds);

    assert(gotCommand.size() == 4);
    assert(gotCommand[0] == 0x85);
    assert(gotCommand[1] == 0x83);
    assert(gotCommand[2] == 0x88);
    assert(gotCommand[3] == 0x96);
    std::printf("PASS: testStrpccmdStopsAtControlByteFloor\n");
}

// An ESC byte appearing immediately after the marker (or inside the command
// region) terminates command extraction — it marks the start of the next 5250
// command, not part of the STRPCCMD payload.
void testStrpccmdEscAfterMarkerStopsExtraction() {
    bool gotCallback = false;
    std::vector<uint8_t> gotCommand;
    DecoderCallbacks cb;
    cb.onStrpccmdRequested = [&](bool, const std::vector<uint8_t> &cmd) {
        gotCallback = true;
        gotCommand = cmd;
    };

    Decoder decoder(cb);
    // Marker followed by a wait flag, two command bytes, then ESC starting a
    // new command (Clear Unit). Only the two command bytes should land in
    // gotCommand; the ESC and what follows are not consumed by STRPCCMD.
    std::vector<uint8_t> wtdBody;
    wtdBody.push_back(0x04);  // ESC
    wtdBody.push_back(0x11);  // WTD CC
    wtdBody.push_back(0x00);  // ctrl1
    wtdBody.push_back(0x00);  // ctrl2
    for (uint8_t b : {0x80, 0xFC, 0xD7, 0xC3, 0xD6, 0x40, 0x83, 0x80, 0xA1, 0x80,
                      0x82, 0x85, 0x83})
        wtdBody.push_back(b);
    wtdBody.push_back(0x04);  // ESC starting next command
    wtdBody.push_back(0x40);  // Clear Unit
    auto gds = makeGDS(0x02, wtdBody);
    decoder.parseData(gds);

    assert(gotCallback);
    assert(gotCommand.size() == 2);
    assert(gotCommand[0] == 0x85);
    assert(gotCommand[1] == 0x83);
    std::printf("PASS: testStrpccmdEscAfterMarkerStopsExtraction\n");
}

// A 0x80 byte that is NOT followed by the exact 9-byte PCO signature must be
// treated as an ordinary (non-printable) byte: no callback, no consumption of
// trailing bytes. This guards against accidentally swallowing 9 bytes of
// legitimate data on signature mismatch.
void testStrpccmdMismatchedSignatureDoesNotFire() {
    int strpccmdCount = 0;
    std::vector<uint8_t> rawData;
    DecoderCallbacks cb;
    cb.onStrpccmdRequested = [&](bool, const std::vector<uint8_t> &) {
        strpccmdCount++;
    };
    cb.onRawScreenData = [&](const std::vector<uint8_t> &d) { rawData = d; };

    Decoder decoder(cb);
    // 0x80 followed by 9 bytes that do NOT match the signature (one byte is
    // wrong). The decoder must not fire the callback, and the trailing bytes
    // must remain in the rendered display data.
    std::vector<uint8_t> displayData = {
        0x80, 0xFC, 0xD7, 0xC3, 0xD6, 0x40, 0x83, 0x80, 0xA1, 0x00,
        0xC2
    };
    auto gds = makeGDS(0x02, makeWTDPayload(displayData));
    decoder.parseData(gds);

    assert(strpccmdCount == 0);
    assert(rawData.size() == 11);
    std::printf("PASS: testStrpccmdMismatchedSignatureDoesNotFire\n");
}

// A truncated marker (trigger byte at end of WTD, fewer than 9 bytes
// remaining) must not crash and must not fire the callback.
void testStrpccmdTruncatedSignatureIsSafe() {
    int strpccmdCount = 0;
    DecoderCallbacks cb;
    cb.onStrpccmdRequested = [&](bool, const std::vector<uint8_t> &) {
        strpccmdCount++;
    };

    Decoder decoder(cb);
    // 0x80 with only 4 bytes of would-be signature available.
    std::vector<uint8_t> displayData = {0x80, 0xFC, 0xD7, 0xC3, 0xD6};
    auto gds = makeGDS(0x02, makeWTDPayload(displayData));
    decoder.parseData(gds);

    assert(strpccmdCount == 0);
    std::printf("PASS: testStrpccmdTruncatedSignatureIsSafe\n");
}

void testEraseToAddressOperandsStayInDisplayData() {
    std::vector<uint8_t> display;
    int sohCount = 0;
    DecoderCallbacks cb;
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) { display = data; };
    cb.onSoh = [&](uint8_t, uint8_t, uint8_t, uint8_t) { ++sohCount; };
    Decoder decoder(cb);

    const std::vector<std::vector<uint8_t>> attributes = {
        {0xFF}, {0x00, 0x01}, {0x00, 0x01, 0x03}, {0x00, 0x01, 0x02, 0x03}
    };
    for (const auto &types : attributes) {
        std::vector<uint8_t> expected = {0x03, 0x01, 0x02, static_cast<uint8_t>(1 + types.size())};
        expected.insert(expected.end(), types.begin(), types.end());
        expected.push_back(0xE8); // Y following the erase order
        display.clear();
        decoder.parseData(makeGDS(0x02, makeWTDPayload(expected)));
        assert(display == expected);
        assert(sohCount == 0);
    }
    std::printf("PASS: testEraseToAddressOperandsStayInDisplayData\n");
}

void testOutputStartFieldLeavesFollowingCommand() {
    const std::vector<uint8_t> expected = {0x1D, 0x20, 0x00, 0x03, 0xC1, 0xC2, 0xC3};
    std::vector<uint8_t> display;
    int clearCount = 0;
    DecoderCallbacks cb;
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) {
        display.insert(display.end(), data.begin(), data.end());
    };
    cb.onClearScreen = [&]() {
        assert(display == expected);
        ++clearCount;
    };
    Decoder decoder(cb);
    auto payload = makeWTDPayload(expected);
    payload.insert(payload.end(), {0x04, 0x40}); // Clear Unit after WTD
    decoder.parseData(makeGDS(0x02, payload));
    assert(display == expected);
    assert(clearCount == 1);
    std::printf("PASS: testOutputStartFieldLeavesFollowingCommand\n");
}

void testWriteExtendedAttributeOperandsStayInDisplayData() {
    std::vector<uint8_t> display;
    int sohCount = 0;
    int errors = 0;
    DecoderCallbacks cb;
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) { display = data; };
    cb.onSoh = [&](uint8_t, uint8_t, uint8_t, uint8_t) { ++sohCount; };
    cb.onParseError = [&](const std::string &) { ++errors; };
    Decoder decoder(cb);

    const std::vector<uint8_t> expected = {
        0x12, 0x01, 0x85, 0x12, 0x03, 0x88, 0xC1,
        0x12, 0x01, 0x00, 0x12, 0x03, 0x80, 0xC2,
    };
    decoder.parseData(makeGDS(0x02, makeWTDPayload(expected)));
    assert(display == expected);
    assert(sohCount == 0);
    assert(errors == 0);

    decoder.parseData(makeGDS(0x02, makeWTDPayload({0xC3, 0x12, 0x01})));
    assert(display == std::vector<uint8_t>{0xC3});
    assert(sohCount == 0);
    assert(errors == 1);
    std::printf("PASS: testWriteExtendedAttributeOperandsStayInDisplayData\n");
}

void testReadScreenWithExtendedAttributesSeesEarlierWrites() {
    std::vector<uint8_t> display;
    int reads = 0;
    DecoderCallbacks cb;
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) {
        display.insert(display.end(), data.begin(), data.end());
    };
    cb.onReadScreen = [&](bool extended) {
        assert(extended);
        ++reads;
        assert((display == std::vector<uint8_t>{0x12, 0x03, 0x88, 0xC1}));
    };
    Decoder decoder(cb);
    auto payload = makeWTDPayload({0x12, 0x03, 0x88, 0xC1});
    payload.insert(payload.end(), {0x04, 0x64});
    decoder.parseData(makeGDS(0x02, payload));
    assert(reads == 1);
    std::printf("PASS: testReadScreenWithExtendedAttributesSeesEarlierWrites\n");
}

void testWriteToDisplayStructuredFieldRemainsInDisplayData() {
    std::vector<uint8_t> display;
    int errors = 0;
    DecoderCallbacks cb;
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) { display = data; };
    cb.onParseError = [&](const std::string &) { ++errors; };
    Decoder decoder(cb);
    const std::vector<uint8_t> expected = {
        0x11, 0x01, 0x01,
        0x15, 0x00, 0x07, 0xD9, 0x5F, 0x00, 0x00, 0x00,
        0xC1,
    };
    decoder.parseData(makeGDS(0x02, makeWTDPayload(expected)));
    assert(display == expected);
    assert(errors == 0);

    decoder.parseData(makeGDS(0x02, makeWTDPayload({0xC2, 0x15, 0x00, 0x07, 0xD9, 0x5F})));
    assert((display == std::vector<uint8_t>{0xC2}));
    assert(errors == 1);
    std::printf("PASS: testWriteToDisplayStructuredFieldRemainsInDisplayData\n");
}

void testTransparentDataPreservesEmbeddedOrders() {
    std::vector<uint8_t> display;
    int errors = 0;
    DecoderCallbacks cb;
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) { display = data; };
    cb.onParseError = [&](const std::string &) { ++errors; };
    Decoder decoder(cb);

    std::vector<uint8_t> expected = {0x10, 0x01, 0x04, 0x01, 0x04, 0x15, 0x42};
    expected.resize(3 + 0x0104, 0x40);
    expected.push_back(0xC3);
    decoder.parseData(makeGDS(0x02, makeWTDPayload(expected)));
    assert(display == expected && errors == 0);

    decoder.parseData(makeGDS(0x02, makeWTDPayload({0xC2, 0x10, 0x00, 0x04, 0x04})));
    assert((display == std::vector<uint8_t>{0xC2}));
    assert(errors == 1);
}

void testWsfLengthHighByteIsNotEsc() {
    std::vector<uint8_t> sfData;
    int parseErrors = 0, clears = 0;
    DecoderCallbacks cb;
    cb.onWriteStructuredField = [&](const std::vector<uint8_t> &d) { sfData = d; };
    cb.onParseError = [&](const std::string &) { parseErrors++; };
    cb.onClearScreen = [&]() { clears++; };

    Decoder decoder(cb);
    // Two SFs: a short D9 34 and a 0x046E-byte D9 36 whose data holds an
    // ESC 40 (Clear Unit) pattern that must not be decoded.
    std::vector<uint8_t> wsf = {0x04, 0xF3, 0x00, 0x05, 0xD9, 0x34, 0x00};
    std::vector<uint8_t> big(0x046E, 0x00);
    big[0] = 0x04; big[1] = 0x6E; big[2] = 0xD9; big[3] = 0x36;
    big[10] = 0x04; big[11] = 0x40;
    wsf.insert(wsf.end(), big.begin(), big.end());
    decoder.parseData(makeGDS(0x02, wsf));

    assert(parseErrors == 0);
    assert(clears == 0);
    assert(sfData.size() == 5 + 0x046E);
    assert(sfData[5] == 0x04 && sfData[6] == 0x6E && sfData[7] == 0xD9 && sfData[8] == 0x36);
    std::printf("PASS: testWsfLengthHighByteIsNotEsc\n");
}

// The same long field first in the WSF, followed by another command in the
// same record: the field is kept and the next command still runs.
void testLongWsfFollowedByCommand() {
    std::vector<uint8_t> sfData;
    int parseErrors = 0, ccs = 0;
    DecoderCallbacks cb;
    cb.onWriteStructuredField = [&](const std::vector<uint8_t> &d) { sfData = d; };
    cb.onParseError = [&](const std::string &) { parseErrors++; };
    cb.onControlCharacters = [&](uint8_t, uint8_t) { ccs++; };

    Decoder decoder(cb);
    std::vector<uint8_t> big(0x0410, 0x00);
    big[0] = 0x04; big[1] = 0x10; big[2] = 0xD9; big[3] = 0x36;
    std::vector<uint8_t> payload = {0x04, 0xF3};
    payload.insert(payload.end(), big.begin(), big.end());
    payload.insert(payload.end(), {0x04, 0x11, 0x00, 0x08});  // WTD
    decoder.parseData(makeGDS(0x02, payload));

    assert(parseErrors == 0);
    assert(sfData.size() == 0x0410);
    assert(ccs == 1);
    std::printf("PASS: testLongWsfFollowedByCommand\n");
}

void testWsfFollowedByErrorMessage() {
    const std::vector<uint8_t> field = {0x00, 0x05, 0xD9, 0x34, 0x00};
    const std::vector<uint8_t> retry = {0xD9, 0xC5, 0xE3, 0xD9, 0xE8};
    std::vector<uint8_t> wsf, message, display;
    int errors = 0;
    DecoderCallbacks cb;
    cb.onWriteStructuredField = [&](const std::vector<uint8_t> &data) { wsf = data; };
    cb.onWriteErrorCode = [&](const std::vector<uint8_t> &data) { message = data; };
    cb.onRawScreenData = [&](const std::vector<uint8_t> &data) { display = data; };
    cb.onParseError = [&](const std::string &) { ++errors; };
    Decoder decoder(cb);

    std::vector<uint8_t> payload = {0x04, 0xF3};
    payload.insert(payload.end(), field.begin(), field.end());
    payload.insert(payload.end(), {0x04, 0x21});
    payload.insert(payload.end(), retry.begin(), retry.end());
    const std::vector<uint8_t> text(1060, 0xC1);
    const auto write = makeWTDPayload(text);
    payload.insert(payload.end(), write.begin(), write.end());
    decoder.parseData(makeGDS(0x02, payload));

    assert(wsf == field && message == retry && display == text);
    assert(errors == 0);

    decoder.parseData(makeGDS(0x02, {0x04, 0xF3, 0x00, 0x05, 0xD9, 0x34, 0x00,
                                     0x04, 0x21, 0xD9, 0x30, 0xC5}));
    assert((wsf == field && message == std::vector<uint8_t>{0xD9, 0x30, 0xC5}));
    assert(errors == 0);

    decoder.parseData(makeGDS(0x02, {0x04, 0xF3, 0x00, 0x05, 0xD9, 0x34, 0x00,
                                     0x04, 0x6E, 0xD9, 0x70}));
    assert(wsf == field);
    assert(errors == 1);
}

int main() {
    testReset();
    testPauseAtRecordBoundary();
    testCommandWithData();
    testClearScreen();
    testInvalidVarLen();
    testRecordsWithoutDataAreProcessed();
    testReadCommandsLeaveTheNextCommandIntact();
    testReadImmediateGdsOpcode();
    testTruncatedReadFieldsControlsAreRejected();
    testStateTransitions();
    testMultipleCommands();
    testRollLeavesFollowingCommandIntact();
    testChainedWtdCallbacksPreserveOrder();
    testEmptyWtdFinishesBeforeTheNextWrite();
    testTrailingClearPreservesRecordCompletion();
    testEraseToAddressOperandsStayInDisplayData();
    testOutputStartFieldLeavesFollowingCommand();
    testWriteExtendedAttributeOperandsStayInDisplayData();
    testReadScreenWithExtendedAttributesSeesEarlierWrites();
    testWriteToDisplayStructuredFieldRemainsInDisplayData();
    testTransparentDataPreservesEmbeddedOrders();
    testWsfLengthPrefixHonoursEmbeddedEsc();
    testWsfLengthHighByteIsNotEsc();
    testLongWsfFollowedByCommand();
    testWsfFollowedByErrorMessage();
    testUnknownEscCommandDoesNotLeakIntoRawData();
    testStrayBytesAreNotEmittedAsRawScreenData();
    testStrpccmdMarkerFiresCallbackAndIsStrippedFromDisplay();
    testStrpccmdNoWaitFlagIsReported();
    testStrpccmdStopsAtControlByteFloor();
    testStrpccmdEscAfterMarkerStopsExtraction();
    testStrpccmdMismatchedSignatureDoesNotFire();
    testStrpccmdTruncatedSignatureIsSafe();
    std::printf("All Decoder tests passed.\n");
    return 0;
}
