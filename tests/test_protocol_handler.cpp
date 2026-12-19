#include <tn5250/client/protocol_handler.h>
#include <tn5250/protocol_constants.h>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using tn5250::client::ProtocolHandler;

static std::vector<uint8_t> fromHex(const char *hex) {
    std::vector<uint8_t> result;
    for (size_t i = 0; hex[i] && hex[i+1]; i += 2) {
        char buf[3] = {hex[i], hex[i+1], 0};
        result.push_back(static_cast<uint8_t>(std::strtoul(buf, nullptr, 16)));
    }
    return result;
}

struct Harness {
    std::vector<std::vector<uint8_t>> received;
    ProtocolHandler handler;

    explicit Harness(bool eor)
        : handler(ProtocolHandler::Config{}, makeCallbacks()) {
        // WILL BINARY, optionally WILL EOR, then SB TERMINAL-TYPE SEND, which
        // completes the handshake.
        handler.onBytesReceived(fromHex("FFFB00"));
        if (eor) handler.onBytesReceived(fromHex("FFFB19"));
        handler.onBytesReceived(fromHex("FFFA1801FFF0"));
        assert(handler.isHandshakeComplete());
    }

    ProtocolHandler::Callbacks makeCallbacks() {
        ProtocolHandler::Callbacks cb;
        cb.onDataReceived = [this](const std::vector<uint8_t> &d) { received.push_back(d); };
        return cb;
    }

    std::vector<uint8_t> all() const {
        std::vector<uint8_t> out;
        for (const auto &d : received) out.insert(out.end(), d.begin(), d.end());
        return out;
    }
};

// Host Integration Server 2000 (KB Q327297) sends X'FF' from the host's GDS
// data without doubling it. IAC followed by a byte below EOR cannot be a
// telnet command, so both bytes must reach the application.
void testUnescapedIacBeforeDataByteIsData() {
    Harness h(false);
    h.handler.onBytesReceived(fromHex("58FF4059"));
    assert(h.all() == fromHex("58FF4059"));
    std::printf("PASS: testUnescapedIacBeforeDataByteIsData\n");
}

// Inside an EOR-framed record an unescaped 0xFF followed by a byte in the
// telnet command range (here 0xF1, EBCDIC '1' and also NOP) is still data.
void testUnescapedIacInsideRecordIsData() {
    Harness h(true);
    h.handler.onBytesReceived(fromHex("000C12A0000004000003FFF1FFEF"));
    assert(h.received.size() == 1);
    assert(h.received[0] == fromHex("000C12A0000004000003FFF1"));
    std::printf("PASS: testUnescapedIacInsideRecordIsData\n");
}

// Records are handed over whole at IAC EOR, even across reads.
void testInterleavedNopDoesNotChangeRecord() {
    Harness h(true);

    // Split a NOP across reads, and include an escaped FF followed by F1
    // in the same record. Only the undoubled pair is a command.
    h.handler.onBytesReceived(fromHex("000E12A0000004000003C1FF"));
    assert(h.received.empty());
    h.handler.onBytesReceived(fromHex("F1FFFFF1C2FFF1FFEF"));
    assert(h.received.size() == 1);
    assert(h.received[0] == fromHex("000E12A0000004000003C1FFF1C2"));
    std::printf("PASS: testInterleavedNopDoesNotChangeRecord\n");
}

void testRecordsDeliveredAtEor() {
    Harness h(true);
    h.handler.onBytesReceived(fromHex("000B12A0"));
    assert(h.received.empty());
    h.handler.onBytesReceived(fromHex("00000400000340FFEF000A12A000000400000AFFEF"));
    assert(h.received.size() == 2);
    assert(h.received[0] == fromHex("000B12A000000400000340"));
    assert(h.received[1] == fromHex("000A12A000000400000A"));
    std::printf("PASS: testRecordsDeliveredAtEor\n");
}

// A GDS length that disagrees with the EOR boundary must not stall the
// decoder: the length is rewritten to the record's actual size.
void testGdsLengthRepairedAtEor() {
    Harness h(true);
    // Header claims 14 bytes, only 12 arrive before EOR.
    h.handler.onBytesReceived(fromHex("000E12A00000040000034142FFEF"));
    assert(h.received.size() == 1);
    assert(h.received[0] == fromHex("000C12A00000040000034142"));

    // Well-formed back-to-back records in one EOR are left alone.
    auto chained = fromHex("000A12A000000400000A000A12A000000400000A");
    assert(ProtocolHandler::repairGdsRecordLength(chained) == chained);
    std::printf("PASS: testGdsLengthRepairedAtEor\n");
}

// Between records, telnet commands such as the NOP keep-alive still work.
void testNopBetweenRecordsIsCommand() {
    Harness h(true);
    h.handler.onBytesReceived(fromHex("FFF1000A12A000000400000AFFEF"));
    assert(h.received.size() == 1);
    assert(h.received[0] == fromHex("000A12A000000400000A"));
    std::printf("PASS: testNopBetweenRecordsIsCommand\n");
}

void testReconnectResetsHandshakeAndPendingRecord() {
    unsigned connected = 0;
    std::vector<std::vector<uint8_t>> received;
    ProtocolHandler::Callbacks callbacks;
    callbacks.onConnected = [&] { ++connected; };
    callbacks.onDataReceived = [&](const std::vector<uint8_t> &data) {
        received.push_back(data);
    };
    ProtocolHandler handler(ProtocolHandler::Config{}, callbacks);

    const auto completeHandshake = [&] {
        handler.onSocketConnected();
        handler.onBytesReceived(fromHex("FFFB00FFFB19FFFA1801FFF0"));
        assert(handler.state() == ProtocolHandler::ConnectionState::Connected);
        assert(handler.isHandshakeComplete());
    };

    completeHandshake();
    handler.onBytesReceived(fromHex("000B12A000000400000341FF"));
    assert(received.empty());
    handler.onSocketDisconnected();
    assert(handler.state() == ProtocolHandler::ConnectionState::Disconnected);
    assert(!handler.isHandshakeComplete());

    completeHandshake();
    assert(connected == 2);
    handler.onBytesReceived(fromHex("000B12A000000400000342FFEF"));
    assert(received.size() == 1);
    assert(received[0] == fromHex("000B12A000000400000342"));
}

void testDisconnectFromDataCallbackDropsRemainder() {
    using State = ProtocolHandler::ConnectionState;
    ProtocolHandler *current = nullptr;
    int records = 0;
    ProtocolHandler::Callbacks callbacks;
    callbacks.onDataReceived = [&](const std::vector<uint8_t> &) {
        if (++records == 1) current->onSocketDisconnected();
    };
    ProtocolHandler handler(ProtocolHandler::Config{}, callbacks);
    current = &handler;

    handler.onSocketConnected();
    handler.onBytesReceived(fromHex("FFFB00FFFB19FFFA1801FFF0"));
    handler.onBytesReceived(fromHex("000B12A000000400000341FFEF000B12A000000400000342FFEF"));
    assert(records == 1);
    assert(handler.state() == State::Disconnected);

    handler.onSocketConnected();
    handler.onBytesReceived(fromHex("FFFB00FFFB19FFFA1801FFF0"));
    handler.onBytesReceived(fromHex("000B12A000000400000343FFEF"));
    assert(records == 2);
    assert(handler.state() == State::Connected);
}

void testSendHelpersRejectOversizedRecords() {
    using namespace tn5250::protocol;
    std::vector<std::vector<uint8_t>> sent;
    std::vector<std::string> errors;
    ProtocolHandler::Callbacks callbacks;
    callbacks.onSendBytes = [&](const std::vector<uint8_t> &bytes) { sent.push_back(bytes); };
    callbacks.onError = [&](const std::string &error) { errors.push_back(error); };
    ProtocolHandler handler(ProtocolHandler::Config{}, callbacks);
    std::vector<uint8_t> payload(GDS_MAX_RECORD_LEN - GDS_HEADER_SIZE + 1, 0x40);

    handler.sendData(payload);
    handler.sendGDS(0, GDS_OPCODE_PUT_GET, payload);
    assert(sent.empty());
    assert(errors.size() == 2);

    payload.pop_back();
    handler.sendData(payload);
    handler.sendGDS(0, GDS_OPCODE_PUT_GET, payload);
    assert(errors.size() == 2);
    assert(sent.size() == 2);
    assert(sent[0] == sent[1]);
    // Both 0xFF length bytes are escaped, and the record ends in IAC EOR.
    const auto header = fromHex("FFFFFFFF12A0000004000003");
    assert(sent[0].size() == GDS_MAX_RECORD_LEN + 4);
    assert(std::equal(header.begin(), header.end(), sent[0].begin()));
    assert(sent[0][sent[0].size() - 2] == 0xFF);
    assert(sent[0].back() == 0xEF);
}

void testDoubledIacRemainsInSubnegotiation() {
    ProtocolHandler::Config config;
    config.username = "USER";
    config.password = "PASSWORD";
    std::vector<uint8_t> data;
    std::vector<std::vector<uint8_t>> sent;
    ProtocolHandler::Callbacks cb;
    cb.onDataReceived = [&](const std::vector<uint8_t> &bytes) {
        data.insert(data.end(), bytes.begin(), bytes.end());
    };
    cb.onSendBytes = [&](const std::vector<uint8_t> &bytes) { sent.push_back(bytes); };
    ProtocolHandler handler(config, cb);
    handler.onBytesReceived(fromHex("FFFB00"));
    handler.onBytesReceived(fromHex("FFFA1801FFF0"));
    assert(handler.isHandshakeComplete());
    sent.clear();

    // NEW-ENVIRON SEND USERVAR IBMRSEED with an eight-byte binary seed.
    // Split the doubled IAC over two reads.
    handler.onBytesReceived(fromHex("FFFA27010349424D5253454544313233FF"));
    assert(sent.empty() && data.empty());
    handler.onBytesReceived(fromHex("FF35363738FFF0"));
    assert(sent.size() == 1 && data.empty());
    const std::string substitute = "IBMSUBSPW";
    assert(std::search(sent[0].begin(), sent[0].end(), substitute.begin(), substitute.end())
           != sent[0].end());

    handler.onBytesReceived(fromHex("41FFFF42"));
    assert(data == fromHex("41FF42"));
}

int main() {
    testUnescapedIacBeforeDataByteIsData();
    testDoubledIacRemainsInSubnegotiation();
    testUnescapedIacInsideRecordIsData();
    testInterleavedNopDoesNotChangeRecord();
    testRecordsDeliveredAtEor();
    testGdsLengthRepairedAtEor();
    testNopBetweenRecordsIsCommand();
    testReconnectResetsHandshakeAndPendingRecord();
    testDisconnectFromDataCallbackDropsRemainder();
    testSendHelpersRejectOversizedRecords();
    std::printf("All protocol handler tests passed.\n");
    return 0;
}
