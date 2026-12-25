// VeDirectTextParser.h
//
// Byte-level state machine for the VE.Direct *Text* protocol. Internal to the
// VeDirect_Arduino library. Has no Arduino dependency so it can be unit-tested on
// a host.
//
// A device may split its fields over several Text blocks, each with its own
// checksum. Every valid block is merged into a per-field store; fields that are
// not in the block keep their value.
//
// The state machine follows Victron's published reference algorithm. It also
// transparently handles HEX frames interleaved in the byte stream: when a ':'
// is seen outside of the Text checksum byte, subsequent bytes (through the
// terminating '\n') are handed to an optional "hex byte sink" instead of being
// parsed as Text. This is how Text and HEX frames sharing one UART are
// demultiplexed (spec §6.4). A Text frame interrupted by a HEX frame resumes
// where it left off once the HEX frame's '\n' arrives.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#ifndef VEDIRECT_TEXT_PARSER_H
#define VEDIRECT_TEXT_PARSER_H

#include <stdint.h>
#include "VeDirectData.h"
#include "VeDirectFields.h"

class VeDirectTextParser {
public:
    // Sink for bytes belonging to an interleaved HEX frame. Called once per
    // byte, starting with the leading ':' and continuing through the frame.
    // Must return true when the byte just consumed terminates the HEX frame
    // (i.e. the '\n'); the Text state machine then resumes.
    typedef bool (*HexByteSink)(uint8_t b, void* ctx);

    VeDirectTextParser();

    // Discard any in-progress frame and return to the idle state. Committed
    // values and the block counters are kept.
    void reset();

    // Route interleaved HEX bytes to this sink. Pass nullptr to disable
    // (in which case HEX frames are simply skipped, which is what the
    // standalone Text unit tests rely on).
    void setHexByteSink(HexByteSink sink, void* ctx);

    // Feed a single received byte. Returns true exactly once per completed
    // Text frame — at the moment the checksum byte is consumed — regardless of
    // whether the checksum was valid. Query lastFrameValid() to distinguish.
    bool parse(uint8_t b);                  // same as parse(b, 0)

    // As above. nowMs stamps the fields that a completing block commits.
    bool parse(uint8_t b, uint32_t nowMs);

    // Every known field received so far, with its state and receive time. Only
    // blocks that pass validation change it.
    const VeDirectFields& fields() const { return _fields; }

    // The MPPT fields merged from all *validated* frames. Data from a frame that
    // fails validation is not committed here, so each member always reflects the
    // last good value received for it (or the default if none yet).
    const VeDirectData& data() const { return _data; }

    // Whether the most recently completed frame passed validation (checksum,
    // buffer limits and decimal values).
    bool lastFrameValid() const { return _lastFrameValid; }

    // Completed blocks since construction, by validation result.
    uint32_t validBlockCount() const { return _validBlocks; }
    uint32_t invalidBlockCount() const { return _invalidBlocks; }

private:
    enum State {
        IDLE,          // waiting for the '\n' that begins a record
        RECORD_BEGIN,  // first char of a label
        RECORD_NAME,   // accumulating label until '\t'
        RECORD_VALUE,  // accumulating value until '\r'/'\n'
        CHECKSUM,      // the "Checksum" label was seen; next byte is the value
        RECORD_HEX     // a ':' was seen; bytes go to the hex sink
    };

    static const uint8_t kNameMax  = 16;  // longest label + NUL
    static const uint8_t kValueMax = 33;  // longest value + NUL
    static const uint8_t kBlockMax = 32;  // most known labels in one block

    struct BlockEntry {
        int32_t            value;
        VeDirectFieldId    id;
        VeDirectFieldState state;
    };

    void bufferField(const char* name, const char* value);
    void commitBlock(uint32_t nowMs);
    void updateData(VeDirectFieldId id, int32_t value);

    State   _state;
    State   _resumeState;              // Text state to return to after a HEX frame
    uint8_t _checksum;                 // running 8-bit sum of the current frame
    char    _name[kNameMax];
    uint8_t _nameIdx;
    char    _value[kValueMax];
    uint8_t _valueIdx;
    bool    _overflow;                 // label, value or block buffer overflowed
    bool    _badValue;                 // a numeric field did not parse this frame

    // Fields are collected in _block and only merged into _fields and _data
    // once the frame validates.
    BlockEntry     _block[kBlockMax];
    uint8_t        _blockCount;
    VeDirectFields _fields;
    VeDirectData   _data;
    bool           _lastFrameValid;
    uint32_t       _validBlocks;
    uint32_t       _invalidBlocks;

    HexByteSink _hexSink;
    void*       _hexCtx;
};

#endif // VEDIRECT_TEXT_PARSER_H
