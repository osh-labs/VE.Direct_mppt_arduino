// Host unit tests for the VeDirectArduino link layer: attach(), field access,
// the non-blocking HEX request and error handling of the blocking calls.
// Run with:  pio test -e native -f test_link
//
// Every frame here is synthetic; none was captured from hardware.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include <unity.h>
#include <limits.h>
#include <string>
#include <utility>
#include <vector>

#include "VeDirectArduino.h"          // pulls in the mock <Arduino.h>

// --- Helpers ------------------------------------------------------------

static char hexChar(uint8_t n) {
    n &= 0x0F;
    return (n < 10) ? (char)('0' + n) : (char)('A' + n - 10);
}

// SYNTHETIC frame: not captured from hardware
static std::string syntheticHexFrame(uint8_t nibble, const std::vector<uint8_t>& payload) {
    uint8_t sum = (uint8_t)(nibble & 0x0F);
    for (uint8_t b : payload) sum += b;
    uint8_t cks = (uint8_t)(0x55 - sum);

    std::string s = ":";
    s += hexChar(nibble);
    for (uint8_t b : payload) { s += hexChar(b >> 4); s += hexChar(b); }
    s += hexChar(cks >> 4);
    s += hexChar(cks);
    s += "\n";
    return s;
}

// SYNTHETIC frame: not captured from hardware
static std::string syntheticTextBlock(
    const std::vector<std::pair<std::string, std::string>>& fields) {
    std::string f;
    for (const auto& kv : fields) f += "\r\n" + kv.first + "\t" + kv.second;
    f += "\r\nChecksum\t";
    uint8_t sum = 0;
    for (char c : f) sum += (uint8_t)c;
    f += (char)((256 - sum) & 0xFF);
    return f;
}

// SYNTHETIC frame: not captured from hardware
static std::string syntheticBlockA() {
    return syntheticTextBlock(
        {{"PID", "0xA389"}, {"V", "13312"}, {"I", "-5210"}, {"SOC", "975"}});
}

// SYNTHETIC frame: not captured from hardware
static std::string syntheticBlockB() {
    return syntheticTextBlock({{"H4", "12"}, {"H17", "1650"}});
}

// Example replies printed in the Orion XS HEX protocol document.
// SYNTHETIC frame: not captured from hardware (all five)
static const char kSyntheticProductIdReply[]     = ":1F0A3C1\n";
static const char kSyntheticFirmwareReply[]      = ":702010000FF120139\n";
static const char kSyntheticPingReply[]          = ":5FF7FD2\n";
static const char kSyntheticChecksumErrorReply[] = ":2AAAAFF\n";
static const char kSyntheticUnknownReply[]       = ":303004F\n";

static const uint16_t kReg = 0x0200;

struct AsyncCapture {
    int count = 0;
    uint16_t lastReg = 0;
    uint32_t lastValue = 0;
};
static void asyncCb(uint16_t reg, uint32_t value, void* ctx) {
    AsyncCapture* c = static_cast<AsyncCapture*>(ctx);
    c->count++;
    c->lastReg = reg;
    c->lastValue = value;
}

// Starts a request from inside the async callback.
struct RequestFromCallback {
    VeDirectArduino* ve;
    bool started;
};
static void requestCb(uint16_t, uint32_t, void* ctx) {
    RequestFromCallback* r = static_cast<RequestFromCallback*>(ctx);
    r->started = r->ve->hexRequestGet(kReg, 500);
}

void setUp() { mockResetMillis(); }
void tearDown() {}

// --- attach / begin -----------------------------------------------------

void test_attach_uses_stream_without_begin() {
    HardwareSerial serial;
    Stream& stream = serial;
    VeDirectArduino ve;
    serial.injectRx(syntheticBlockA());

    TEST_ASSERT_TRUE(ve.attach(stream));
    TEST_ASSERT_EQUAL_UINT(0, serial.beginCount());
    TEST_ASSERT_EQUAL_UINT32(1, ve.validBlockCount());
    TEST_ASSERT_EQUAL_INT32(13312, ve.data().battV_mV);
    TEST_ASSERT_EQUAL_UINT(0, serial.txBuffer().size());
}

void test_attach_without_data() {
    HardwareSerial serial;
    VeDirectArduino ve;
    unsigned long t0 = millis();
    TEST_ASSERT_FALSE(ve.attach(serial));
    TEST_ASSERT_LESS_THAN_UINT32(10, millis() - t0);  // one pass only

    t0 = millis();
    TEST_ASSERT_FALSE(ve.attach(serial, 100));
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(100, millis() - t0);
    TEST_ASSERT_TRUE(ve.msSinceLastFrame() == ULONG_MAX);
}

void test_begin_starts_serial_once() {
    HardwareSerial serial;
    VeDirectArduino ve;
    serial.injectRx(syntheticBlockA());
    TEST_ASSERT_TRUE(ve.begin(serial));
    TEST_ASSERT_EQUAL_UINT(1, serial.beginCount());
    TEST_ASSERT_EQUAL_UINT32(19200, serial.lastBaud());
}

// --- Field access -------------------------------------------------------

void test_fields_merge_blocks_with_own_ages() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, ve.field(VE_FIELD_V).state);

    serial.injectRx(syntheticBlockA());
    TEST_ASSERT_TRUE(ve.loop());
    mockAdvanceMillis(1000);
    serial.injectRx(syntheticBlockB());
    TEST_ASSERT_TRUE(ve.loop());

    TEST_ASSERT_EQUAL_INT32(0xA389, ve.fields().raw(VE_FIELD_PID));
    TEST_ASSERT_EQUAL_INT32(13312, ve.fields().raw(VE_FIELD_V));
    TEST_ASSERT_EQUAL_INT32(12, ve.fields().raw(VE_FIELD_H4));

    VeReading i = ve.field(VE_FIELD_I);
    VeReading soc = ve.field(VE_FIELD_SOC);
    VeReading h17 = ve.field(VE_FIELD_H17);
    TEST_ASSERT_TRUE(i.valid());
    TEST_ASSERT_EQUAL_INT32(-5210, i.value);
    TEST_ASSERT_EQUAL_INT32(975, soc.value);
    TEST_ASSERT_EQUAL_INT32(1650, h17.value);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(1000, i.ageMs);
    TEST_ASSERT_LESS_THAN_UINT32(1050, i.ageMs);
    TEST_ASSERT_LESS_THAN_UINT32(50, h17.ageMs);
    TEST_ASSERT_LESS_THAN_UINT32(50, ve.msSinceLastFrame());
}

// --- Non-blocking request -----------------------------------------------

void test_request_get_ok() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_IDLE, ve.hexRequestStatus());

    unsigned flushes = serial.flushCount();
    TEST_ASSERT_TRUE(ve.hexRequestGet(0xEDF0));
    TEST_ASSERT_EQUAL_STRING(":7F0ED0071\n", serial.txAsString().c_str());
    TEST_ASSERT_EQUAL_UINT(flushes, serial.flushCount());
    TEST_ASSERT_TRUE(ve.hexRequestBusy());
    TEST_ASSERT_EQUAL_HEX16(0xEDF0, ve.hexRequestRegister());

    ve.loop();
    TEST_ASSERT_TRUE(ve.hexRequestBusy());

    // A reply for another register does not resolve the request.
    serial.injectRx(syntheticHexFrame(VeDirectHex::RSP_GET, {0x01, 0x02, 0x00, 0x03}));
    ve.loop();
    TEST_ASSERT_TRUE(ve.hexRequestBusy());

    serial.injectRx(syntheticHexFrame(VeDirectHex::RSP_GET, {0xF0, 0xED, 0x00, 0x96, 0x00}));
    ve.loop();
    TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_OK, ve.hexRequestStatus());
    TEST_ASSERT_FALSE(ve.hexRequestBusy());
    TEST_ASSERT_EQUAL_UINT32(150, ve.hexRequestValue());
    TEST_ASSERT_EQUAL_HEX8(0, ve.hexRequestFlags());

    mockAdvanceMillis(5000);  // the outcome stays until the next request
    ve.loop();
    TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_OK, ve.hexRequestStatus());
}

void test_request_set_flags() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    unsigned flushes = serial.flushCount();
    TEST_ASSERT_TRUE(ve.hexRequestSet(0x2015, 0x0102, 2));
    TEST_ASSERT_EQUAL_STRING(
        syntheticHexFrame(VeDirectHex::CMD_SET, {0x15, 0x20, 0x00, 0x02, 0x01}).c_str(),
        serial.txAsString().c_str());
    TEST_ASSERT_EQUAL_UINT(flushes, serial.flushCount());

    serial.injectRx(syntheticHexFrame(VeDirectHex::RSP_SET, {0x15, 0x20, 0x04, 0x02, 0x01}));
    ve.loop();
    TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_FLAGS, ve.hexRequestStatus());
    TEST_ASSERT_EQUAL_HEX8(0x04, ve.hexRequestFlags());
    TEST_ASSERT_EQUAL_UINT32(0x0102, ve.hexRequestValue());
}

void test_request_error_nibbles() {
    const uint8_t nibbles[] = {4, 2, 3};
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    for (uint8_t n : nibbles) {
        TEST_ASSERT_TRUE(ve.hexRequestGet(kReg));
        serial.injectRx(syntheticHexFrame(n, {0xAA, 0xAA}));
        ve.loop();
        TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_ERROR, ve.hexRequestStatus());
    }
}

void test_request_timeout_and_late_reply() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    TEST_ASSERT_TRUE(ve.hexRequestGet(kReg, 100));
    size_t sent = serial.txBuffer().size();
    ve.loop();
    TEST_ASSERT_TRUE(ve.hexRequestBusy());
    mockAdvanceMillis(100);
    ve.loop();
    TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_TIMEOUT, ve.hexRequestStatus());
    TEST_ASSERT_EQUAL_UINT(sent, serial.txBuffer().size());  // no retry

    // The late reply is ignored, also when a Set of that register is pending.
    std::string late = syntheticHexFrame(VeDirectHex::RSP_GET, {0x00, 0x02, 0x00, 0x01});
    serial.injectRx(late);
    ve.loop();
    TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_TIMEOUT, ve.hexRequestStatus());

    TEST_ASSERT_TRUE(ve.hexRequestSet(kReg, 4));
    serial.injectRx(late);
    ve.loop();
    TEST_ASSERT_TRUE(ve.hexRequestBusy());
}

void test_request_refused_when_not_possible() {
    HardwareSerial serial;
    VeDirectArduino ve;
    TEST_ASSERT_FALSE(ve.hexRequestGet(kReg));  // no stream
    TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_IDLE, ve.hexRequestStatus());

    ve.attach(serial);
    TEST_ASSERT_TRUE(ve.hexRequestGet(kReg));
    size_t sent = serial.txBuffer().size();
    TEST_ASSERT_FALSE(ve.hexRequestGet(0x0201));
    TEST_ASSERT_FALSE(ve.hexRequestSet(0x0201, 1));
    TEST_ASSERT_EQUAL_UINT(sent, serial.txBuffer().size());
    TEST_ASSERT_EQUAL_HEX16(kReg, ve.hexRequestRegister());
}

void test_blocking_calls_refused_while_pending() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    TEST_ASSERT_TRUE(ve.hexRequestGet(kReg));
    size_t sent = serial.txBuffer().size();
    serial.injectRx(syntheticHexFrame(VeDirectHex::RSP_GET, {0x00, 0x02, 0x00, 0x01}));

    uint32_t value = 0;
    uint16_t pid = 0;
    TEST_ASSERT_FALSE(ve.hexGet(kReg, &value));
    TEST_ASSERT_FALSE(ve.hexSet(kReg, 1));
    TEST_ASSERT_FALSE(ve.hexPing());
    TEST_ASSERT_FALSE(ve.getProductId(&pid));
    TEST_ASSERT_EQUAL_UINT(sent, serial.txBuffer().size());
    TEST_ASSERT_TRUE(ve.hexRequestBusy());  // only loop() resolves it

    ve.loop();
    TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_OK, ve.hexRequestStatus());
}

void test_async_dispatched_while_pending() {
    HardwareSerial serial;
    VeDirectArduino ve;
    AsyncCapture cap;
    ve.attach(serial);
    ve.onAsync(asyncCb, &cap);
    TEST_ASSERT_TRUE(ve.hexRequestGet(kReg));
    // Same register as the request: still a notification, not the reply.
    serial.injectRx(syntheticHexFrame(VeDirectHex::RSP_ASYNC, {0x00, 0x02, 0x00, 0x04}));
    ve.loop();
    TEST_ASSERT_EQUAL_INT(1, cap.count);
    TEST_ASSERT_EQUAL_HEX16(kReg, cap.lastReg);
    TEST_ASSERT_EQUAL_UINT32(4, cap.lastValue);
    TEST_ASSERT_TRUE(ve.hexRequestBusy());
}

void test_request_from_async_callback() {
    HardwareSerial serial;
    VeDirectArduino ve;
    RequestFromCallback ctx = {&ve, false};
    ve.attach(serial);
    ve.onAsync(requestCb, &ctx);
    std::string async = syntheticHexFrame(VeDirectHex::RSP_ASYNC, {0x01, 0x02, 0x00, 0x05});

    // Refused during a blocking exchange, which completes normally.
    serial.injectRx(async);
    serial.injectRx(kSyntheticPingReply);
    TEST_ASSERT_TRUE(ve.hexPing());
    TEST_ASSERT_FALSE(ctx.started);

    // Accepted from loop(), and not timed out by that same loop() call.
    serial.injectRx(async);
    ve.loop();
    TEST_ASSERT_TRUE(ctx.started);
    TEST_ASSERT_TRUE(ve.hexRequestBusy());
}

// --- HEX replies inside the Text stream ----------------------------------

void test_set_reply_inside_text_block() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    TEST_ASSERT_TRUE(ve.hexRequestSet(kReg, 4));

    std::string text = syntheticBlockA();
    size_t mid = text.find("13312") + 2;
    serial.injectRx(text.substr(0, mid) +
                    syntheticHexFrame(VeDirectHex::RSP_SET, {0x00, 0x02, 0x00, 0x04}) +
                    text.substr(mid));
    TEST_ASSERT_TRUE(ve.loop());
    TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_OK, ve.hexRequestStatus());
    TEST_ASSERT_EQUAL_UINT32(1, ve.validBlockCount());
    TEST_ASSERT_EQUAL_UINT32(0, ve.invalidBlockCount());
    TEST_ASSERT_EQUAL_INT32(13312, ve.field(VE_FIELD_V).value);
}

void test_ten_blocks_with_get_replies_between() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    for (int n = 0; n < 10; ++n) {
        if (n > 0) {
            TEST_ASSERT_TRUE(ve.hexRequestGet(kReg));
            serial.injectRx(syntheticHexFrame(VeDirectHex::RSP_GET,
                                              {0x00, 0x02, 0x00, (uint8_t)n}));
        }
        serial.injectRx((n % 2) ? syntheticBlockB() : syntheticBlockA());
        TEST_ASSERT_TRUE(ve.loop());
        if (n > 0) {
            TEST_ASSERT_EQUAL_INT(VeDirectArduino::HEX_REQ_OK, ve.hexRequestStatus());
            TEST_ASSERT_EQUAL_UINT32(n, ve.hexRequestValue());
        }
    }
    TEST_ASSERT_EQUAL_UINT32(10, ve.validBlockCount());
    TEST_ASSERT_EQUAL_UINT32(0, ve.invalidBlockCount());
}

// --- Blocking calls against the reference replies -------------------------

void test_firmware_version_24() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    serial.injectRx(kSyntheticFirmwareReply);
    uint32_t ver = 0;
    TEST_ASSERT_TRUE(ve.getFirmwareVersion24(&ver));
    TEST_ASSERT_EQUAL_HEX32(0x0112FF, ver);
}

void test_firmware_version_unknown_reply_fails_fast() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    serial.injectRx(kSyntheticUnknownReply);
    uint16_t ver = 0;
    unsigned long t0 = millis();
    TEST_ASSERT_FALSE(ve.getFirmwareVersion(&ver));
    TEST_ASSERT_LESS_THAN_UINT32(50, millis() - t0);
}

void test_hexget_checksum_error_reply_fails_fast() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    serial.injectRx(kSyntheticChecksumErrorReply);
    uint32_t value = 0;
    unsigned long t0 = millis();
    TEST_ASSERT_FALSE(ve.hexGet(kReg, &value));
    TEST_ASSERT_LESS_THAN_UINT32(50, millis() - t0);
}

void test_product_id_and_ping_reference_replies() {
    HardwareSerial serial;
    VeDirectArduino ve;
    ve.attach(serial);
    serial.injectRx(kSyntheticProductIdReply);
    uint16_t pid = 0;
    TEST_ASSERT_TRUE(ve.getProductId(&pid));
    TEST_ASSERT_EQUAL_HEX16(0xA3F0, pid);

    serial.injectRx(kSyntheticPingReply);
    TEST_ASSERT_TRUE(ve.hexPing());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_attach_uses_stream_without_begin);
    RUN_TEST(test_attach_without_data);
    RUN_TEST(test_begin_starts_serial_once);
    RUN_TEST(test_fields_merge_blocks_with_own_ages);
    RUN_TEST(test_request_get_ok);
    RUN_TEST(test_request_set_flags);
    RUN_TEST(test_request_error_nibbles);
    RUN_TEST(test_request_timeout_and_late_reply);
    RUN_TEST(test_request_refused_when_not_possible);
    RUN_TEST(test_blocking_calls_refused_while_pending);
    RUN_TEST(test_async_dispatched_while_pending);
    RUN_TEST(test_request_from_async_callback);
    RUN_TEST(test_set_reply_inside_text_block);
    RUN_TEST(test_ten_blocks_with_get_replies_between);
    RUN_TEST(test_firmware_version_24);
    RUN_TEST(test_firmware_version_unknown_reply_fails_fast);
    RUN_TEST(test_hexget_checksum_error_reply_fails_fast);
    RUN_TEST(test_product_id_and_ping_reference_replies);
    return UNITY_END();
}
