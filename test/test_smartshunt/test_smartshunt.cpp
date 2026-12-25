// Host unit tests for VeDirectSmartShunt: unit-named accessors, validity and
// age, and the guarantee that nothing is ever transmitted.
// Run with:  pio test -e native -f test_smartshunt
//
// Every frame here is synthetic; none was captured from hardware.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include <unity.h>
#include <limits.h>
#include <string>
#include <utility>
#include <vector>

#include "VeDirectSmartShunt.h"

// --- Compile-time check: no transmitting members ------------------------

// Declares has_<name><T>: true when T has any member called <name>, including
// overloaded and private ones (the lookup in Derived becomes ambiguous).
#define DECLARE_HAS_MEMBER(name)                                              \
    template <typename T> struct has_##name {                                 \
        struct Fallback { int name; };                                        \
        struct Derived : T, Fallback {};                                      \
        template <typename U> static char test(decltype(&U::name)*);           \
        template <typename U> static long test(...);                          \
        static const bool value = sizeof(test<Derived>(0)) == sizeof(long);   \
    }

DECLARE_HAS_MEMBER(hexSet);
DECLARE_HAS_MEMBER(hexGet);
DECLARE_HAS_MEMBER(hexRequestSet);
DECLARE_HAS_MEMBER(setCharger);

// The detector finds these members where they do exist.
static_assert(has_hexSet<VeDirectArduino>::value, "detector");
static_assert(has_hexGet<VeDirectArduino>::value, "detector");
static_assert(has_hexRequestSet<VeDirectArduino>::value, "detector");
static_assert(has_setCharger<VeDirectArduino>::value, "detector");

static_assert(!has_hexSet<VeDirectSmartShunt>::value, "must not transmit");
static_assert(!has_hexGet<VeDirectSmartShunt>::value, "must not transmit");
static_assert(!has_hexRequestSet<VeDirectSmartShunt>::value, "must not transmit");
static_assert(!has_setCharger<VeDirectSmartShunt>::value, "must not transmit");

// --- Helpers ------------------------------------------------------------

typedef std::vector<std::pair<std::string, std::string>> Fields;

// SYNTHETIC frame: not captured from hardware
static std::string syntheticTextBlock(const Fields& fields) {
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
        {{"PID", "0xA389"}, {"V", "13312"}, {"I", "-5210"}, {"P", "-69"},
         {"CE", "-12500"}, {"SOC", "975"}, {"TTG", "1420"}, {"Alarm", "OFF"},
         {"AR", "0"}, {"FW", "0413"}, {"MON", "0"}});
}

// SYNTHETIC frame: not captured from hardware
static std::string syntheticBlockB() {
    return syntheticTextBlock(
        {{"H1", "-98000"}, {"H2", "-12500"}, {"H4", "12"}, {"H7", "11020"},
         {"H8", "14450"}, {"H9", "86400"}, {"H17", "1650"}, {"H18", "1720"}});
}

static void feed(VeDirectSmartShunt& shunt, HardwareSerial& serial,
                 const std::string& bytes) {
    serial.injectRx(bytes);
    shunt.loop();
}

static void assertReading(int32_t expected, const VeReading& r) {
    TEST_ASSERT_TRUE(r.valid());
    TEST_ASSERT_EQUAL_INT32(expected, r.value);
}

static void assertNothingSent(const HardwareSerial& serial) {
    TEST_ASSERT_TRUE(serial.txBuffer().empty());
}

void setUp(void) { mockResetMillis(); }
void tearDown(void) {}

// --- Tests --------------------------------------------------------------

void test_accessors_return_named_units(void) {
    HardwareSerial serial;
    VeDirectSmartShunt s;
    s.attach(serial);
    feed(s, serial, syntheticBlockA());
    feed(s, serial, syntheticBlockB());

    assertReading(0xA389, s.productId());
    TEST_ASSERT_TRUE(s.isSmartShunt());
    assertReading(413, s.firmware());
    assertReading(13312, s.voltage_mV());
    assertReading(-5210, s.current_mA());
    assertReading(-69, s.power_W());
    assertReading(-12500, s.consumed_mAh());
    assertReading(975, s.soc_permille());
    assertReading(1420, s.timeToGo_min());
    TEST_ASSERT_FALSE(s.timeToGoInfinite());
    assertReading(0, s.alarm());
    assertReading(0, s.alarmReason());
    assertReading(0, s.monitorMode());
    assertReading(-98000, s.deepestDischarge_mAh());
    assertReading(-12500, s.lastDischarge_mAh());
    assertReading(12, s.chargeCycles());
    assertReading(11020, s.minVoltage_mV());
    assertReading(14450, s.maxVoltage_mV());
    assertReading(86400, s.secondsSinceFullCharge());
    assertReading(16500, s.dischargedEnergy_Wh());
    assertReading(17200, s.chargedEnergy_Wh());
    assertReading(1650, s.field(VE_FIELD_H17));
    TEST_ASSERT_EQUAL_INT32(13312, s.fields().raw(VE_FIELD_V));
    TEST_ASSERT_EQUAL_UINT32(2, s.validBlockCount());
    TEST_ASSERT_EQUAL_UINT32(0, s.invalidBlockCount());
    assertNothingSent(serial);
}

void test_remaining_accessors_map_to_their_labels(void) {
    HardwareSerial serial;
    VeDirectSmartShunt s;
    s.attach(serial);
    // SYNTHETIC frame: not captured from hardware
    feed(s, serial, syntheticTextBlock(
        {{"T", "21"}, {"VS", "12800"}, {"VM", "6650"}, {"DM", "-3"},
         {"H3", "-40000"}, {"H5", "2"}, {"H6", "-250000"}, {"H10", "7"},
         {"H11", "1"}, {"H12", "3"}, {"H15", "11900"}, {"H16", "14100"}}));

    assertReading(21, s.temperature_C());
    assertReading(12800, s.auxVoltage_mV());
    assertReading(6650, s.midVoltage_mV());
    assertReading(-3, s.midDeviation_permille());
    assertReading(-40000, s.averageDischarge_mAh());
    assertReading(2, s.fullDischarges());
    assertReading(-250000, s.cumulativeDrawn_mAh());
    assertReading(7, s.autoSyncs());
    assertReading(1, s.lowVoltageAlarms());
    assertReading(3, s.highVoltageAlarms());
    assertReading(11900, s.minAuxVoltage_mV());
    assertReading(14100, s.maxAuxVoltage_mV());
    assertNothingSent(serial);
}

void test_unsynchronised_values_are_unavailable(void) {
    HardwareSerial serial;
    VeDirectSmartShunt s;
    s.attach(serial);
    // SYNTHETIC frame: not captured from hardware
    feed(s, serial, syntheticTextBlock(
        {{"V", "13312"}, {"SOC", "---"}, {"CE", "---"}, {"TTG", "---"}}));

    const VeReading soc = s.soc_permille();
    TEST_ASSERT_FALSE(soc.valid());
    TEST_ASSERT_EQUAL_INT32(0, soc.value);
    TEST_ASSERT_EQUAL(VE_STATE_UNAVAILABLE, soc.state);
    TEST_ASSERT_EQUAL(VE_STATE_UNAVAILABLE, s.consumed_mAh().state);
    TEST_ASSERT_EQUAL(VE_STATE_UNAVAILABLE, s.timeToGo_min().state);
    TEST_ASSERT_FALSE(s.timeToGoInfinite());
    assertReading(13312, s.voltage_mV());
    assertNothingSent(serial);
}

void test_time_to_go_infinite(void) {
    HardwareSerial serial;
    VeDirectSmartShunt s;
    s.attach(serial);
    // SYNTHETIC frame: not captured from hardware
    feed(s, serial, syntheticTextBlock({{"TTG", "-1"}}));

    assertReading(VeDirectSmartShunt::kTimeToGoInfinite, s.timeToGo_min());
    TEST_ASSERT_TRUE(s.timeToGoInfinite());
    assertNothingSent(serial);
}

void test_field_never_sent(void) {
    HardwareSerial serial;
    VeDirectSmartShunt s;
    s.attach(serial);
    feed(s, serial, syntheticBlockA());

    const VeReading t = s.temperature_C();
    TEST_ASSERT_EQUAL(VE_STATE_NEVER, t.state);
    TEST_ASSERT_EQUAL_UINT32(VeDirectFields::kAgeNever, t.ageMs);
    assertNothingSent(serial);
}

void test_bad_checksum_changes_nothing(void) {
    HardwareSerial serial;
    VeDirectSmartShunt s;
    s.attach(serial);
    feed(s, serial, syntheticBlockA());
    feed(s, serial, syntheticBlockB());

    // SYNTHETIC frame: not captured from hardware (checksum deliberately wrong)
    std::string bad = syntheticTextBlock(
        {{"H1", "-1"}, {"H4", "99"}, {"H17", "9999"}});
    bad[bad.size() - 1] = (char)(bad[bad.size() - 1] + 1);
    feed(s, serial, bad);

    TEST_ASSERT_EQUAL_UINT32(1, s.invalidBlockCount());
    assertReading(13312, s.voltage_mV());
    assertReading(975, s.soc_permille());
    assertReading(-98000, s.deepestDischarge_mAh());
    assertReading(12, s.chargeCycles());
    assertReading(16500, s.dischargedEnergy_Wh());
    assertNothingSent(serial);
}

void test_freshness_and_block_age(void) {
    HardwareSerial serial;
    VeDirectSmartShunt s;
    TEST_ASSERT_TRUE(s.msSinceLastBlock() == ULONG_MAX);

    serial.injectRx(syntheticBlockA());
    TEST_ASSERT_TRUE(s.begin(serial));
    TEST_ASSERT_EQUAL_UINT32(19200, serial.lastBaud());
    TEST_ASSERT_TRUE(s.voltage_mV().fresh(5000));

    mockAdvanceMillis(6000);
    TEST_ASSERT_FALSE(s.loop());
    TEST_ASSERT_FALSE(s.voltage_mV().fresh(5000));
    TEST_ASSERT_TRUE(s.voltage_mV().valid());
    TEST_ASSERT_TRUE(s.msSinceLastBlock() >= 6000);
    assertNothingSent(serial);
}

void test_is_smartshunt_requires_a_smartshunt_pid(void) {
    HardwareSerial serial;
    VeDirectSmartShunt s;
    s.attach(serial);
    TEST_ASSERT_FALSE(s.isSmartShunt());

    // SYNTHETIC frame: not captured from hardware
    feed(s, serial, syntheticTextBlock({{"PID", "0xA3F0"}}));
    assertReading(0xA3F0, s.productId());
    TEST_ASSERT_FALSE(s.isSmartShunt());
    assertNothingSent(serial);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_accessors_return_named_units);
    RUN_TEST(test_remaining_accessors_map_to_their_labels);
    RUN_TEST(test_unsynchronised_values_are_unavailable);
    RUN_TEST(test_time_to_go_infinite);
    RUN_TEST(test_field_never_sent);
    RUN_TEST(test_bad_checksum_changes_nothing);
    RUN_TEST(test_freshness_and_block_age);
    RUN_TEST(test_is_smartshunt_requires_a_smartshunt_pid);
    return UNITY_END();
}
