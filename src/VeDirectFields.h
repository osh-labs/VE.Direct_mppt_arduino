// VeDirectFields.h
//
// Per-field store for VE.Direct Text values. Devices such as the SmartShunt
// split their fields over several Text blocks, so each field carries its own
// value, state and receive time. Also holds the table of known labels and the
// value parser. Contains no Arduino dependencies so it can be used in host-side
// unit tests.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#ifndef VEDIRECT_FIELDS_H
#define VEDIRECT_FIELDS_H

#include <stdint.h>

// One id per known Text label. The order matches the label table in
// VeDirectFields.cpp.
enum VeDirectFieldId : uint8_t {
    VE_FIELD_V = 0, VE_FIELD_VS, VE_FIELD_VM, VE_FIELD_DM, VE_FIELD_VPV, VE_FIELD_PPV,
    VE_FIELD_I, VE_FIELD_IL, VE_FIELD_LOAD, VE_FIELD_T, VE_FIELD_P, VE_FIELD_CE,
    VE_FIELD_SOC, VE_FIELD_TTG, VE_FIELD_ALARM, VE_FIELD_RELAY, VE_FIELD_AR, VE_FIELD_OR,
    VE_FIELD_H1,  VE_FIELD_H2,  VE_FIELD_H3,  VE_FIELD_H4,  VE_FIELD_H5,  VE_FIELD_H6,
    VE_FIELD_H7,  VE_FIELD_H8,  VE_FIELD_H9,  VE_FIELD_H10, VE_FIELD_H11, VE_FIELD_H12,
    VE_FIELD_H13, VE_FIELD_H14, VE_FIELD_H15, VE_FIELD_H16, VE_FIELD_H17, VE_FIELD_H18,
    VE_FIELD_H19, VE_FIELD_H20, VE_FIELD_H21, VE_FIELD_H22, VE_FIELD_H23,
    VE_FIELD_ERR, VE_FIELD_CS, VE_FIELD_FW, VE_FIELD_FWE, VE_FIELD_PID, VE_FIELD_HSDS,
    VE_FIELD_MODE, VE_FIELD_MPPT, VE_FIELD_MON,
    VE_FIELD_DC_IN_V, VE_FIELD_DC_IN_I, VE_FIELD_DC_IN_P,
    VE_FIELD_COUNT
};

enum VeDirectFieldState : uint8_t {
    VE_STATE_NEVER = 0,        // label not received since power-up
    VE_STATE_VALID = 1,        // last received value was well-formed
    VE_STATE_UNAVAILABLE = 2   // device sent "---" or text that is not a value
};

enum VeDirectFieldKind : uint8_t { VE_KIND_DEC, VE_KIND_HEX, VE_KIND_ONOFF, VE_KIND_FW };

enum VeDirectParseResult : uint8_t {
    VE_PARSE_VALUE,        // well-formed; *out holds the value
    VE_PARSE_UNAVAILABLE,  // "---", or unreadable text for a HEX, ONOFF or FW label
    VE_PARSE_MALFORMED     // DEC label only: not a number. The parser rejects the block
};

// One field as seen at a given time.
struct VeReading {
    int32_t            value;   // 0 unless state == VE_STATE_VALID
    VeDirectFieldState state;
    uint32_t           ageMs;   // VeDirectFields::kAgeNever when state == VE_STATE_NEVER

    bool valid() const { return state == VE_STATE_VALID; }
    bool fresh(uint32_t maxAgeMs) const { return valid() && ageMs <= maxAgeMs; }
};

// An out-of-range id (>= VE_FIELD_COUNT) reads as NEVER and is ignored by set().
class VeDirectFields {
public:
    static const uint32_t kAgeNever = 0xFFFFFFFFUL;

    VeDirectFields();

    // Set every field to VE_STATE_NEVER.
    void clear();

    VeDirectFieldState state(VeDirectFieldId id) const;
    bool     valid(VeDirectFieldId id) const;

    // Value in the unit the device sends; 0 unless the state is VALID.
    int32_t  raw(VeDirectFieldId id) const;

    // Time since the field was last received, valid or unavailable. Safe across
    // the 32-bit millisecond wrap.
    uint32_t ageMs(VeDirectFieldId id, uint32_t nowMs) const;

    VeReading reading(VeDirectFieldId id, uint32_t nowMs) const;

    // As reading(), with value * mul. Values stored by the Text parser cannot
    // overflow while mul <= scaleGuard(id).
    VeReading scaled(VeDirectFieldId id, uint32_t nowMs, int32_t mul) const;

    // Parser use. state must be VALID or UNAVAILABLE; UNAVAILABLE stores value 0.
    void set(VeDirectFieldId id, int32_t value, VeDirectFieldState state, uint32_t nowMs);

    // Find a Text label (exact, case-sensitive). Returns false if unknown.
    static bool lookup(const char* label, VeDirectFieldId* id, VeDirectFieldKind* kind);

    // Canonical label of a field; "" for an out-of-range id.
    static const char* label(VeDirectFieldId id);

    // Largest multiplier an accessor applies to this field.
    static int32_t scaleGuard(VeDirectFieldId id);

    // Decode one value. *out is 0 unless the result is VE_PARSE_VALUE.
    static VeDirectParseResult parseValue(VeDirectFieldKind kind, const char* text, int32_t* out);

private:
    int32_t            _value[VE_FIELD_COUNT];
    uint32_t           _stampMs[VE_FIELD_COUNT];
    VeDirectFieldState _state[VE_FIELD_COUNT];
};

#endif // VEDIRECT_FIELDS_H
