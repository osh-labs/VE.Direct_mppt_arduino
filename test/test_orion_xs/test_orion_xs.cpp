// Host unit tests for VeDirectOrionXS: telemetry, write gate, charger on/off
// and the temporary charge-current limit.
// Run with:  pio test -e native -f test_orion_xs
//
// Every frame here is synthetic; none was captured from hardware.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include <unity.h>
#include <limits.h>
#include <string>
#include <utility>
#include <vector>

#include "VeDirectOrionXS.h"          // pulls in the mock <Arduino.h>

typedef VeDirectOrionXS Orion;

static const uint16_t kRegMode    = 0x0200;
static const uint16_t kRegNetwork = 0x200E;
static const uint16_t kRegLimit   = 0x2015;

// --- Helpers ------------------------------------------------------------

static char hexChar(uint8_t n) {
    n &= 0x0F;
    return (n < 10) ? (char)('0' + n) : (char)('A' + n - 10);
}

// SYNTHETIC frame: not captured from hardware
static std::string makeHexFrame(uint8_t nibble, const std::vector<uint8_t>& payload) {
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
static std::string syntheticSetReply(uint16_t reg, uint8_t flags, uint32_t value,
                                     uint8_t len) {
    std::vector<uint8_t> p = {(uint8_t)reg, (uint8_t)(reg >> 8), flags};
    for (uint8_t i = 0; i < len; ++i) p.push_back((uint8_t)(value >> (8 * i)));
    return makeHexFrame(VeDirectHex::RSP_SET, p);
}

// SYNTHETIC frame: not captured from hardware
static std::string syntheticBlock(const std::string& pid, const std::string& cs = "3",
                                  const std::string& offReason = "0x00000000") {
    const std::vector<std::pair<std::string, std::string>> fields = {
        {"PID", pid},        {"FWE", "0112FF"},    {"SER#", "SYNTHETIC00"},
        {"V", "13420"},      {"I", "32000"},       {"P", "429"},
        {"DC_IN_V", "1412"}, {"DC_IN_I", "325"},   {"DC_IN_P", "459"},
        {"CS", cs},          {"OR", offReason},    {"ERR", "0"}};
    std::string f;
    for (const auto& kv : fields) f += "\r\n" + kv.first + "\t" + kv.second;
    f += "\r\nChecksum\t";
    uint8_t sum = 0;
    for (char c : f) sum += (uint8_t)c;
    f += (char)((256 - sum) & 0xFF);
    return f;
}

static const char kOrion[] = "0xA3F0";
static const char kShunt[] = "0xA389";

struct TxFrame {
    unsigned long ms;
    VeDirectHexProtocol::Frame f;
};

// Every frame sent in every scenario, for the audit at the end.
static std::vector<VeDirectHexProtocol::Frame> g_audit;

// A simulated charger. Each step advances the clock by 50 ms, calls loop() once
// and records what was transmitted.
struct Sim {
    HardwareSerial serial;
    Orion orion;
    VeDirectHexProtocol dec;
    size_t txPos = 0;
    std::vector<TxFrame> tx;

    bool reply = true;            // answer Set frames
    uint8_t limitFlags = 0;       // flags of 0x2015 replies
    bool textDuringRun = false;   // send Text, with replies only inside a block
    bool half = false;
    unsigned long maxAge = 0;
    std::string queued;

    explicit Sim(const char* pid = kOrion) {
        orion.attach(serial);
        if (pid) {
            serial.injectRx(syntheticBlock(pid));
            loopOnce();
        }
    }
    ~Sim() {
        collect();
        for (const TxFrame& t : tx) g_audit.push_back(t.f);
    }

    void collect() {
        const std::vector<uint8_t>& b = serial.txBuffer();
        for (; txPos < b.size(); ++txPos) {
            if (!dec.feed(b[txPos])) continue;
            const VeDirectHexProtocol::Frame f = dec.lastFrame();
            TEST_ASSERT_TRUE(f.checksumOk);
            tx.push_back({g_mockMillis, f});
            if (reply && f.respType == VeDirectHex::CMD_SET) {
                queued += syntheticSetReply(
                    f.reg, f.reg == kRegLimit ? limitFlags : 0, f.value, f.valueLen);
            }
        }
    }

    void loopOnce() {
        const size_t before = tx.size();
        const unsigned long t0 = g_mockMillis;
        orion.loop();
        TEST_ASSERT_LESS_THAN_UINT32(20, g_mockMillis - t0);
        TEST_ASSERT_EQUAL_UINT(0, serial.flushCount());
        collect();
        TEST_ASSERT_LESS_OR_EQUAL_UINT(before + 1, tx.size());
    }

    void step() {
        mockAdvanceMillis(50);
        if (textDuringRun) {
            const std::string block = syntheticBlock(kOrion);
            const size_t cut = block.find("DC_IN_V") + 3;  // inside a label
            if (!half) {
                serial.injectRx(block.substr(0, cut));
                serial.injectRx(queued);
                queued.clear();
            } else {
                serial.injectRx(block.substr(cut));
            }
            half = !half;
        } else {
            serial.injectRx(queued);
            queued.clear();
        }
        loopOnce();
        if (textDuringRun && orion.validBlockCount() > 1) {
            const unsigned long age = orion.outputCurrent_mA().ageMs;
            if (age > maxAge) maxAge = age;
        }
    }

    void run(unsigned long ms) {
        const unsigned long t0 = g_mockMillis;
        while (g_mockMillis - t0 < ms) step();
    }

    // Bring a limit to ACTIVE and forget the frames that did it.
    void activate(uint32_t mA) {
        TEST_ASSERT_TRUE(orion.setTemporaryCurrentLimit(mA));
        run(500);
        TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, orion.limitState());
    }

    void forget() {
        for (const TxFrame& t : tx) g_audit.push_back(t.f);
        tx.clear();
    }

    int count(uint16_t reg) const {
        int n = 0;
        for (const TxFrame& t : tx) n += (t.f.reg == reg);
        return n;
    }
};

static void assertSet(const TxFrame& t, uint16_t reg, uint32_t value, uint8_t len) {
    TEST_ASSERT_EQUAL_HEX8(VeDirectHex::CMD_SET, t.f.respType);
    TEST_ASSERT_EQUAL_HEX16(reg, t.f.reg);
    TEST_ASSERT_EQUAL_UINT32(value, t.f.value);
    TEST_ASSERT_EQUAL_UINT8(len, t.f.valueLen);
}

static void assertGaps(const std::vector<TxFrame>& tx, unsigned long lo, unsigned long hi) {
    TEST_ASSERT_GREATER_THAN_UINT(1, tx.size());
    for (size_t i = 1; i < tx.size(); ++i) {
        TEST_ASSERT_GREATER_OR_EQUAL_UINT32(lo, tx[i].ms - tx[i - 1].ms);
        TEST_ASSERT_LESS_OR_EQUAL_UINT32(hi, tx[i].ms - tx[i - 1].ms);
    }
}

void setUp() { mockResetMillis(); }
void tearDown() {}

// --- Telemetry ----------------------------------------------------------

void test_telemetry_and_units() {
    Sim s;
    const Orion& o = s.orion;
    TEST_ASSERT_TRUE(o.isOrionXS());
    TEST_ASSERT_EQUAL_HEX32(0xA3F0, o.productId().value);
    TEST_ASSERT_EQUAL_HEX32(0x0112FF, o.firmwareVersion24().value);
    TEST_ASSERT_EQUAL_INT32(13420, o.outputVoltage_mV().value);
    TEST_ASSERT_EQUAL_INT32(32000, o.outputCurrent_mA().value);
    TEST_ASSERT_EQUAL_INT32(429, o.outputPower_W().value);
    TEST_ASSERT_EQUAL_INT32(14120, o.inputVoltage_mV().value);
    TEST_ASSERT_EQUAL_INT32(32500, o.inputCurrent_mA().value);
    TEST_ASSERT_EQUAL_INT32(459, o.inputPower_W().value);
    TEST_ASSERT_EQUAL_INT32(VeDirectArduino::CS_BULK, o.chargeState().value);
    TEST_ASSERT_TRUE(o.errorCode().valid());
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, o.deviceMode().state);
    TEST_ASSERT_EQUAL_UINT32(1, o.validBlockCount());
    TEST_ASSERT_LESS_THAN_UINT32(50, o.msSinceLastBlock());

    s.serial.injectRx(syntheticBlock("0xA3F1", "11", "0x00000004"));
    TEST_ASSERT_TRUE(s.orion.loop());
    TEST_ASSERT_TRUE(o.isOrionXS());
    TEST_ASSERT_EQUAL_INT32(VeDirectArduino::CS_POWER_SUPPLY, o.chargeState().value);
    TEST_ASSERT_TRUE((uint32_t)o.offReason().value & VeDirectOffReason::DEVICE_MODE);
}

// --- Write gate ---------------------------------------------------------

static void checkGateClosed(const char* pid) {
    Sim s(pid);
    TEST_ASSERT_FALSE(s.orion.writesAllowed());
    TEST_ASSERT_TRUE(s.orion.setTemporaryCurrentLimit(20000));
    TEST_ASSERT_FALSE(s.orion.requestChargerEnabled(false));
    s.run(120000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_PENDING, s.orion.limitState());
    TEST_ASSERT_EQUAL_UINT(0, s.serial.txBuffer().size());

    // A release is held back too, and still ends after 60 s.
    s.orion.clearTemporaryCurrentLimit();
    s.run(61000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_INACTIVE, s.orion.limitState());
    TEST_ASSERT_EQUAL_UINT(0, s.serial.txBuffer().size());
}

void test_gate_closed_before_any_block() { checkGateClosed(nullptr); }
void test_gate_closed_for_other_product() { checkGateClosed(kShunt); }

void test_gate_can_be_disabled() {
    Sim s(kShunt);
    s.orion.requireProductMatch(false);
    TEST_ASSERT_TRUE(s.orion.requestChargerEnabled(false));
    s.activate(20000);
    TEST_ASSERT_EQUAL_INT(3, (int)s.tx.size());
    TEST_ASSERT_EQUAL_INT(Orion::CMD_OK, s.orion.chargerCommandStatus());
}

void test_gate_closes_again_after_attach() {
    Sim s;
    s.activate(20000);
    s.reply = false;
    TEST_ASSERT_TRUE(s.orion.requestChargerEnabled(false));
    s.step();
    TEST_ASSERT_EQUAL_INT(Orion::CMD_PENDING, s.orion.chargerCommandStatus());
    s.forget();

    // The old PID is still readable but says nothing about the new device.
    s.orion.attach(s.serial);
    TEST_ASSERT_EQUAL_INT(Orion::CMD_FAILED, s.orion.chargerCommandStatus());
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_PENDING, s.orion.limitState());
    TEST_ASSERT_TRUE(s.orion.productId().valid());
    TEST_ASSERT_FALSE(s.orion.isOrionXS());
    TEST_ASSERT_FALSE(s.orion.writesAllowed());
    TEST_ASSERT_FALSE(s.orion.requestChargerEnabled(false));
    s.run(5000);
    TEST_ASSERT_EQUAL_INT(0, (int)s.tx.size());

    s.serial.injectRx(syntheticBlock(kShunt));
    s.run(5000);
    TEST_ASSERT_FALSE(s.orion.writesAllowed());
    TEST_ASSERT_EQUAL_INT(0, (int)s.tx.size());

    s.reply = true;
    s.serial.injectRx(syntheticBlock(kOrion));
    s.run(500);
    TEST_ASSERT_TRUE(s.orion.writesAllowed());
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    TEST_ASSERT_TRUE(s.orion.requestChargerEnabled(true));
}

void test_gate_sees_pid_received_during_attach() {
    HardwareSerial serial;
    Orion o;
    serial.injectRx(syntheticBlock(kOrion));
    TEST_ASSERT_TRUE(o.attach(serial));
    TEST_ASSERT_TRUE(o.writesAllowed());
}

void test_queued_command_fails_when_gate_closes() {
    Sim s;
    TEST_ASSERT_TRUE(s.orion.requestChargerEnabled(true));
    s.serial.injectRx(syntheticBlock(kShunt));
    s.run(1000);
    TEST_ASSERT_EQUAL_INT(Orion::CMD_FAILED, s.orion.chargerCommandStatus());
    TEST_ASSERT_EQUAL_INT(0, (int)s.tx.size());
}

// --- Temporary limit ----------------------------------------------------

void test_limit_normal() {
    Sim s;
    s.reply = false;
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_INACTIVE, s.orion.limitState());
    TEST_ASSERT_TRUE(s.orion.msSinceLimitConfirmed() == ULONG_MAX);
    TEST_ASSERT_TRUE(s.orion.setTemporaryCurrentLimit(20000));
    TEST_ASSERT_EQUAL_UINT32(20000, s.orion.temporaryCurrentLimit_mA());

    s.step();
    s.step();
    TEST_ASSERT_EQUAL_INT(1, (int)s.tx.size());
    assertSet(s.tx[0], kRegNetwork, 0x05, 1);

    s.serial.injectRx(syntheticSetReply(kRegNetwork, 0, 0x05, 1));
    s.step();
    s.step();
    TEST_ASSERT_EQUAL_INT(2, (int)s.tx.size());
    assertSet(s.tx[1], kRegLimit, 200, 2);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_PENDING, s.orion.limitState());

    s.serial.injectRx(syntheticSetReply(kRegLimit, 0, 200, 2));
    s.step();
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    TEST_ASSERT_LESS_THAN_UINT32(500, s.orion.msSinceLimitConfirmed());
}

void test_limit_refresh() {
    Sim s;
    s.activate(20000);
    // Repeating the value, as a control loop would, changes nothing.
    const unsigned long t0 = g_mockMillis;
    while (g_mockMillis - t0 < 60000) {
        TEST_ASSERT_TRUE(s.orion.setTemporaryCurrentLimit(20000));
        s.step();
        TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    }
    TEST_ASSERT_EQUAL_INT(10, (int)s.tx.size());  // at 0, 15, 30, 45 and 60 s
    for (size_t i = 0; i < s.tx.size(); i += 2) {
        assertSet(s.tx[i], kRegNetwork, 0x05, 1);
        assertSet(s.tx[i + 1], kRegLimit, 200, 2);
        if (i > 0) {
            TEST_ASSERT_UINT32_WITHIN(500, 15000, s.tx[i].ms - s.tx[i - 2].ms);
        }
    }
}

void test_refresh_interval_is_clamped() {
    const unsigned long asked[]  = {1, 100000};
    const unsigned long actual[] = {5000, 30000};
    for (int k = 0; k < 2; ++k) {
        Sim s;
        s.orion.setLimitRefreshInterval(asked[k]);
        s.activate(20000);
        s.run(31000);
        TEST_ASSERT_GREATER_OR_EQUAL_INT(4, (int)s.tx.size());
        TEST_ASSERT_UINT32_WITHIN(500, actual[k], s.tx[2].ms - s.tx[0].ms);
    }
}

void test_limit_expiry_and_recovery() {
    Sim s;
    s.activate(20000);
    s.forget();
    s.reply = false;
    while (s.orion.msSinceLimitConfirmed() < 54000) s.step();
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    while (s.orion.msSinceLimitConfirmed() < 56000) s.step();
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_LOST, s.orion.limitState());
    s.run(20000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_LOST, s.orion.limitState());
    TEST_ASSERT_EQUAL_INT((int)s.tx.size(), s.count(kRegNetwork));
    assertGaps(s.tx, 2000, 3000);

    s.reply = true;
    s.run(3500);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
}

void test_limit_never_confirmed() {
    Sim s;
    s.reply = false;
    s.orion.setTemporaryCurrentLimit(20000);
    for (int i = 0; i < 2400; ++i) {
        s.step();
        TEST_ASSERT_EQUAL_INT(Orion::LIMIT_PENDING, s.orion.limitState());
    }
    TEST_ASSERT_TRUE(s.orion.msSinceLimitConfirmed() == ULONG_MAX);
    assertGaps(s.tx, 2000, 3000);
}

void test_limit_value_change() {
    Sim s;
    s.activate(20000);
    s.run(5000);
    s.forget();
    const unsigned long t0 = g_mockMillis;
    TEST_ASSERT_TRUE(s.orion.setTemporaryCurrentLimit(10000));
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_PENDING, s.orion.limitState());
    s.run(2000);
    TEST_ASSERT_EQUAL_INT(2, (int)s.tx.size());
    TEST_ASSERT_LESS_THAN_UINT32(2000, s.tx[0].ms - t0);
    assertSet(s.tx[0], kRegNetwork, 0x05, 1);
    assertSet(s.tx[1], kRegLimit, 100, 2);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
}

void test_limit_value_change_in_flight() {
    Sim s;
    s.orion.setTemporaryCurrentLimit(20000);
    while (s.count(kRegLimit) == 0) s.step();
    // The reply to the old value must not confirm the new one.
    s.orion.setTemporaryCurrentLimit(10000);
    s.step();
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_PENDING, s.orion.limitState());
    s.run(2000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    TEST_ASSERT_EQUAL_INT(4, (int)s.tx.size());
    assertSet(s.tx[3], kRegLimit, 100, 2);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(1000, s.tx[2].ms - s.tx[0].ms);
}

void test_limit_ramp_keeps_the_charger_refreshed() {
    // A value that changes on every pass must still be written about once a second.
    Sim s;
    for (uint32_t i = 0; i < 200; ++i) {
        TEST_ASSERT_TRUE(s.orion.setTemporaryCurrentLimit(10000 + 100 * i));
        s.step();
    }
    TEST_ASSERT_GREATER_OR_EQUAL_INT(8, s.count(kRegLimit));
    TEST_ASSERT_LESS_OR_EQUAL_INT(11, s.count(kRegLimit));
    s.run(2000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    TEST_ASSERT_EQUAL_UINT32(299, s.tx.back().f.value);
}

void test_limit_rounding_and_range() {
    Sim s;
    TEST_ASSERT_FALSE(s.orion.setTemporaryCurrentLimit(50001));
    s.run(3000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_INACTIVE, s.orion.limitState());
    TEST_ASSERT_EQUAL_INT(0, (int)s.tx.size());

    s.activate(19990);
    assertSet(s.tx[1], kRegLimit, 199, 2);
    TEST_ASSERT_EQUAL_UINT32(19900, s.orion.temporaryCurrentLimit_mA());
    TEST_ASSERT_FALSE(s.orion.setTemporaryCurrentLimit(50001));
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    TEST_ASSERT_EQUAL_UINT32(19900, s.orion.temporaryCurrentLimit_mA());
}

void test_limit_parameter_error() {
    Sim s;
    s.limitFlags = 0x04;
    s.orion.setTemporaryCurrentLimit(20000);
    s.run(10000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_PENDING, s.orion.limitState());
    TEST_ASSERT_EQUAL_HEX8(0x04, s.orion.lastLimitFlags());
    TEST_ASSERT_GREATER_OR_EQUAL_INT(4, s.count(kRegLimit));

    s.limitFlags = 0;
    s.run(3000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    TEST_ASSERT_EQUAL_HEX8(0, s.orion.lastLimitFlags());
}

// --- Clear --------------------------------------------------------------

void test_clear_confirmed() {
    Sim s;
    s.orion.clearTemporaryCurrentLimit();  // nothing to clear
    s.run(1000);
    TEST_ASSERT_EQUAL_INT(0, (int)s.tx.size());

    s.activate(20000);
    s.forget();
    s.orion.clearTemporaryCurrentLimit();
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_RELEASING, s.orion.limitState());
    s.run(60000);
    TEST_ASSERT_EQUAL_INT(1, (int)s.tx.size());
    assertSet(s.tx[0], kRegNetwork, 0x00, 1);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_INACTIVE, s.orion.limitState());
    TEST_ASSERT_EQUAL_UINT32(0, s.orion.temporaryCurrentLimit_mA());
}

void test_clear_without_reply() {
    Sim s;
    s.activate(20000);
    s.forget();
    s.reply = false;
    const unsigned long t0 = g_mockMillis;
    s.orion.clearTemporaryCurrentLimit();
    while (g_mockMillis - t0 < 59800) {
        s.step();
        s.orion.clearTemporaryCurrentLimit();  // must not extend the timeout
        TEST_ASSERT_EQUAL_INT(Orion::LIMIT_RELEASING, s.orion.limitState());
    }
    s.run(300);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_INACTIVE, s.orion.limitState());
    for (const TxFrame& t : s.tx) assertSet(t, kRegNetwork, 0x00, 1);
    assertGaps(s.tx, 2000, 3000);

    s.forget();
    s.run(30000);
    TEST_ASSERT_EQUAL_INT(0, (int)s.tx.size());
}

void test_clear_while_limit_write_in_flight() {
    Sim s;
    s.orion.setTemporaryCurrentLimit(20000);
    while (s.count(kRegLimit) == 0) s.step();
    s.orion.clearTemporaryCurrentLimit();
    s.run(2000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_INACTIVE, s.orion.limitState());
    TEST_ASSERT_EQUAL_INT(3, (int)s.tx.size());
    assertSet(s.tx[2], kRegNetwork, 0x00, 1);
}

void test_new_limit_while_releasing() {
    Sim s;
    s.activate(20000);
    s.run(2000);
    s.forget();
    s.orion.clearTemporaryCurrentLimit();
    s.step();  // the release is in flight
    s.orion.setTemporaryCurrentLimit(20000);
    s.run(2000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    TEST_ASSERT_EQUAL_INT(3, (int)s.tx.size());
    assertSet(s.tx[0], kRegNetwork, 0x00, 1);
    assertSet(s.tx[1], kRegNetwork, 0x05, 1);
    assertSet(s.tx[2], kRegLimit, 200, 2);
}

// --- Charger command ----------------------------------------------------

void test_charger_command() {
    Sim s;
    TEST_ASSERT_EQUAL_INT(Orion::CMD_NONE, s.orion.chargerCommandStatus());
    TEST_ASSERT_TRUE(s.orion.requestChargerEnabled(false));
    TEST_ASSERT_FALSE(s.orion.requestChargerEnabled(true));  // one at a time
    TEST_ASSERT_EQUAL_INT(Orion::CMD_PENDING, s.orion.chargerCommandStatus());
    s.run(5000);
    TEST_ASSERT_EQUAL_INT(Orion::CMD_OK, s.orion.chargerCommandStatus());
    TEST_ASSERT_EQUAL_INT(1, (int)s.tx.size());
    assertSet(s.tx[0], kRegMode, 4, 1);

    TEST_ASSERT_TRUE(s.orion.requestChargerEnabled(true));
    s.run(5000);
    TEST_ASSERT_EQUAL_INT(Orion::CMD_OK, s.orion.chargerCommandStatus());
    TEST_ASSERT_EQUAL_INT(2, (int)s.tx.size());
    assertSet(s.tx[1], kRegMode, 1, 1);
}

void test_charger_command_failures() {
    Sim s;
    s.reply = false;
    s.orion.requestChargerEnabled(false);
    s.run(5000);
    TEST_ASSERT_EQUAL_INT(Orion::CMD_FAILED, s.orion.chargerCommandStatus());
    TEST_ASSERT_EQUAL_INT(1, (int)s.tx.size());

    s.orion.requestChargerEnabled(false);
    s.step();
    s.serial.injectRx(syntheticSetReply(kRegMode, 0x02, 4, 1));
    s.step();
    TEST_ASSERT_EQUAL_INT(Orion::CMD_FAILED, s.orion.chargerCommandStatus());
}

void test_late_reply_does_not_confirm_opposite_command() {
    Sim s;
    s.reply = false;
    s.orion.requestChargerEnabled(true);
    s.run(1000);
    TEST_ASSERT_EQUAL_INT(Orion::CMD_FAILED, s.orion.chargerCommandStatus());

    s.orion.requestChargerEnabled(false);
    s.step();
    s.serial.injectRx(syntheticSetReply(kRegMode, 0, 1, 1));  // answers "on"
    s.step();
    TEST_ASSERT_EQUAL_INT(Orion::CMD_FAILED, s.orion.chargerCommandStatus());
}

void test_command_goes_before_limit() {
    Sim s;
    s.orion.setTemporaryCurrentLimit(20000);
    s.orion.requestChargerEnabled(true);
    s.run(1000);
    TEST_ASSERT_EQUAL_INT(3, (int)s.tx.size());
    assertSet(s.tx[0], kRegMode, 1, 1);
    assertSet(s.tx[1], kRegNetwork, 0x05, 1);
    assertSet(s.tx[2], kRegLimit, 200, 2);
}

// --- Text during control ------------------------------------------------

void test_text_during_control() {
    Sim s;
    s.textDuringRun = true;
    s.activate(20000);
    s.run(60000);
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    TEST_ASSERT_GREATER_OR_EQUAL_INT(8, (int)s.tx.size());
    TEST_ASSERT_EQUAL_UINT32(0, s.orion.invalidBlockCount());
    TEST_ASSERT_GREATER_THAN_UINT32(400, s.orion.validBlockCount());
    TEST_ASSERT_LESS_THAN_UINT32(2000, s.maxAge);
}

// --- Blocking reads -----------------------------------------------------

void test_blocking_reads() {
    HardwareSerial serial;
    Orion o;
    o.attach(serial);

    // SYNTHETIC frame: not captured from hardware
    serial.injectRx(":702010000FF120139\n");
    uint32_t v = 0;
    TEST_ASSERT_TRUE(o.readFirmwareVersion(&v));
    TEST_ASSERT_EQUAL_HEX32(0x0112FF, v);

    serial.injectRx(makeHexFrame(VeDirectHex::RSP_GET, {0x00, 0x02, 0x00, 0x04}));
    uint8_t mode = 0;
    TEST_ASSERT_TRUE(o.readDeviceMode(&mode));
    TEST_ASSERT_EQUAL_UINT8(4, mode);

    serial.clearTx();
    serial.injectRx(makeHexFrame(VeDirectHex::RSP_GET, {0xF0, 0xED, 0x00, 0x40, 0x01}));
    TEST_ASSERT_TRUE(o.readStoredCurrentLimit_mA(&v));
    TEST_ASSERT_EQUAL_UINT32(32000, v);

    VeDirectHexProtocol dec;
    int frames = 0;
    for (uint8_t b : serial.txBuffer()) {
        if (!dec.feed(b)) continue;
        ++frames;
        TEST_ASSERT_EQUAL_HEX8(VeDirectHex::CMD_GET, dec.lastFrame().respType);
        TEST_ASSERT_EQUAL_HEX16(0xEDF0, dec.lastFrame().reg);
    }
    TEST_ASSERT_EQUAL_INT(1, frames);
}

void test_blocking_read_refused_while_in_flight() {
    Sim s;
    s.reply = false;
    s.orion.requestChargerEnabled(true);
    s.step();
    uint32_t v = 0;
    TEST_ASSERT_FALSE(s.orion.readStoredCurrentLimit_mA(&v));
    s.collect();
    TEST_ASSERT_EQUAL_INT(1, (int)s.tx.size());
}

// --- Audit: runs last, over every frame of every scenario above ---------

void test_audit_of_all_transmitted_frames() {
    TEST_ASSERT_GREATER_THAN_UINT(100, g_audit.size());
    for (const VeDirectHexProtocol::Frame& f : g_audit) {
        TEST_ASSERT_EQUAL_HEX8(VeDirectHex::CMD_SET, f.respType);
        if (f.reg == kRegMode) {
            TEST_ASSERT_TRUE(f.value == 1 || f.value == 4);
            TEST_ASSERT_EQUAL_UINT8(1, f.valueLen);
        } else if (f.reg == kRegNetwork) {
            TEST_ASSERT_TRUE(f.value == 0x00 || f.value == 0x05);
            TEST_ASSERT_EQUAL_UINT8(1, f.valueLen);
        } else {
            TEST_ASSERT_EQUAL_HEX16(kRegLimit, f.reg);
            TEST_ASSERT_LESS_OR_EQUAL_UINT32(500, f.value);
            TEST_ASSERT_EQUAL_UINT8(2, f.valueLen);
        }
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_telemetry_and_units);
    RUN_TEST(test_gate_closed_before_any_block);
    RUN_TEST(test_gate_closed_for_other_product);
    RUN_TEST(test_gate_can_be_disabled);
    RUN_TEST(test_gate_closes_again_after_attach);
    RUN_TEST(test_gate_sees_pid_received_during_attach);
    RUN_TEST(test_queued_command_fails_when_gate_closes);
    RUN_TEST(test_limit_normal);
    RUN_TEST(test_limit_refresh);
    RUN_TEST(test_refresh_interval_is_clamped);
    RUN_TEST(test_limit_expiry_and_recovery);
    RUN_TEST(test_limit_never_confirmed);
    RUN_TEST(test_limit_value_change);
    RUN_TEST(test_limit_value_change_in_flight);
    RUN_TEST(test_limit_ramp_keeps_the_charger_refreshed);
    RUN_TEST(test_limit_rounding_and_range);
    RUN_TEST(test_limit_parameter_error);
    RUN_TEST(test_clear_confirmed);
    RUN_TEST(test_clear_without_reply);
    RUN_TEST(test_clear_while_limit_write_in_flight);
    RUN_TEST(test_new_limit_while_releasing);
    RUN_TEST(test_charger_command);
    RUN_TEST(test_charger_command_failures);
    RUN_TEST(test_late_reply_does_not_confirm_opposite_command);
    RUN_TEST(test_command_goes_before_limit);
    RUN_TEST(test_text_during_control);
    RUN_TEST(test_blocking_reads);
    RUN_TEST(test_blocking_read_refused_while_in_flight);
    RUN_TEST(test_audit_of_all_transmitted_frames);
    return UNITY_END();
}
