// VeDirectTextParser.cpp — see VeDirectTextParser.h
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include "VeDirectTextParser.h"

#include <errno.h>
#include <string.h>
#include <stdlib.h>

VeDirectTextParser::VeDirectTextParser()
    : _hexSink(nullptr), _hexCtx(nullptr) {
    reset();
}

void VeDirectTextParser::reset() {
    _state          = IDLE;
    _resumeState    = IDLE;
    _checksum       = 0;
    _nameIdx        = 0;
    _valueIdx       = 0;
    _overflow       = false;
    _badValue       = false;
    _lastFrameValid = false;
    _name[0]        = '\0';
    _value[0]       = '\0';
    // Note: reset() intentionally does not clear _data — the last good frame
    // must remain readable across a reset.
}

void VeDirectTextParser::setHexByteSink(HexByteSink sink, void* ctx) {
    _hexSink = sink;
    _hexCtx  = ctx;
}

// Parse one integer field value with strtol (handles optional sign). VE.Direct
// numeric fields are plain decimal; hex fields (e.g. PID) are not parsed here.
// Only an optional '-' and digits that fit int32_t are accepted: zero is a real
// reading for I, PPV, IL, CS and ERR, so a malformed value must not decode as
// one. A rejection marks the frame bad (see commitField()).
bool VeDirectTextParser::parseInt(const char* s, int32_t* out) {
    // strtol skips leading whitespace, takes a '+' and saturates out of range,
    // so check the first character and the range as well as the end pointer.
    const char* digits = (*s == '-') ? s + 1 : s;
    char* end = nullptr;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (*digits < '0' || *digits > '9' || *end != '\0' || errno == ERANGE ||
        v < INT32_MIN || v > INT32_MAX) {
        _badValue = true;
        return false;
    }
    *out = (int32_t)v;
    return true;
}

// 0.01 kWh units -> Wh, rejecting a value the conversion would overflow.
bool VeDirectTextParser::parseYield(const char* s, int32_t* out) {
    int32_t v;
    if (!parseInt(s, &v)) return false;
    if (v > INT32_MAX / 10 || v < INT32_MIN / 10) {
        _badValue = true;
        return false;
    }
    *out = v * 10;
    return true;
}

void VeDirectTextParser::commitField(const char* name, const char* value) {
    // Map each known VE.Direct label into the scratch struct. Unknown labels
    // (PID, FW, SER#, etc.) are ignored. A known numeric label whose value does
    // not parse leaves its field untouched and invalidates the whole frame, as
    // a buffer overflow does, so data() keeps the last good frame.
    int32_t v;
    if (strcmp(name, "V") == 0) {
        if (parseInt(value, &v)) _scratch.battV_mV = v;
    } else if (strcmp(name, "I") == 0) {
        if (parseInt(value, &v)) _scratch.battI_mA = v;
    } else if (strcmp(name, "VPV") == 0) {
        if (parseInt(value, &v)) _scratch.panelV_mV = v;
    } else if (strcmp(name, "PPV") == 0) {
        if (parseInt(value, &v)) _scratch.panelW = v;
    } else if (strcmp(name, "IL") == 0) {
        if (parseInt(value, &v)) _scratch.loadI_mA = v;
    } else if (strcmp(name, "LOAD") == 0) {
        _scratch.loadOn = (strcmp(value, "ON") == 0);
    } else if (strcmp(name, "CS") == 0) {
        if (parseInt(value, &v)) _scratch.chargeState = (int)v;
    } else if (strcmp(name, "MPPT") == 0) {
        if (parseInt(value, &v)) _scratch.mpptMode = (int)v;
    } else if (strcmp(name, "ERR") == 0) {
        if (parseInt(value, &v)) _scratch.errorCode = (int)v;
    } else if (strcmp(name, "H20") == 0) {
        // 0.01 kWh units -> Wh: 0.01 kWh = 10 Wh.
        if (parseYield(value, &v)) _scratch.yieldTodayWh = v;
    } else if (strcmp(name, "H22") == 0) {
        if (parseYield(value, &v)) _scratch.yieldYesterdayWh = v;
    } else if (strcmp(name, "HSDS") == 0 || strcmp(name, "Hsds") == 0) {
        if (parseInt(value, &v)) _scratch.daySequence = (int)v;
    }
}

bool VeDirectTextParser::parse(uint8_t inbyte) {
    // A ':' anywhere except while reading the single checksum byte marks the
    // start of an interleaved HEX frame. (The checksum byte can legitimately be
    // 0x3A ':', so it must not be treated as a HEX start.) Remember where the
    // Text frame was, so parsing resumes there once the HEX frame ends (§6.4).
    if (inbyte == ':' && _state != CHECKSUM && _state != RECORD_HEX) {
        _resumeState = _state;
        _state = RECORD_HEX;
    }

    // The running checksum covers every Text byte in the frame. HEX bytes are
    // excluded.
    if (_state != RECORD_HEX) {
        _checksum += inbyte;
    }

    switch (_state) {
    case IDLE:
        // Records are separated by "\r\n"; wait for the '\n'.
        if (inbyte == '\n') {
            _state = RECORD_BEGIN;
        }
        break;

    case RECORD_BEGIN:
        _nameIdx = 0;
        _name[_nameIdx++] = (char)inbyte;
        _state = RECORD_NAME;
        break;

    case RECORD_NAME:
        if (inbyte == '\t') {
            // A '\t' terminates the label. The special label "Checksum" marks
            // end-of-frame; its value is a single raw checksum byte.
            if (_nameIdx < kNameMax) {
                _name[_nameIdx] = '\0';
                if (strcmp(_name, "Checksum") == 0) {
                    _state = CHECKSUM;
                    break;
                }
            }
            _valueIdx = 0;
            _state = RECORD_VALUE;
        } else {
            if (_nameIdx < kNameMax - 1) {
                _name[_nameIdx++] = (char)inbyte;
            } else {
                _overflow = true;
            }
        }
        break;

    case RECORD_VALUE:
        if (inbyte == '\n') {
            // '\r' was skipped below; '\n' terminates the record.
            if (_valueIdx < kValueMax && !_overflow) {
                _value[_valueIdx] = '\0';
                commitField(_name, _value);
            }
            _state = RECORD_BEGIN;
        } else if (inbyte == '\r') {
            // skip
        } else {
            if (_valueIdx < kValueMax - 1) {
                _value[_valueIdx++] = (char)inbyte;
            } else {
                _overflow = true;
            }
        }
        break;

    case CHECKSUM: {
        // The checksum byte has just been added to _checksum above. A valid
        // frame sums to zero (mod 256).
        bool valid = (_checksum == 0) && !_overflow && !_badValue;
        _lastFrameValid = valid;
        if (valid) {
            _scratch.frameValid = true;
            _data = _scratch;              // commit only on success
        }
        // Prepare a fresh scratch/frame regardless of validity.
        _scratch  = VeDirectData();
        _checksum = 0;
        _overflow = false;
        _badValue = false;
        _state    = IDLE;
        return true;                        // one frame completed
    }

    case RECORD_HEX: {
        // A HEX frame interrupts an in-progress Text frame without ending it
        // (§6.4): the scratch fields and running checksum are kept, and Text
        // parsing resumes in the state it was in before the ':'. HEX bytes are
        // excluded from the Text checksum, so a resumed frame still validates
        // only if every Text byte arrived intact.
        bool hexDone = _hexSink ? _hexSink(inbyte, _hexCtx)
                                : (inbyte == '\n');  // no sink: skip the frame
        if (hexDone) {
            _state = _resumeState;
        }
        break;
    }
    }

    return false;
}
