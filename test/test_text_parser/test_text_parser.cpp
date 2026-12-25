// Host unit tests for VeDirectTextParser (spec §8.1). Run with:
//   pio test -e native
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include <unity.h>
#include <string>
#include <vector>
#include <utility>

#include "VeDirectTextParser.h"

// --- Frame construction helper -----------------------------------------
//
// Builds a VE.Direct Text frame from label/value pairs, appending the correct
// trailing checksum byte so the whole frame sums to zero (mod 256) — matching
// what the parser accumulates (leading "\r\n" of each record included).
static std::string makeFrame(const std::vector<std::pair<std::string,std::string>>& fields) {
    std::string f;
    for (const auto& kv : fields) {
        f += "\r\n";
        f += kv.first;
        f += "\t";
        f += kv.second;
    }
    f += "\r\nChecksum\t";
    uint8_t sum = 0;
    for (char c : f) sum += (uint8_t)c;
    uint8_t cksum = (uint8_t)((256 - sum) & 0xFF);
    f += (char)cksum;
    return f;
}

// Feed an entire byte string into the parser. Returns the number of completed
// frames (parse() returning true).
static int feedAll(VeDirectTextParser& p, const std::string& s) {
    int frames = 0;
    for (char c : s) {
        if (p.parse((uint8_t)c)) frames++;
    }
    return frames;
}

// A representative full MPPT 75/15 frame.
static std::vector<std::pair<std::string,std::string>> sampleFields() {
    return {
        {"PID",  "0xA053"},
        {"V",    "26201"},
        {"I",    "1400"},
        {"VPV",  "38000"},
        {"PPV",  "35"},
        {"IL",   "500"},
        {"LOAD", "ON"},
        {"CS",   "3"},
        {"MPPT", "2"},
        {"ERR",  "0"},
        {"H20",  "12"},
        {"H22",  "34"},
        {"HSDS", "77"},
    };
}

void setUp() {}
void tearDown() {}

void test_valid_frame() {
    VeDirectTextParser p;
    int frames = feedAll(p, makeFrame(sampleFields()));
    TEST_ASSERT_EQUAL_INT(1, frames);
    TEST_ASSERT_TRUE(p.lastFrameValid());

    const VeDirectData& d = p.data();
    TEST_ASSERT_EQUAL_INT32(26201, d.battV_mV);
    TEST_ASSERT_EQUAL_INT32(1400,  d.battI_mA);
    TEST_ASSERT_EQUAL_INT32(38000, d.panelV_mV);
    TEST_ASSERT_EQUAL_INT32(35,    d.panelW);
    TEST_ASSERT_EQUAL_INT32(500,   d.loadI_mA);
    TEST_ASSERT_TRUE(d.loadOn);
    TEST_ASSERT_EQUAL_INT(3, d.chargeState);
    TEST_ASSERT_EQUAL_INT(2, d.mpptMode);
    TEST_ASSERT_EQUAL_INT(0, d.errorCode);
    TEST_ASSERT_EQUAL_INT32(120, d.yieldTodayWh);      // 12 * 10 Wh
    TEST_ASSERT_EQUAL_INT32(340, d.yieldYesterdayWh);  // 34 * 10 Wh
    TEST_ASSERT_EQUAL_INT(77, d.daySequence);
    TEST_ASSERT_TRUE(d.frameValid);
}

void test_load_off_parsed() {
    VeDirectTextParser p;
    auto fields = sampleFields();
    for (auto& kv : fields) if (kv.first == "LOAD") kv.second = "OFF";
    feedAll(p, makeFrame(fields));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_FALSE(p.data().loadOn);
}

void test_checksum_fail_retains_previous() {
    VeDirectTextParser p;
    // First a good frame.
    feedAll(p, makeFrame(sampleFields()));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    int32_t goodV = p.data().battV_mV;

    // Now a frame with a corrupted checksum byte (last byte +1).
    auto fields = sampleFields();
    for (auto& kv : fields) if (kv.first == "V") kv.second = "12345";
    std::string bad = makeFrame(fields);
    bad[bad.size() - 1] = (char)(bad[bad.size() - 1] + 1);  // corrupt checksum

    int frames = feedAll(p, bad);
    TEST_ASSERT_EQUAL_INT(1, frames);            // frame completed...
    TEST_ASSERT_FALSE(p.lastFrameValid());       // ...but invalid
    TEST_ASSERT_EQUAL_INT32(goodV, p.data().battV_mV);  // previous data retained
}

void test_partial_then_complete() {
    VeDirectTextParser p;
    // A receiver that joins the stream mid-frame sees an incomplete fragment
    // (no Checksum record). That fragment's bytes contaminate the running
    // checksum of the *next* frame boundary, so exactly one following frame is
    // rejected — after which the parser recovers cleanly. Critically, the
    // fragment's field values must never be committed as valid data.
    std::string partial = "\r\nV\t99999\r\nI\t100";  // never terminated
    feedAll(p, partial);
    TEST_ASSERT_FALSE(p.lastFrameValid());
    TEST_ASSERT_INT32_WITHIN(0, 0, p.data().battV_mV);  // still default 0, not 99999

    auto fields = sampleFields();
    for (auto& kv : fields) if (kv.first == "V") kv.second = "13000";
    // Two complete frames: the first may be rejected due to fragment
    // contamination; the second is always clean.
    feedAll(p, makeFrame(fields));
    feedAll(p, makeFrame(fields));

    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(13000, p.data().battV_mV);  // clean parse; never 99999
}

void test_buffer_overflow_resets() {
    VeDirectTextParser p;
    // A value far exceeding the 32-char value buffer must discard the frame.
    auto fields = sampleFields();
    std::string huge(80, '7');
    for (auto& kv : fields) if (kv.first == "V") kv.second = huge;
    feedAll(p, makeFrame(fields));
    TEST_ASSERT_FALSE(p.lastFrameValid());

    // Parser must recover and parse the next good frame.
    auto ok = sampleFields();
    for (auto& kv : ok) if (kv.first == "V") kv.second = "14000";
    feedAll(p, makeFrame(ok));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(14000, p.data().battV_mV);
}

void test_multi_frame_sequence() {
    VeDirectTextParser p;
    std::string stream;
    for (int i = 0; i < 5; ++i) {
        auto fields = sampleFields();
        for (auto& kv : fields) if (kv.first == "V") kv.second = std::to_string(12000 + i);
        stream += makeFrame(fields);
    }
    int frames = feedAll(p, stream);
    TEST_ASSERT_EQUAL_INT(5, frames);
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(12004, p.data().battV_mV);  // last frame's value
}

void test_all_cs_values() {
    const int codes[] = {0, 2, 3, 4, 5, 6, 7, 245, 247, 252};
    for (int code : codes) {
        VeDirectTextParser p;
        auto fields = sampleFields();
        for (auto& kv : fields) if (kv.first == "CS") kv.second = std::to_string(code);
        feedAll(p, makeFrame(fields));
        TEST_ASSERT_TRUE(p.lastFrameValid());
        TEST_ASSERT_EQUAL_INT(code, p.data().chargeState);
    }
}

void test_yield_conversion() {
    VeDirectTextParser p;
    auto fields = sampleFields();
    for (auto& kv : fields) {
        if (kv.first == "H20") kv.second = "250";   // 2.50 kWh
        if (kv.first == "H22") kv.second = "0";
    }
    feedAll(p, makeFrame(fields));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(2500, p.data().yieldTodayWh);  // 250 * 10 Wh
    TEST_ASSERT_EQUAL_INT32(0, p.data().yieldYesterdayWh);
}

void test_negative_current() {
    VeDirectTextParser p;
    auto fields = sampleFields();
    for (auto& kv : fields) if (kv.first == "I") kv.second = "-2500";  // discharging
    feedAll(p, makeFrame(fields));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(-2500, p.data().battI_mA);
}

// Spec §6.4: a HEX frame inside a Text frame does not end it. These tests run
// with no HEX sink registered, so the parser skips the HEX bytes itself.
static const char kHexLine[] = ":A0102000543\n";

void test_hex_between_records_resumes_frame() {
    VeDirectTextParser p;
    std::string frame = makeFrame(sampleFields());
    // Insert the HEX frame just before the "\r\nCS\t3" record.
    frame.insert(frame.find("\r\nCS\t"), kHexLine);
    int frames = feedAll(p, frame);
    TEST_ASSERT_EQUAL_INT(1, frames);
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(26201, p.data().battV_mV);  // before the HEX frame
    TEST_ASSERT_EQUAL_INT(3, p.data().chargeState);     // after it
    TEST_ASSERT_EQUAL_INT(77, p.data().daySequence);
}

void test_hex_mid_value_resumes_frame() {
    VeDirectTextParser p;
    std::string frame = makeFrame(sampleFields());
    // Split the value "38000" of VPV in two.
    frame.insert(frame.find("VPV\t38") + 6, kHexLine);
    feedAll(p, frame);
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(38000, p.data().panelV_mV);
}

void test_hex_interrupt_keeps_checksum_guard() {
    VeDirectTextParser p;
    feedAll(p, makeFrame(sampleFields()));
    TEST_ASSERT_TRUE(p.lastFrameValid());

    // Corrupt a Text byte after the HEX frame: the resumed frame must fail.
    auto fields = sampleFields();
    for (auto& kv : fields) if (kv.first == "V") kv.second = "12345";
    std::string frame = makeFrame(fields);
    frame.insert(frame.find("\r\nCS\t"), kHexLine);
    frame[frame.find("PPV\t35") + 4] = '9';
    feedAll(p, frame);
    TEST_ASSERT_FALSE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(26201, p.data().battV_mV);  // previous frame kept
}

// Issue #6: a numeric field with no digits, or with trailing characters,
// must not decode as 0 or as its leading digits. The frame is rejected and the
// previous good frame is kept, even though the checksum passes.
static void checkMalformedRejected(const char* label, const char* value) {
    VeDirectTextParser p;
    feedAll(p, makeFrame(sampleFields()));
    TEST_ASSERT_TRUE(p.lastFrameValid());

    auto fields = sampleFields();
    for (auto& kv : fields) {
        if (kv.first == "V") kv.second = "12345";
        if (kv.first == label) kv.second = value;
    }
    int frames = feedAll(p, makeFrame(fields));
    TEST_ASSERT_EQUAL_INT(1, frames);
    TEST_ASSERT_FALSE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(26201, p.data().battV_mV);  // previous frame kept

    // The next good frame parses normally.
    feedAll(p, makeFrame(sampleFields()));
    TEST_ASSERT_TRUE(p.lastFrameValid());
}

void test_empty_value_rejected()    { checkMalformedRejected("I", ""); }
void test_trailing_chars_rejected() { checkMalformedRejected("PPV", "12x4"); }
void test_non_digit_rejected()      { checkMalformedRejected("ERR", "--"); }

// strtol saturates or truncates these; neither result is a reading.
void test_out_of_range_rejected() {
    checkMalformedRejected("I", "2147483648");
    checkMalformedRejected("I", "-2147483649");
    checkMalformedRejected("I", "99999999999");
    checkMalformedRejected("I", "-99999999999999999999");
}

// H20 and H22 fit int32_t as sent, but not after the x10 conversion to Wh.
void test_yield_overflow_rejected() {
    checkMalformedRejected("H20", "214748365");
    checkMalformedRejected("H22", "214748365");
}

void test_int32_limits_accepted() {
    const char*   values[]   = {"2147483647", "-2147483648"};
    const int32_t expected[] = {INT32_MAX, INT32_MIN};
    for (int i = 0; i < 2; ++i) {
        VeDirectTextParser p;
        auto fields = sampleFields();
        for (auto& kv : fields) if (kv.first == "I") kv.second = values[i];
        feedAll(p, makeFrame(fields));
        TEST_ASSERT_TRUE(p.lastFrameValid());
        TEST_ASSERT_EQUAL_INT32(expected[i], p.data().battI_mA);
    }
}

// strtol accepts leading whitespace and '+'; the parser must not.
void test_leading_chars_rejected() {
    checkMalformedRejected("I", " 12");
    checkMalformedRejected("I", "\t12");
    checkMalformedRejected("I", "+12");
    checkMalformedRejected("I", "- 12");
}

// A Text frame resumes after a HEX frame, and so must its bad-value mark.
void test_bad_value_survives_hex_frame() {
    VeDirectTextParser p;
    auto fields = sampleFields();
    for (auto& kv : fields) if (kv.first == "V") kv.second = "12x4";
    std::string frame = makeFrame(fields);
    frame.insert(frame.find("\r\nCS\t"), kHexLine);
    TEST_ASSERT_EQUAL_INT(1, feedAll(p, frame));
    TEST_ASSERT_FALSE(p.lastFrameValid());
}

// --- Multi-block merge and per-field state -------------------------------

typedef std::vector<std::pair<std::string,std::string>> FieldList;

// SYNTHETIC frame: not captured from hardware
static FieldList syntheticShuntBlockA() {
    return {
        {"PID", "0xA389"}, {"V", "13312"}, {"I", "-5210"}, {"P", "-69"},
        {"CE", "-12500"}, {"SOC", "975"}, {"TTG", "1420"}, {"Alarm", "OFF"},
        {"AR", "0"}, {"BMV", "SmartShunt 500A/50mV"}, {"FW", "0413"}, {"MON", "0"},
    };
}

// SYNTHETIC frame: not captured from hardware
static FieldList syntheticShuntBlockB() {
    return {
        {"H1", "-98000"}, {"H2", "-12500"}, {"H3", "-45000"}, {"H4", "12"},
        {"H5", "0"}, {"H6", "-1250000"}, {"H7", "11020"}, {"H8", "14450"},
        {"H9", "86400"}, {"H10", "3"}, {"H11", "0"}, {"H12", "0"},
        {"H15", "0"}, {"H16", "0"}, {"H17", "1650"}, {"H18", "1720"},
    };
}

// SYNTHETIC frame: not captured from hardware
static FieldList syntheticOrionBlock() {
    return {
        {"PID", "0xA3F0"}, {"FWE", "0112FF"}, {"SER#", "SYNTHETIC00"},
        {"V", "13420"}, {"I", "32000"}, {"P", "429"}, {"DC_IN_V", "1412"},
        {"DC_IN_I", "325"}, {"DC_IN_P", "459"}, {"CS", "3"},
        {"OR", "0x00000000"}, {"ERR", "0"},
    };
}

// Replace the value of a label, or append the record if it is not present.
static FieldList with(FieldList fields, const std::string& label, const std::string& value) {
    for (auto& kv : fields) {
        if (kv.first == label) { kv.second = value; return fields; }
    }
    fields.push_back({label, value});
    return fields;
}

static int feedAt(VeDirectTextParser& p, const std::string& s, uint32_t nowMs) {
    int frames = 0;
    for (char c : s) {
        if (p.parse((uint8_t)c, nowMs)) frames++;
    }
    return frames;
}

static void checkField(const VeDirectTextParser& p, VeDirectFieldId id, int32_t raw) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(VE_STATE_VALID, p.fields().state(id), VeDirectFields::label(id));
    TEST_ASSERT_EQUAL_INT32_MESSAGE(raw, p.fields().raw(id), VeDirectFields::label(id));
}

// Every value, state and stamp must match.
static void checkStoreEqual(const VeDirectFields& a, const VeDirectFields& b) {
    for (int i = 0; i < VE_FIELD_COUNT; ++i) {
        const VeDirectFieldId id = (VeDirectFieldId)i;
        TEST_ASSERT_EQUAL_INT_MESSAGE(a.state(id), b.state(id), VeDirectFields::label(id));
        TEST_ASSERT_EQUAL_INT32_MESSAGE(a.raw(id), b.raw(id), VeDirectFields::label(id));
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(a.ageMs(id, 100000), b.ageMs(id, 100000),
                                         VeDirectFields::label(id));
    }
}

void test_two_blocks_merge() {
    VeDirectTextParser p;
    feedAt(p, makeFrame(syntheticShuntBlockA()), 1000);
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, p.fields().state(VE_FIELD_H1));
    feedAt(p, makeFrame(syntheticShuntBlockB()), 1500);
    TEST_ASSERT_TRUE(p.lastFrameValid());

    checkField(p, VE_FIELD_PID, 0xA389);
    checkField(p, VE_FIELD_V, 13312);
    checkField(p, VE_FIELD_SOC, 975);
    checkField(p, VE_FIELD_TTG, 1420);
    checkField(p, VE_FIELD_ALARM, 0);
    checkField(p, VE_FIELD_FW, 413);
    checkField(p, VE_FIELD_H1, -98000);
    checkField(p, VE_FIELD_H6, -1250000);
    checkField(p, VE_FIELD_H18, 1720);
    TEST_ASSERT_EQUAL_INT32(13312, p.data().battV_mV);  // legacy struct merges too
    TEST_ASSERT_EQUAL_INT32(-5210, p.data().battI_mA);
}

void test_block_stamps_are_independent() {
    VeDirectTextParser p;
    feedAt(p, makeFrame(syntheticShuntBlockA()), 1000);
    feedAt(p, makeFrame(syntheticShuntBlockB()), 1500);
    TEST_ASSERT_EQUAL_UINT32(1000, p.fields().ageMs(VE_FIELD_V, 2000));
    TEST_ASSERT_EQUAL_UINT32(500,  p.fields().ageMs(VE_FIELD_H1, 2000));

    feedAt(p, makeFrame(with(syntheticShuntBlockA(), "V", "13000")), 2000);
    checkField(p, VE_FIELD_V, 13000);
    TEST_ASSERT_EQUAL_UINT32(0, p.fields().ageMs(VE_FIELD_V, 2000));
    checkField(p, VE_FIELD_H1, -98000);
    checkField(p, VE_FIELD_H17, 1650);
    TEST_ASSERT_EQUAL_UINT32(500, p.fields().ageMs(VE_FIELD_H1, 2000));
}

void test_dashes_mark_field_unavailable() {
    const VeDirectFieldId ids[] = {VE_FIELD_SOC, VE_FIELD_CE, VE_FIELD_TTG, VE_FIELD_T};
    VeDirectTextParser p;
    const FieldList good = with(syntheticShuntBlockA(), "T", "21");
    feedAt(p, makeFrame(good), 1000);

    FieldList dashes = with(with(good, "V", "12900"), "I", "150");
    for (VeDirectFieldId id : ids) dashes = with(dashes, VeDirectFields::label(id), "---");
    feedAt(p, makeFrame(dashes), 2000);
    TEST_ASSERT_TRUE(p.lastFrameValid());
    for (VeDirectFieldId id : ids) {
        TEST_ASSERT_EQUAL_INT(VE_STATE_UNAVAILABLE, p.fields().state(id));
        TEST_ASSERT_EQUAL_INT32(0, p.fields().raw(id));
        TEST_ASSERT_EQUAL_UINT32(0, p.fields().ageMs(id, 2000));
    }
    checkField(p, VE_FIELD_V, 12900);
    checkField(p, VE_FIELD_I, 150);

    feedAt(p, makeFrame(good), 3000);
    checkField(p, VE_FIELD_SOC, 975);
    checkField(p, VE_FIELD_CE, -12500);
    checkField(p, VE_FIELD_TTG, 1420);
    checkField(p, VE_FIELD_T, 21);
}

void test_dashes_keep_legacy_value() {
    VeDirectTextParser p;
    feedAll(p, makeFrame(sampleFields()));
    feedAll(p, makeFrame(with(sampleFields(), "V", "---")));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT(VE_STATE_UNAVAILABLE, p.fields().state(VE_FIELD_V));
    TEST_ASSERT_EQUAL_INT32(26201, p.data().battV_mV);
}

// The checksum passes, but one decimal value rejects the whole block.
static void checkBlockRejected(const FieldList& base, const char* label, const char* value) {
    VeDirectTextParser p;
    feedAt(p, makeFrame(base), 1000);
    TEST_ASSERT_TRUE(p.lastFrameValid());
    const VeDirectFields before = p.fields();
    const int32_t legacyV = p.data().battV_mV;

    feedAt(p, makeFrame(with(with(base, "V", "1"), label, value)), 2000);
    TEST_ASSERT_FALSE(p.lastFrameValid());
    checkStoreEqual(before, p.fields());
    TEST_ASSERT_EQUAL_INT32(legacyV, p.data().battV_mV);
}

void test_malformed_dec_rejects_block() {
    checkBlockRejected(syntheticShuntBlockA(), "SOC", "--");
    checkBlockRejected(syntheticShuntBlockA(), "SOC", "97x");
}

void test_scale_guard_rejects_block() {
    checkBlockRejected(syntheticShuntBlockB(), "H17", "214748365");
    checkBlockRejected(syntheticShuntBlockB(), "H17", "-214748365");
    checkBlockRejected(syntheticOrionBlock(), "DC_IN_I", "21474837");

    VeDirectTextParser p;  // the largest values that still scale are accepted
    feedAll(p, makeFrame(with(syntheticShuntBlockB(), "H17", "214748364")));
    checkField(p, VE_FIELD_H17, 214748364);
    feedAll(p, makeFrame(with(syntheticOrionBlock(), "DC_IN_I", "21474836")));
    checkField(p, VE_FIELD_DC_IN_I, 21474836);
}

void test_unreadable_pid_keeps_block() {
    VeDirectTextParser p;
    feedAll(p, makeFrame(with(syntheticShuntBlockA(), "PID", "0xZZ")));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT(VE_STATE_UNAVAILABLE, p.fields().state(VE_FIELD_PID));
    checkField(p, VE_FIELD_V, 13312);
}

void test_negative_values() {
    VeDirectTextParser p;
    FieldList fields = with(with(syntheticShuntBlockA(), "T", "-12"), "MON", "-9");
    feedAll(p, makeFrame(with(fields, "TTG", "-1")));
    checkField(p, VE_FIELD_I, -5210);
    checkField(p, VE_FIELD_P, -69);
    checkField(p, VE_FIELD_CE, -12500);
    checkField(p, VE_FIELD_T, -12);
    checkField(p, VE_FIELD_MON, -9);
    checkField(p, VE_FIELD_TTG, -1);
}

void test_corrupted_block_changes_nothing() {
    VeDirectTextParser p;
    feedAt(p, makeFrame(syntheticShuntBlockA()), 1000);
    feedAt(p, makeFrame(syntheticShuntBlockB()), 1500);
    const VeDirectFields before = p.fields();

    std::string bad = makeFrame(with(syntheticShuntBlockB(), "H4", "13"));
    bad[bad.find("H7\t") + 3] = '9';
    TEST_ASSERT_EQUAL_INT(1, feedAt(p, bad, 2000));
    TEST_ASSERT_FALSE(p.lastFrameValid());
    checkStoreEqual(before, p.fields());
}

void test_orion_block() {
    VeDirectTextParser p;
    feedAll(p, makeFrame(syntheticOrionBlock()));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    checkField(p, VE_FIELD_PID, 0xA3F0);
    checkField(p, VE_FIELD_FWE, 0x0112FF);
    checkField(p, VE_FIELD_V, 13420);
    checkField(p, VE_FIELD_DC_IN_V, 1412);
    checkField(p, VE_FIELD_DC_IN_I, 325);
    checkField(p, VE_FIELD_DC_IN_P, 459);
    checkField(p, VE_FIELD_CS, 3);
    checkField(p, VE_FIELD_OR, 0);

    feedAll(p, makeFrame(with(with(syntheticOrionBlock(), "CS", "11"), "OR", "0x00000081")));
    checkField(p, VE_FIELD_CS, 11);
    checkField(p, VE_FIELD_OR, 0x81);
}

void test_hex_inside_shunt_block() {
    VeDirectTextParser p;
    std::string frame = makeFrame(syntheticShuntBlockA());
    frame.insert(frame.find("SOC\t9") + 5, kHexLine);
    TEST_ASSERT_EQUAL_INT(1, feedAll(p, frame));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    checkField(p, VE_FIELD_SOC, 975);
    checkField(p, VE_FIELD_MON, 0);
}

void test_unterminated_hex_costs_one_block() {
    VeDirectTextParser p;
    std::string frame = makeFrame(with(syntheticShuntBlockA(), "V", "1"));
    frame.insert(frame.find("SOC\t9") + 5, ":A01020005");  // the '\n' was lost
    feedAll(p, frame);
    TEST_ASSERT_EQUAL_UINT32(0, p.validBlockCount());
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, p.fields().state(VE_FIELD_V));

    feedAll(p, makeFrame(syntheticShuntBlockA()));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    checkField(p, VE_FIELD_V, 13312);
}

void test_alarm_mixed_case() {
    VeDirectTextParser p;
    feedAll(p, makeFrame(with(syntheticShuntBlockA(), "Alarm", "On")));
    checkField(p, VE_FIELD_ALARM, 1);
}

void test_unknown_label_ignored() {
    VeDirectTextParser p;
    feedAll(p, makeFrame(with(syntheticShuntBlockA(), "XYZ", "not a number")));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    checkField(p, VE_FIELD_V, 13312);
}

// SYNTHETIC frame: not captured from hardware
static FieldList syntheticDistinctLabels(int count) {
    FieldList fields;
    for (int i = 0; i < count; ++i) {
        const VeDirectFieldId id = (VeDirectFieldId)i;
        VeDirectFieldId   found;
        VeDirectFieldKind kind;
        VeDirectFields::lookup(VeDirectFields::label(id), &found, &kind);
        fields.push_back({VeDirectFields::label(id), kind == VE_KIND_ONOFF ? "ON" : "1"});
    }
    return fields;
}

void test_block_buffer_limit() {
    VeDirectTextParser p;
    feedAll(p, makeFrame(syntheticDistinctLabels(33)));
    TEST_ASSERT_FALSE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, p.fields().state(VE_FIELD_V));

    // 32 fit, and repeating one of them does not need another entry.
    FieldList full = syntheticDistinctLabels(32);
    full.push_back({"V", "2"});
    feedAll(p, makeFrame(full));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    checkField(p, VE_FIELD_V, 2);
    checkField(p, (VeDirectFieldId)31, 1);
}

void test_legacy_yield_survives_other_block() {
    VeDirectTextParser p;
    feedAll(p, makeFrame(sampleFields()));
    feedAll(p, makeFrame({{"V", "26000"}}));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT32(26000, p.data().battV_mV);
    TEST_ASSERT_EQUAL_INT32(120, p.data().yieldTodayWh);
    TEST_ASSERT_TRUE(p.data().loadOn);
}

void test_counters_and_reset() {
    VeDirectTextParser p;
    TEST_ASSERT_EQUAL_UINT32(0, p.validBlockCount());
    TEST_ASSERT_EQUAL_UINT32(0, p.invalidBlockCount());
    feedAll(p, makeFrame(syntheticShuntBlockA()));
    feedAll(p, makeFrame(syntheticShuntBlockB()));
    std::string bad = makeFrame(syntheticShuntBlockA());
    bad[bad.size() - 1] = (char)(bad[bad.size() - 1] + 1);
    feedAll(p, bad);
    TEST_ASSERT_EQUAL_UINT32(2, p.validBlockCount());
    TEST_ASSERT_EQUAL_UINT32(1, p.invalidBlockCount());

    // reset() drops the block in progress and keeps everything committed.
    feedAll(p, "\r\nVS\t5000\r\nV\t1\r\n");
    p.reset();
    TEST_ASSERT_EQUAL_UINT32(2, p.validBlockCount());
    TEST_ASSERT_EQUAL_UINT32(1, p.invalidBlockCount());
    checkField(p, VE_FIELD_V, 13312);
    TEST_ASSERT_EQUAL_INT32(13312, p.data().battV_mV);
    feedAll(p, makeFrame(syntheticShuntBlockB()));
    TEST_ASSERT_TRUE(p.lastFrameValid());
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, p.fields().state(VE_FIELD_VS));
    checkField(p, VE_FIELD_V, 13312);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_valid_frame);
    RUN_TEST(test_load_off_parsed);
    RUN_TEST(test_checksum_fail_retains_previous);
    RUN_TEST(test_partial_then_complete);
    RUN_TEST(test_buffer_overflow_resets);
    RUN_TEST(test_multi_frame_sequence);
    RUN_TEST(test_all_cs_values);
    RUN_TEST(test_yield_conversion);
    RUN_TEST(test_negative_current);
    RUN_TEST(test_hex_between_records_resumes_frame);
    RUN_TEST(test_hex_mid_value_resumes_frame);
    RUN_TEST(test_hex_interrupt_keeps_checksum_guard);
    RUN_TEST(test_empty_value_rejected);
    RUN_TEST(test_trailing_chars_rejected);
    RUN_TEST(test_non_digit_rejected);
    RUN_TEST(test_out_of_range_rejected);
    RUN_TEST(test_yield_overflow_rejected);
    RUN_TEST(test_int32_limits_accepted);
    RUN_TEST(test_leading_chars_rejected);
    RUN_TEST(test_bad_value_survives_hex_frame);
    RUN_TEST(test_two_blocks_merge);
    RUN_TEST(test_block_stamps_are_independent);
    RUN_TEST(test_dashes_mark_field_unavailable);
    RUN_TEST(test_dashes_keep_legacy_value);
    RUN_TEST(test_malformed_dec_rejects_block);
    RUN_TEST(test_scale_guard_rejects_block);
    RUN_TEST(test_unreadable_pid_keeps_block);
    RUN_TEST(test_negative_values);
    RUN_TEST(test_corrupted_block_changes_nothing);
    RUN_TEST(test_orion_block);
    RUN_TEST(test_hex_inside_shunt_block);
    RUN_TEST(test_unterminated_hex_costs_one_block);
    RUN_TEST(test_alarm_mixed_case);
    RUN_TEST(test_unknown_label_ignored);
    RUN_TEST(test_block_buffer_limit);
    RUN_TEST(test_legacy_yield_survives_other_block);
    RUN_TEST(test_counters_and_reset);
    return UNITY_END();
}
