// VeDirectFields.cpp — see VeDirectFields.h
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include "VeDirectFields.h"

#include <string.h>

const uint32_t VeDirectFields::kAgeNever;

namespace {

struct LabelEntry {
    const char*       label;
    VeDirectFieldKind kind;
};

// Indexed by VeDirectFieldId. The comment gives the unit sent by the device.
const LabelEntry kLabels[] = {
    {"V",       VE_KIND_DEC},  // mV
    {"VS",      VE_KIND_DEC},  // mV
    {"VM",      VE_KIND_DEC},  // mV
    {"DM",      VE_KIND_DEC},  // per mille
    {"VPV",     VE_KIND_DEC},  // mV
    {"PPV",     VE_KIND_DEC},  // W
    {"I",       VE_KIND_DEC},  // mA
    {"IL",      VE_KIND_DEC},  // mA
    {"LOAD",    VE_KIND_ONOFF},// 0 or 1
    {"T",       VE_KIND_DEC},  // deg C
    {"P",       VE_KIND_DEC},  // W
    {"CE",      VE_KIND_DEC},  // mAh
    {"SOC",     VE_KIND_DEC},  // per mille
    {"TTG",     VE_KIND_DEC},  // minutes, -1 = infinite
    {"Alarm",   VE_KIND_ONOFF},// 0 or 1
    {"Relay",   VE_KIND_ONOFF},// 0 or 1
    {"AR",      VE_KIND_DEC},  // bit mask
    {"OR",      VE_KIND_HEX},  // bit mask
    {"H1",      VE_KIND_DEC},  // mAh
    {"H2",      VE_KIND_DEC},  // mAh
    {"H3",      VE_KIND_DEC},  // mAh
    {"H4",      VE_KIND_DEC},  // count
    {"H5",      VE_KIND_DEC},  // count
    {"H6",      VE_KIND_DEC},  // mAh
    {"H7",      VE_KIND_DEC},  // mV
    {"H8",      VE_KIND_DEC},  // mV
    {"H9",      VE_KIND_DEC},  // s
    {"H10",     VE_KIND_DEC},  // count
    {"H11",     VE_KIND_DEC},  // count
    {"H12",     VE_KIND_DEC},  // count
    {"H13",     VE_KIND_DEC},  // count
    {"H14",     VE_KIND_DEC},  // count
    {"H15",     VE_KIND_DEC},  // mV
    {"H16",     VE_KIND_DEC},  // mV
    {"H17",     VE_KIND_DEC},  // 0.01 kWh
    {"H18",     VE_KIND_DEC},  // 0.01 kWh
    {"H19",     VE_KIND_DEC},  // 0.01 kWh
    {"H20",     VE_KIND_DEC},  // 0.01 kWh
    {"H21",     VE_KIND_DEC},  // W
    {"H22",     VE_KIND_DEC},  // 0.01 kWh
    {"H23",     VE_KIND_DEC},  // W
    {"ERR",     VE_KIND_DEC},  // code
    {"CS",      VE_KIND_DEC},  // code
    {"FW",      VE_KIND_FW},   // number
    {"FWE",     VE_KIND_HEX},  // 0xHHMMLL
    {"PID",     VE_KIND_HEX},  // product id
    {"HSDS",    VE_KIND_DEC},  // day number
    {"MODE",    VE_KIND_DEC},  // code
    {"MPPT",    VE_KIND_DEC},  // code
    {"MON",     VE_KIND_DEC},  // code
    {"DC_IN_V", VE_KIND_DEC},  // 0.01 V
    {"DC_IN_I", VE_KIND_DEC},  // 0.1 A
    {"DC_IN_P", VE_KIND_DEC},  // W
};

static_assert(sizeof(kLabels) / sizeof(kLabels[0]) == VE_FIELD_COUNT,
              "kLabels must have one entry per VeDirectFieldId");

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// Optional '-' and digits that fit int32_t; nothing else.
bool parseDec(const char* s, int32_t* out) {
    const bool negative = (*s == '-');
    if (negative) ++s;
    if (*s == '\0') return false;
    const int64_t limit = negative ? -(int64_t)INT32_MIN : (int64_t)INT32_MAX;
    int64_t v = 0;
    for (; *s != '\0'; ++s) {
        if (!isDigit(*s)) return false;
        v = v * 10 + (*s - '0');
        if (v > limit) return false;
    }
    *out = (int32_t)(negative ? -v : v);
    return true;
}

// Optional "0x", then 1 to 8 hex digits, stored as the bit pattern.
bool parseHex(const char* s, int32_t* out) {
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    uint32_t v = 0;
    uint8_t  digits = 0;
    for (; *s != '\0'; ++s) {
        uint8_t nibble;
        if (isDigit(*s))                      nibble = (uint8_t)(*s - '0');
        else if (*s >= 'A' && *s <= 'F')      nibble = (uint8_t)(*s - 'A' + 10);
        else if (*s >= 'a' && *s <= 'f')      nibble = (uint8_t)(*s - 'a' + 10);
        else return false;
        if (++digits > 8) return false;
        v = (v << 4) | nibble;
    }
    if (digits == 0) return false;
    *out = (int32_t)v;
    return true;
}

// Compare with an upper-case ASCII word, ignoring the case of s.
bool equalsUpper(const char* s, const char* upper) {
    for (; *s != '\0' && *upper != '\0'; ++s, ++upper) {
        const char c = (*s >= 'a' && *s <= 'z') ? (char)(*s - 'a' + 'A') : *s;
        if (c != *upper) return false;
    }
    return *s == *upper;
}

bool parseOnOff(const char* s, int32_t* out) {
    if (equalsUpper(s, "ON"))  { *out = 1; return true; }
    if (equalsUpper(s, "OFF")) { *out = 0; return true; }
    return false;
}

// Optional release-candidate letter (dropped), then 1 to 5 decimal digits.
bool parseFw(const char* s, int32_t* out) {
    if (*s >= 'A' && *s <= 'Z') ++s;
    int32_t v = 0;
    uint8_t digits = 0;
    for (; *s != '\0'; ++s) {
        if (!isDigit(*s) || ++digits > 5) return false;
        v = v * 10 + (*s - '0');
    }
    if (digits == 0) return false;
    *out = v;
    return true;
}

} // namespace

VeDirectFields::VeDirectFields() {
    clear();
}

void VeDirectFields::clear() {
    for (uint8_t i = 0; i < VE_FIELD_COUNT; ++i) {
        _value[i]   = 0;
        _stampMs[i] = 0;
        _state[i]   = VE_STATE_NEVER;
    }
}

VeDirectFieldState VeDirectFields::state(VeDirectFieldId id) const {
    return (id < VE_FIELD_COUNT) ? _state[id] : VE_STATE_NEVER;
}

bool VeDirectFields::valid(VeDirectFieldId id) const {
    return state(id) == VE_STATE_VALID;
}

int32_t VeDirectFields::raw(VeDirectFieldId id) const {
    return valid(id) ? _value[id] : 0;
}

uint32_t VeDirectFields::ageMs(VeDirectFieldId id, uint32_t nowMs) const {
    if (state(id) == VE_STATE_NEVER) return kAgeNever;
    return nowMs - _stampMs[id];
}

VeReading VeDirectFields::reading(VeDirectFieldId id, uint32_t nowMs) const {
    return scaled(id, nowMs, 1);
}

VeReading VeDirectFields::scaled(VeDirectFieldId id, uint32_t nowMs, int32_t mul) const {
    VeReading r;
    r.value = (int32_t)((int64_t)raw(id) * mul);
    r.state = state(id);
    r.ageMs = ageMs(id, nowMs);
    return r;
}

void VeDirectFields::set(VeDirectFieldId id, int32_t value, VeDirectFieldState state,
                         uint32_t nowMs) {
    if (id >= VE_FIELD_COUNT) return;
    _value[id]   = (state == VE_STATE_VALID) ? value : 0;
    _state[id]   = state;
    _stampMs[id] = nowMs;
}

bool VeDirectFields::lookup(const char* label, VeDirectFieldId* id, VeDirectFieldKind* kind) {
    // Both spellings are in use for the day sequence number.
    if (strcmp(label, "Hsds") == 0) label = "HSDS";
    for (uint8_t i = 0; i < VE_FIELD_COUNT; ++i) {
        if (strcmp(label, kLabels[i].label) == 0) {
            *id   = (VeDirectFieldId)i;
            *kind = kLabels[i].kind;
            return true;
        }
    }
    return false;
}

const char* VeDirectFields::label(VeDirectFieldId id) {
    return (id < VE_FIELD_COUNT) ? kLabels[id].label : "";
}

int32_t VeDirectFields::scaleGuard(VeDirectFieldId id) {
    switch (id) {
    case VE_FIELD_H17:
    case VE_FIELD_H18:
    case VE_FIELD_H19:
    case VE_FIELD_H20:
    case VE_FIELD_H22:
    case VE_FIELD_DC_IN_V:
        return 10;
    case VE_FIELD_DC_IN_I:
        return 100;
    default:
        return 1;
    }
}

VeDirectParseResult VeDirectFields::parseValue(VeDirectFieldKind kind, const char* text,
                                               int32_t* out) {
    *out = 0;
    if (strcmp(text, "---") == 0) return VE_PARSE_UNAVAILABLE;

    // Only a DEC label can reject the block. The format of the other kinds
    // varies by product and must not discard the measurements sent with them.
    bool ok = false;
    switch (kind) {
    case VE_KIND_DEC:
        return parseDec(text, out) ? VE_PARSE_VALUE : VE_PARSE_MALFORMED;
    case VE_KIND_HEX:   ok = parseHex(text, out);   break;
    case VE_KIND_ONOFF: ok = parseOnOff(text, out); break;
    case VE_KIND_FW:    ok = parseFw(text, out);    break;
    }
    return ok ? VE_PARSE_VALUE : VE_PARSE_UNAVAILABLE;
}
