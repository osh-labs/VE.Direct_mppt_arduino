// VeDirectTextParser.cpp — see VeDirectTextParser.h
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include "VeDirectTextParser.h"

#include <string.h>

VeDirectTextParser::VeDirectTextParser()
    : _validBlocks(0), _invalidBlocks(0), _hexSink(nullptr), _hexCtx(nullptr) {
    reset();
}

void VeDirectTextParser::reset() {
    _state          = IDLE;
    _resumeState    = IDLE;
    _checksum       = 0;
    _nameIdx        = 0;
    _valueIdx       = 0;
    _blockCount     = 0;
    _overflow       = false;
    _badValue       = false;
    _lastFrameValid = false;
    _name[0]        = '\0';
    _value[0]       = '\0';
    // Note: reset() intentionally does not clear _fields, _data or the
    // counters — the last good values must remain readable across a reset.
}

void VeDirectTextParser::setHexByteSink(HexByteSink sink, void* ctx) {
    _hexSink = sink;
    _hexCtx  = ctx;
}

// Parse one record into the block buffer. Unknown labels (SER#, BMV, etc.) are
// ignored. A decimal value that does not parse invalidates the whole block, as
// a buffer overflow does: zero is a real reading for many fields, so a damaged
// number must not decode as one. "---" only marks its own field unavailable.
void VeDirectTextParser::bufferField(const char* name, const char* value) {
    VeDirectFieldId   id;
    VeDirectFieldKind kind;
    if (!VeDirectFields::lookup(name, &id, &kind)) return;

    int32_t v;
    const VeDirectParseResult result = VeDirectFields::parseValue(kind, value, &v);
    if (result == VE_PARSE_MALFORMED) {
        _badValue = true;
        return;
    }
    // Reject a value that the conversion to its reported unit would overflow.
    const int32_t guard = VeDirectFields::scaleGuard(id);
    if (v > INT32_MAX / guard || v < INT32_MIN / guard) {
        _badValue = true;
        return;
    }

    uint8_t i = 0;
    while (i < _blockCount && _block[i].id != id) ++i;
    if (i == kBlockMax) {
        _overflow = true;
        return;
    }
    if (i == _blockCount) ++_blockCount;
    _block[i].id    = id;
    _block[i].value = v;
    _block[i].state = (result == VE_PARSE_VALUE) ? VE_STATE_VALID : VE_STATE_UNAVAILABLE;
}

void VeDirectTextParser::commitBlock(uint32_t nowMs) {
    for (uint8_t i = 0; i < _blockCount; ++i) {
        const BlockEntry& e = _block[i];
        _fields.set(e.id, e.value, e.state, nowMs);
        if (e.state == VE_STATE_VALID) updateData(e.id, e.value);
    }
    _data.frameValid = true;
}

void VeDirectTextParser::updateData(VeDirectFieldId id, int32_t value) {
    switch (id) {
    case VE_FIELD_V:    _data.battV_mV         = value;        break;
    case VE_FIELD_I:    _data.battI_mA         = value;        break;
    case VE_FIELD_VPV:  _data.panelV_mV        = value;        break;
    case VE_FIELD_PPV:  _data.panelW           = value;        break;
    case VE_FIELD_IL:   _data.loadI_mA         = value;        break;
    case VE_FIELD_LOAD: _data.loadOn           = (value != 0); break;
    case VE_FIELD_CS:   _data.chargeState      = (int)value;   break;
    case VE_FIELD_MPPT: _data.mpptMode         = (int)value;   break;
    case VE_FIELD_ERR:  _data.errorCode        = (int)value;   break;
    // 0.01 kWh units -> Wh: 0.01 kWh = 10 Wh.
    case VE_FIELD_H20:  _data.yieldTodayWh     = value * 10;   break;
    case VE_FIELD_H22:  _data.yieldYesterdayWh = value * 10;   break;
    case VE_FIELD_HSDS: _data.daySequence      = (int)value;   break;
    default: break;
    }
}

bool VeDirectTextParser::parse(uint8_t inbyte) {
    return parse(inbyte, 0);
}

bool VeDirectTextParser::parse(uint8_t inbyte, uint32_t nowMs) {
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
                bufferField(_name, _value);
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
            commitBlock(nowMs);            // commit only on success
            ++_validBlocks;
        } else {
            ++_invalidBlocks;
        }
        // Start a fresh block regardless of validity.
        _blockCount = 0;
        _checksum   = 0;
        _overflow   = false;
        _badValue   = false;
        _state      = IDLE;
        return true;                        // one frame completed
    }

    case RECORD_HEX: {
        // A HEX frame interrupts an in-progress Text frame without ending it
        // (§6.4): the buffered fields and running checksum are kept, and Text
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
