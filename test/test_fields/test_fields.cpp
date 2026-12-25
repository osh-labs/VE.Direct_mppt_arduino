// Host unit tests for VeDirectFields. Run with:
//   pio test -e native -f test_fields
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include <unity.h>

#include "VeDirectFields.h"

struct ExpectedLabel {
    const char*       label;
    VeDirectFieldId   id;
    VeDirectFieldKind kind;
};

static const ExpectedLabel kExpected[] = {
    {"V", VE_FIELD_V, VE_KIND_DEC},
    {"VS", VE_FIELD_VS, VE_KIND_DEC},
    {"VM", VE_FIELD_VM, VE_KIND_DEC},
    {"DM", VE_FIELD_DM, VE_KIND_DEC},
    {"VPV", VE_FIELD_VPV, VE_KIND_DEC},
    {"PPV", VE_FIELD_PPV, VE_KIND_DEC},
    {"I", VE_FIELD_I, VE_KIND_DEC},
    {"IL", VE_FIELD_IL, VE_KIND_DEC},
    {"LOAD", VE_FIELD_LOAD, VE_KIND_ONOFF},
    {"T", VE_FIELD_T, VE_KIND_DEC},
    {"P", VE_FIELD_P, VE_KIND_DEC},
    {"CE", VE_FIELD_CE, VE_KIND_DEC},
    {"SOC", VE_FIELD_SOC, VE_KIND_DEC},
    {"TTG", VE_FIELD_TTG, VE_KIND_DEC},
    {"Alarm", VE_FIELD_ALARM, VE_KIND_ONOFF},
    {"Relay", VE_FIELD_RELAY, VE_KIND_ONOFF},
    {"AR", VE_FIELD_AR, VE_KIND_DEC},
    {"OR", VE_FIELD_OR, VE_KIND_HEX},
    {"H1", VE_FIELD_H1, VE_KIND_DEC},
    {"H2", VE_FIELD_H2, VE_KIND_DEC},
    {"H3", VE_FIELD_H3, VE_KIND_DEC},
    {"H4", VE_FIELD_H4, VE_KIND_DEC},
    {"H5", VE_FIELD_H5, VE_KIND_DEC},
    {"H6", VE_FIELD_H6, VE_KIND_DEC},
    {"H7", VE_FIELD_H7, VE_KIND_DEC},
    {"H8", VE_FIELD_H8, VE_KIND_DEC},
    {"H9", VE_FIELD_H9, VE_KIND_DEC},
    {"H10", VE_FIELD_H10, VE_KIND_DEC},
    {"H11", VE_FIELD_H11, VE_KIND_DEC},
    {"H12", VE_FIELD_H12, VE_KIND_DEC},
    {"H13", VE_FIELD_H13, VE_KIND_DEC},
    {"H14", VE_FIELD_H14, VE_KIND_DEC},
    {"H15", VE_FIELD_H15, VE_KIND_DEC},
    {"H16", VE_FIELD_H16, VE_KIND_DEC},
    {"H17", VE_FIELD_H17, VE_KIND_DEC},
    {"H18", VE_FIELD_H18, VE_KIND_DEC},
    {"H19", VE_FIELD_H19, VE_KIND_DEC},
    {"H20", VE_FIELD_H20, VE_KIND_DEC},
    {"H21", VE_FIELD_H21, VE_KIND_DEC},
    {"H22", VE_FIELD_H22, VE_KIND_DEC},
    {"H23", VE_FIELD_H23, VE_KIND_DEC},
    {"ERR", VE_FIELD_ERR, VE_KIND_DEC},
    {"CS", VE_FIELD_CS, VE_KIND_DEC},
    {"FW", VE_FIELD_FW, VE_KIND_FW},
    {"FWE", VE_FIELD_FWE, VE_KIND_HEX},
    {"PID", VE_FIELD_PID, VE_KIND_HEX},
    {"HSDS", VE_FIELD_HSDS, VE_KIND_DEC},
    {"MODE", VE_FIELD_MODE, VE_KIND_DEC},
    {"MPPT", VE_FIELD_MPPT, VE_KIND_DEC},
    {"MON", VE_FIELD_MON, VE_KIND_DEC},
    {"DC_IN_V", VE_FIELD_DC_IN_V, VE_KIND_DEC},
    {"DC_IN_I", VE_FIELD_DC_IN_I, VE_KIND_DEC},
    {"DC_IN_P", VE_FIELD_DC_IN_P, VE_KIND_DEC},
};

void setUp() {}
void tearDown() {}

static void checkValue(VeDirectFieldKind kind, const char* text, int32_t expected) {
    int32_t out = 99;
    TEST_ASSERT_EQUAL_INT_MESSAGE(VE_PARSE_VALUE, VeDirectFields::parseValue(kind, text, &out), text);
    TEST_ASSERT_EQUAL_INT32_MESSAGE(expected, out, text);
}

static void checkNoValue(VeDirectFieldKind kind, const char* text, VeDirectParseResult expected) {
    int32_t out = 99;
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected, VeDirectFields::parseValue(kind, text, &out), text);
    TEST_ASSERT_EQUAL_INT32_MESSAGE(0, out, text);
}

void test_lookup_every_label() {
    TEST_ASSERT_EQUAL_INT(53, VE_FIELD_COUNT);
    TEST_ASSERT_EQUAL_INT(VE_FIELD_COUNT, sizeof(kExpected) / sizeof(kExpected[0]));
    for (const ExpectedLabel& e : kExpected) {
        VeDirectFieldId   id   = VE_FIELD_COUNT;
        VeDirectFieldKind kind = VE_KIND_DEC;
        TEST_ASSERT_TRUE_MESSAGE(VeDirectFields::lookup(e.label, &id, &kind), e.label);
        TEST_ASSERT_EQUAL_INT_MESSAGE(e.id, id, e.label);
        TEST_ASSERT_EQUAL_INT_MESSAGE(e.kind, kind, e.label);
        TEST_ASSERT_EQUAL_STRING(e.label, VeDirectFields::label(e.id));
    }
}

void test_lookup_unknown_label() {
    VeDirectFieldId   id;
    VeDirectFieldKind kind;
    const char* unknown[] = {"SER#", "BMV", "", "v", "H", "H24", "ALARM", "Checksum"};
    for (const char* label : unknown) {
        TEST_ASSERT_FALSE_MESSAGE(VeDirectFields::lookup(label, &id, &kind), label);
    }
}

void test_lookup_hsds_alias() {
    VeDirectFieldId   id   = VE_FIELD_COUNT;
    VeDirectFieldKind kind = VE_KIND_HEX;
    TEST_ASSERT_TRUE(VeDirectFields::lookup("Hsds", &id, &kind));
    TEST_ASSERT_EQUAL_INT(VE_FIELD_HSDS, id);
    TEST_ASSERT_EQUAL_INT(VE_KIND_DEC, kind);
}

void test_parse_dashes_unavailable() {
    checkNoValue(VE_KIND_DEC,   "---", VE_PARSE_UNAVAILABLE);
    checkNoValue(VE_KIND_HEX,   "---", VE_PARSE_UNAVAILABLE);
    checkNoValue(VE_KIND_ONOFF, "---", VE_PARSE_UNAVAILABLE);
    checkNoValue(VE_KIND_FW,    "---", VE_PARSE_UNAVAILABLE);
}

void test_parse_dec() {
    checkValue(VE_KIND_DEC, "0", 0);
    checkValue(VE_KIND_DEC, "-1", -1);
    checkValue(VE_KIND_DEC, "2147483647", INT32_MAX);
    checkValue(VE_KIND_DEC, "-2147483648", INT32_MIN);
    const char* malformed[] = {"abc", "12a", "--", "-", "+12", " 12", "12 ", "",
                               "2147483648", "-2147483649", "99999999999999999999999"};
    for (const char* text : malformed) checkNoValue(VE_KIND_DEC, text, VE_PARSE_MALFORMED);
}

void test_parse_hex() {
    checkValue(VE_KIND_HEX, "0x00000081", 0x81);
    checkValue(VE_KIND_HEX, "0112FF", 0x0112FF);
    checkValue(VE_KIND_HEX, "0Xa3f0", 0xA3F0);
    checkValue(VE_KIND_HEX, "0xFFFFFFFF", -1);
    const char* bad[] = {"0xZZ", "0x", "", "0x123456789", "-1"};
    for (const char* text : bad) checkNoValue(VE_KIND_HEX, text, VE_PARSE_UNAVAILABLE);
}

void test_parse_onoff() {
    checkValue(VE_KIND_ONOFF, "ON", 1);
    checkValue(VE_KIND_ONOFF, "OFF", 0);
    checkValue(VE_KIND_ONOFF, "On", 1);
    checkValue(VE_KIND_ONOFF, "off", 0);
    const char* bad[] = {"maybe", "", "O", "ONE", "OF"};
    for (const char* text : bad) checkNoValue(VE_KIND_ONOFF, text, VE_PARSE_UNAVAILABLE);
}

void test_parse_fw() {
    checkValue(VE_KIND_FW, "0413", 413);
    checkValue(VE_KIND_FW, "C208", 208);
    const char* bad[] = {"4.13", "", "C", "CC208", "c208", "123456"};
    for (const char* text : bad) checkNoValue(VE_KIND_FW, text, VE_PARSE_UNAVAILABLE);
}

void test_scale_guard() {
    TEST_ASSERT_EQUAL_INT32(10,  VeDirectFields::scaleGuard(VE_FIELD_H17));
    TEST_ASSERT_EQUAL_INT32(10,  VeDirectFields::scaleGuard(VE_FIELD_H18));
    TEST_ASSERT_EQUAL_INT32(10,  VeDirectFields::scaleGuard(VE_FIELD_H19));
    TEST_ASSERT_EQUAL_INT32(10,  VeDirectFields::scaleGuard(VE_FIELD_H20));
    TEST_ASSERT_EQUAL_INT32(10,  VeDirectFields::scaleGuard(VE_FIELD_H22));
    TEST_ASSERT_EQUAL_INT32(10,  VeDirectFields::scaleGuard(VE_FIELD_DC_IN_V));
    TEST_ASSERT_EQUAL_INT32(100, VeDirectFields::scaleGuard(VE_FIELD_DC_IN_I));
    TEST_ASSERT_EQUAL_INT32(1,   VeDirectFields::scaleGuard(VE_FIELD_V));
    TEST_ASSERT_EQUAL_INT32(1,   VeDirectFields::scaleGuard(VE_FIELD_H21));
}

void test_set_and_read() {
    VeDirectFields f;
    f.set(VE_FIELD_V, 13312, VE_STATE_VALID, 1000);
    TEST_ASSERT_EQUAL_INT(VE_STATE_VALID, f.state(VE_FIELD_V));
    TEST_ASSERT_TRUE(f.valid(VE_FIELD_V));
    TEST_ASSERT_EQUAL_INT32(13312, f.raw(VE_FIELD_V));
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, f.state(VE_FIELD_VS));  // neighbour untouched

    f.set(VE_FIELD_V, 55, VE_STATE_UNAVAILABLE, 2000);
    TEST_ASSERT_EQUAL_INT(VE_STATE_UNAVAILABLE, f.state(VE_FIELD_V));
    TEST_ASSERT_FALSE(f.valid(VE_FIELD_V));
    TEST_ASSERT_EQUAL_INT32(0, f.raw(VE_FIELD_V));
    TEST_ASSERT_EQUAL_UINT32(500, f.ageMs(VE_FIELD_V, 2500));

    f.clear();
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, f.state(VE_FIELD_V));
}

void test_age_and_fresh_across_wrap() {
    VeDirectFields f;
    f.set(VE_FIELD_I, -5210, VE_STATE_VALID, 0xFFFFFFF0UL);
    TEST_ASSERT_EQUAL_UINT32(0x20, f.ageMs(VE_FIELD_I, 0x10));
    VeReading r = f.reading(VE_FIELD_I, 0x10);
    TEST_ASSERT_EQUAL_INT32(-5210, r.value);
    TEST_ASSERT_TRUE(r.valid());
    TEST_ASSERT_TRUE(r.fresh(0x20));
    TEST_ASSERT_FALSE(r.fresh(0x1F));
}

void test_never_seen_reading() {
    VeDirectFields f;
    VeReading r = f.reading(VE_FIELD_SOC, 1234);
    TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, r.state);
    TEST_ASSERT_EQUAL_INT32(0, r.value);
    TEST_ASSERT_EQUAL_UINT32(VeDirectFields::kAgeNever, r.ageMs);
    TEST_ASSERT_FALSE(r.valid());
    TEST_ASSERT_FALSE(r.fresh(VeDirectFields::kAgeNever));
}

void test_scaled() {
    VeDirectFields f;
    f.set(VE_FIELD_DC_IN_I, 325, VE_STATE_VALID, 100);
    VeReading r = f.scaled(VE_FIELD_DC_IN_I, 150, 100);
    TEST_ASSERT_EQUAL_INT32(32500, r.value);
    TEST_ASSERT_TRUE(r.valid());
    TEST_ASSERT_EQUAL_UINT32(50, r.ageMs);

    f.set(VE_FIELD_DC_IN_I, 0, VE_STATE_UNAVAILABLE, 200);
    r = f.scaled(VE_FIELD_DC_IN_I, 200, 100);
    TEST_ASSERT_EQUAL_INT32(0, r.value);
    TEST_ASSERT_EQUAL_INT(VE_STATE_UNAVAILABLE, r.state);
}

void test_out_of_range_id() {
    VeDirectFields f;
    const VeDirectFieldId ids[] = {VE_FIELD_COUNT, (VeDirectFieldId)255};
    for (VeDirectFieldId id : ids) {
        f.set(id, 7, VE_STATE_VALID, 10);
        TEST_ASSERT_EQUAL_INT(VE_STATE_NEVER, f.state(id));
        TEST_ASSERT_EQUAL_INT32(0, f.raw(id));
        TEST_ASSERT_EQUAL_UINT32(VeDirectFields::kAgeNever, f.ageMs(id, 20));
        TEST_ASSERT_FALSE(f.reading(id, 20).valid());
        TEST_ASSERT_EQUAL_STRING("", VeDirectFields::label(id));
        TEST_ASSERT_EQUAL_INT32(1, VeDirectFields::scaleGuard(id));
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_lookup_every_label);
    RUN_TEST(test_lookup_unknown_label);
    RUN_TEST(test_lookup_hsds_alias);
    RUN_TEST(test_parse_dashes_unavailable);
    RUN_TEST(test_parse_dec);
    RUN_TEST(test_parse_hex);
    RUN_TEST(test_parse_onoff);
    RUN_TEST(test_parse_fw);
    RUN_TEST(test_scale_guard);
    RUN_TEST(test_set_and_read);
    RUN_TEST(test_age_and_fresh_across_wrap);
    RUN_TEST(test_never_seen_reading);
    RUN_TEST(test_scaled);
    RUN_TEST(test_out_of_range_id);
    return UNITY_END();
}
