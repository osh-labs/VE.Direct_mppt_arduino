// Host unit tests for the optional HEX polling of VeDirectOrionXS.
// Run with:  pio test -e native -f test_orion_poll
//
// Every frame here is synthetic; none was captured from hardware.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include <unity.h>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "VeDirectOrionXS.h"          // pulls in the mock <Arduino.h>

typedef VeDirectOrionXS Orion;

static const uint16_t kRegMode    = 0x0200;
static const uint16_t kRegNetwork = 0x200E;
static const uint16_t kRegLimit   = 0x2015;

// Every register that may be polled, in cycle order, with its value width.
struct Reg { uint16_t reg; uint8_t len; };
static const Reg kRegs[] = {
    {0xEDDB, 2}, {0x0200, 1}, {0x0207, 4}, {0x0201, 1}, {0xEDDA, 1},
    {0xEDBB, 2}, {0xEDBD, 2}, {0xEDBC, 4}, {0xED8D, 2}, {0xED8F, 2},
    {0xED8E, 4}, {0xEDF0, 2}, {0x200E, 1}, {0x2015, 2}};
static const int kRegCount = 14;

static uint8_t widthOf(uint16_t reg) {
    for (const Reg& r : kRegs) if (r.reg == reg) return r.len;
    TEST_FAIL_MESSAGE("register is not in the poll table");
    return 0;
}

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
static std::string syntheticReply(uint8_t type, uint16_t reg, uint8_t flags,
                                  uint32_t value, uint8_t len) {
    std::vector<uint8_t> p = {(uint8_t)reg, (uint8_t)(reg >> 8), flags};
    for (uint8_t i = 0; i < len; ++i) p.push_back((uint8_t)(value >> (8 * i)));
    return makeHexFrame(type, p);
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
    bool isGet() const { return f.respType == VeDirectHex::CMD_GET; }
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

    bool reply = true;
    bool control = false;         // the test makes control calls, so Sets are expected
    uint8_t getFlags = 0;
    std::map<uint16_t, uint32_t> regs;  // values for Get replies; default 0
    bool textDuringRun = false;   // send Text, with replies only inside a block
    bool half = false;
    std::string queued;

    explicit Sim(const char* pid = kOrion) {
        orion.attach(serial);
        if (pid) {
            serial.injectRx(syntheticBlock(pid));
            loopOnce();
        }
    }
    ~Sim() { forget(); }

    void collect() {
        const std::vector<uint8_t>& b = serial.txBuffer();
        for (; txPos < b.size(); ++txPos) {
            if (!dec.feed(b[txPos])) continue;
            const VeDirectHexProtocol::Frame f = dec.lastFrame();
            TEST_ASSERT_TRUE(f.checksumOk);
            const TxFrame t = {g_mockMillis, f};
            tx.push_back(t);
            if (!control) TEST_ASSERT_TRUE(t.isGet());  // polling adds no Set
            if (!reply) continue;
            queued += t.isGet()
                ? syntheticReply(VeDirectHex::RSP_GET, f.reg, getFlags, regs[f.reg],
                                 widthOf(f.reg))
                : syntheticReply(VeDirectHex::RSP_SET, f.reg, 0, f.value, f.valueLen);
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
    }

    void run(unsigned long ms) {
        const unsigned long t0 = g_mockMillis;
        while (g_mockMillis - t0 < ms) step();
    }

    // Step until one more frame is sent.
    void runToNextFrame() {
        const size_t before = tx.size();
        for (int i = 0; i < 1400 && tx.size() == before; ++i) step();
        TEST_ASSERT_EQUAL_UINT(before + 1, tx.size());
    }

    void activate(uint32_t mA) {
        control = true;
        TEST_ASSERT_TRUE(orion.setTemporaryCurrentLimit(mA));
        run(1500);
        TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, orion.limitState());
    }

    void forget() {
        for (const TxFrame& t : tx) g_audit.push_back(t.f);
        tx.clear();
    }

    int gets() const {
        int n = 0;
        for (const TxFrame& t : tx) n += t.isGet();
        return n;
    }

    VeReading at(int bit) const { return orion.polled((Orion::PollItem)(1u << bit)); }
};

static void assertNever(const VeReading& r) {
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, r.state);
    TEST_ASSERT_EQUAL_INT32(0, r.value);
    TEST_ASSERT_TRUE(r.ageMs == 0xFFFFFFFFUL);
}

static void assertValue(int32_t want, const VeReading& r) {
    TEST_ASSERT_TRUE(r.valid());
    TEST_ASSERT_EQUAL_INT32(want, r.value);
}

void setUp() { mockResetMillis(); }
void tearDown() {}

// --- Off by default, gate -----------------------------------------------

void test_off_by_default() {
    Sim s;
    s.textDuringRun = true;
    TEST_ASSERT_EQUAL_HEX16(0, s.orion.pollingItems());
    s.run(60000);
    TEST_ASSERT_GREATER_THAN_UINT32(400, s.orion.validBlockCount());
    TEST_ASSERT_EQUAL_UINT(0, s.serial.txBuffer().size());
}

void test_gate() {
    Sim s(nullptr);
    s.orion.setPolling(Orion::POLL_ALL, 1000);
    s.run(20000);
    s.serial.injectRx(syntheticBlock(kShunt));
    s.run(20000);
    TEST_ASSERT_EQUAL_UINT(0, s.serial.txBuffer().size());

    s.serial.injectRx(syntheticBlock(kOrion));
    s.run(5000);
    TEST_ASSERT_GREATER_THAN_INT(5, s.gets());

    // The old PID does not open the gate after another attach().
    s.orion.attach(s.serial);
    s.forget();
    s.run(5000);
    TEST_ASSERT_EQUAL_INT(0, (int)s.tx.size());
    s.serial.injectRx(syntheticBlock(kOrion));
    s.step();
    s.step();
    TEST_ASSERT_EQUAL_INT(1, (int)s.tx.size());
    TEST_ASSERT_EQUAL_HEX16(0xEDDB, s.tx[0].f.reg);  // a new cycle
}

// --- Cycle --------------------------------------------------------------

void test_cycle() {
    Sim s;
    s.orion.setPolling(Orion::POLL_STATUS, 5000);
    s.run(19000);
    TEST_ASSERT_EQUAL_INT(12, (int)s.tx.size());
    for (size_t i = 0; i < s.tx.size(); ++i) {
        TEST_ASSERT_TRUE(s.tx[i].isGet());
        TEST_ASSERT_EQUAL_HEX16(kRegs[i % 3].reg, s.tx[i].f.reg);
        if (i % 3) {
            // The reply takes one 50 ms step; the gap is counted from there.
            TEST_ASSERT_UINT32_WITHIN(75, 325, s.tx[i].ms - s.tx[i - 1].ms);
        }
        if (i >= 3) {
            TEST_ASSERT_UINT32_WITHIN(60, 5050, s.tx[i].ms - s.tx[i - 3].ms);
        }
    }
}

void test_cycle_longer_than_interval() {
    Sim s;
    s.orion.setPolling(Orion::POLL_ALL, 1000);
    s.run(20000);
    TEST_ASSERT_GREATER_THAN_INT(3 * kRegCount, (int)s.tx.size());
    for (size_t i = 0; i < s.tx.size(); ++i) {
        TEST_ASSERT_EQUAL_HEX16(kRegs[i % kRegCount].reg, s.tx[i].f.reg);
        if (i) TEST_ASSERT_GREATER_OR_EQUAL_UINT32(250, s.tx[i].ms - s.tx[i - 1].ms);
    }
}

void test_settings() {
    Sim s;
    s.orion.setPolling(0xC000 | Orion::POLL_DEVICE_MODE, 1);
    TEST_ASSERT_EQUAL_HEX16(Orion::POLL_DEVICE_MODE, s.orion.pollingItems());
    for (int i = 0; i < 200; ++i) {
        s.orion.setPolling(Orion::POLL_DEVICE_MODE, 1);  // repeating has no effect
        s.step();
    }
    TEST_ASSERT_INT_WITHIN(1, 10, (int)s.tx.size());
    for (size_t i = 1; i < s.tx.size(); ++i) {
        TEST_ASSERT_GREATER_OR_EQUAL_UINT32(990, s.tx[i].ms - s.tx[i - 1].ms);
    }

    s.orion.setPolling(Orion::POLL_DEVICE_MODE, 10000000UL);
    s.run(1000);
    s.forget();
    s.runToNextFrame();
    s.runToNextFrame();
    TEST_ASSERT_UINT32_WITHIN(100, 60050, s.tx[1].ms - s.tx[0].ms);

    // Stopping keeps the value, which ages.
    s.step();
    s.orion.setPolling(Orion::POLL_NONE);
    s.forget();
    s.run(70000);
    TEST_ASSERT_EQUAL_INT(0, (int)s.tx.size());
    TEST_ASSERT_TRUE(s.orion.polledDeviceMode().valid());
    TEST_ASSERT_GREATER_THAN_UINT32(69000, s.orion.polledDeviceMode().ageMs);
}

// --- Values -------------------------------------------------------------

void test_conversion() {
    Sim s;
    s.regs = {{0xEDDB, 0x0BB8}, {0x0200, 4},    {0x0207, 0x00000004}, {0x0201, 3},
              {0xEDDA, 33},     {0xEDBB, 1412}, {0xEDBD, 325},        {0xEDBC, 45900},
              {0xED8D, 1342},   {0xED8F, 320},  {0xED8E, 42900},      {0xEDF0, 320},
              {0x200E, 5},      {0x2015, 200}};
    s.orion.setPolling(Orion::POLL_ALL, 1000);
    s.run(6000);
    const int32_t want[] = {3000,   4,     4,     3,      33,    14120, 32500,
                            459000, 13420, 32000, 429000, 32000, 5,     20000};
    for (int i = 0; i < kRegCount; ++i) assertValue(want[i], s.at(i));

    const Orion& o = s.orion;
    assertValue(3000, o.chargerTemperature_centiC());
    assertValue(4, o.polledDeviceMode());
    assertValue(4, o.polledOffReason());
    assertValue(32000, o.storedCurrentLimit_mA());
    assertValue(20000, o.activeCurrentLimit_mA());
    assertValue(5, o.networkMode());
    TEST_ASSERT_LESS_THAN_UINT32(5000, o.networkMode().ageMs);
    TEST_ASSERT_EQUAL_UINT32(0, o.pollFailureCount());

    s.regs[0xEDDB] = 0xFF38;
    s.run(6000);
    assertValue(-200, o.chargerTemperature_centiC());
}

void test_flags_timeout_and_error() {
    Sim s;
    s.regs[0xEDDB] = 3000;
    s.orion.setPolling(Orion::POLL_CHARGER_TEMPERATURE, 5000);
    s.run(1000);
    assertValue(3000, s.orion.chargerTemperature_centiC());

    s.reply = false;
    s.runToNextFrame();
    s.run(1000);  // times out
    TEST_ASSERT_EQUAL_UINT32(1, s.orion.pollFailureCount());
    assertValue(3000, s.orion.chargerTemperature_centiC());
    TEST_ASSERT_GREATER_THAN_UINT32(5000, s.orion.chargerTemperature_centiC().ageMs);

    s.runToNextFrame();
    s.serial.injectRx(makeHexFrame(VeDirectHex::RSP_ERROR, {0xAA, 0xAA}));
    s.step();
    TEST_ASSERT_EQUAL_UINT32(2, s.orion.pollFailureCount());
    assertValue(3000, s.orion.chargerTemperature_centiC());

    s.reply = true;
    s.getFlags = 0x01;
    s.runToNextFrame();
    s.step();
    const VeReading r = s.orion.chargerTemperature_centiC();
    TEST_ASSERT_EQUAL_INT(VE_STATE_UNAVAILABLE, r.state);
    TEST_ASSERT_EQUAL_INT32(0, r.value);
    TEST_ASSERT_LESS_THAN_UINT32(50, r.ageMs);
    TEST_ASSERT_EQUAL_UINT32(2, s.orion.pollFailureCount());
}

void test_failure_does_not_stop_the_cycle() {
    Sim s;
    s.reply = false;
    s.orion.setPolling(Orion::POLL_STATUS, 5000);
    s.run(4000);
    TEST_ASSERT_EQUAL_INT(3, (int)s.tx.size());
    TEST_ASSERT_EQUAL_UINT32(3, s.orion.pollFailureCount());
}

void test_polled_needs_exactly_one_item() {
    Sim s;
    assertNever(s.orion.networkMode());
    s.orion.setPolling(Orion::POLL_ALL, 1000);
    s.run(6000);
    assertNever(s.orion.polled(Orion::POLL_STATUS));
    assertNever(s.orion.polled(Orion::POLL_NONE));
    assertNever(s.orion.polled((Orion::PollItem)0x4000));
    assertNever(s.orion.polled((Orion::PollItem)0x4001));
}

// --- Priority -----------------------------------------------------------

void test_limit_goes_before_polling() {
    Sim s;
    s.orion.setPolling(Orion::POLL_ALL, 1000);
    s.activate(20000);
    s.forget();
    const unsigned long t0 = g_mockMillis;
    while (g_mockMillis - t0 < 120000) {
        s.step();
        TEST_ASSERT_EQUAL_INT(Orion::LIMIT_ACTIVE, s.orion.limitState());
    }
    unsigned long last = t0;
    int pairs = 0;
    for (size_t i = 0; i < s.tx.size(); ++i) {
        if (s.tx[i].isGet()) continue;
        TEST_ASSERT_EQUAL_HEX16(kRegNetwork, s.tx[i].f.reg);
        TEST_ASSERT_LESS_OR_EQUAL_UINT32(30000, s.tx[i].ms - last);
        last = s.tx[i].ms;
        ++i;  // no poll request between the two writes
        TEST_ASSERT_LESS_THAN_UINT(s.tx.size(), i);
        TEST_ASSERT_FALSE(s.tx[i].isGet());
        TEST_ASSERT_EQUAL_HEX16(kRegLimit, s.tx[i].f.reg);
        ++pairs;
    }
    TEST_ASSERT_GREATER_OR_EQUAL_INT(7, pairs);
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(30000, g_mockMillis - last);
    TEST_ASSERT_GREATER_THAN_INT(300, s.gets());
}

static void checkCommandBeforeNextGet(int stepsAfterGet) {
    Sim s;
    s.control = true;
    s.orion.setPolling(Orion::POLL_ALL, 1000);
    s.run(1000);
    s.runToNextFrame();
    for (int i = 0; i < stepsAfterGet; ++i) s.step();
    s.forget();
    TEST_ASSERT_TRUE(s.orion.requestChargerEnabled(false));
    s.runToNextFrame();
    TEST_ASSERT_FALSE(s.tx[0].isGet());
    TEST_ASSERT_EQUAL_HEX16(kRegMode, s.tx[0].f.reg);
    s.run(1000);
    TEST_ASSERT_EQUAL_INT(Orion::CMD_OK, s.orion.chargerCommandStatus());
    TEST_ASSERT_GREATER_THAN_INT(0, s.gets());
}

void test_command_goes_before_polling() {
    checkCommandBeforeNextGet(0);  // a Get is in flight
    checkCommandBeforeNextGet(1);  // in the gap between two Gets
}

void test_no_polling_during_release() {
    Sim s;
    s.orion.setPolling(Orion::POLL_ALL, 1000);
    s.activate(20000);
    s.runToNextFrame();
    s.reply = false;
    s.orion.clearTemporaryCurrentLimit();
    s.forget();
    const unsigned long t0 = g_mockMillis;
    while (s.orion.limitState() == Orion::LIMIT_RELEASING) {
        TEST_ASSERT_EQUAL_INT(0, s.gets());
        s.step();
    }
    TEST_ASSERT_UINT32_WITHIN(200, 60000, g_mockMillis - t0);
    TEST_ASSERT_GREATER_THAN_INT(10, (int)s.tx.size());  // release writes
    TEST_ASSERT_EQUAL_INT(Orion::LIMIT_INACTIVE, s.orion.limitState());
    s.run(1000);
    TEST_ASSERT_GREATER_THAN_INT(0, s.gets());
}

// --- Async --------------------------------------------------------------

void test_async() {
    Sim s;
    s.serial.injectRx(syntheticReply(VeDirectHex::RSP_ASYNC, 0xEDEC, 0, 29815, 2));
    s.step();
    for (int i = 0; i < kRegCount; ++i) assertNever(s.at(i));

    s.serial.injectRx(syntheticReply(VeDirectHex::RSP_ASYNC, 0x0201, 0, 5, 1));
    s.step();
    for (int i = 0; i < kRegCount; ++i) {
        if (i != 3) assertNever(s.at(i));
    }
    assertValue(5, s.orion.polled(Orion::POLL_DEVICE_STATE));
    TEST_ASSERT_LESS_THAN_UINT32(50, s.orion.polled(Orion::POLL_DEVICE_STATE).ageMs);
    TEST_ASSERT_EQUAL_INT(0, (int)s.tx.size());
}

// --- Text during polling ------------------------------------------------

void test_text_during_polling() {
    Sim s;
    s.textDuringRun = true;
    s.orion.setPolling(Orion::POLL_ALL, 1000);
    s.run(60000);
    TEST_ASSERT_GREATER_THAN_INT(100, s.gets());
    TEST_ASSERT_EQUAL_UINT32(0, s.orion.invalidBlockCount());
    TEST_ASSERT_GREATER_THAN_UINT32(400, s.orion.validBlockCount());
    TEST_ASSERT_EQUAL_UINT32(0, s.orion.pollFailureCount());
    for (int i = 0; i < kRegCount; ++i) TEST_ASSERT_TRUE(s.at(i).valid());
}

// --- Audit: runs last, over every frame of every scenario above ---------

void test_audit_of_all_transmitted_frames() {
    int sets = 0;
    for (const VeDirectHexProtocol::Frame& f : g_audit) {
        if (f.respType == VeDirectHex::CMD_GET) {
            widthOf(f.reg);  // fails for a register outside the table
            continue;
        }
        ++sets;
        TEST_ASSERT_EQUAL_HEX8(VeDirectHex::CMD_SET, f.respType);
        TEST_ASSERT_TRUE(f.reg == kRegMode || f.reg == kRegNetwork || f.reg == kRegLimit);
    }
    TEST_ASSERT_GREATER_THAN_INT(20, sets);
    TEST_ASSERT_GREATER_THAN_UINT(500, g_audit.size());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_off_by_default);
    RUN_TEST(test_gate);
    RUN_TEST(test_cycle);
    RUN_TEST(test_cycle_longer_than_interval);
    RUN_TEST(test_settings);
    RUN_TEST(test_conversion);
    RUN_TEST(test_flags_timeout_and_error);
    RUN_TEST(test_failure_does_not_stop_the_cycle);
    RUN_TEST(test_polled_needs_exactly_one_item);
    RUN_TEST(test_limit_goes_before_polling);
    RUN_TEST(test_command_goes_before_polling);
    RUN_TEST(test_no_polling_during_release);
    RUN_TEST(test_async);
    RUN_TEST(test_text_during_polling);
    RUN_TEST(test_audit_of_all_transmitted_frames);
    return UNITY_END();
}
