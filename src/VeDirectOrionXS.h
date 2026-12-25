// VeDirectOrionXS.h
//
// Victron Orion XS DC-DC charger over VE.Direct: Text telemetry, charger on/off
// and a temporary charge-current limit that loop() keeps refreshed.
//
// The temporary limit can only reduce current below the stored limit (register
// 0xEDF0). It ends 60 s after the last refresh, at a controller reset, or when
// the cable is removed, and the charger then returns to its stored limit.
// Protect the supply with the stored limit set in VictronConnect. Do not use
// the temporary limit as a safety function.
//
// Persistence of register 0x0200 (charger on/off) is not documented, so call
// requestChargerEnabled() on a state change only, not from a control loop.
//
// None of this is validated on hardware. Register behaviour is taken from the
// Orion XS HEX protocol document dated 16-06-2025.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#ifndef VEDIRECT_ORION_XS_H
#define VEDIRECT_ORION_XS_H

#include "VeDirectArduino.h"

class VeDirectOrionXS {
public:
    enum LimitState : uint8_t {
        LIMIT_INACTIVE,   // no limit requested
        LIMIT_PENDING,    // requested; current value not yet confirmed by the charger
        LIMIT_ACTIVE,     // both writes confirmed less than kLimitLostAfterMs ago
        LIMIT_LOST,       // was active; no confirmation for kLimitLostAfterMs.
                          // Assume the charger is back at its stored limit.
        LIMIT_RELEASING   // clear requested; waiting for release or for the 60 s timeout
    };
    enum CommandStatus : uint8_t { CMD_NONE, CMD_PENDING, CMD_OK, CMD_FAILED };

    enum : unsigned long {
        kDeviceLimitTimeoutMs = 60000UL,  // Victron: stand-alone after 1 minute without data
        kLimitLostAfterMs     = 55000UL,
        kDefaultRefreshMs     = 15000UL,
        kMinRefreshMs         = 5000UL,
        kMaxRefreshMs         = 30000UL,
        kRetryMs              = 2000UL,
        kMinSequenceGapMs     = 1000UL,
        kRequestTimeoutMs     = 500UL,
        kMaxLimit_mA          = 50000UL
    };

    VeDirectOrionXS();

    // As VeDirectArduino::begin() / attach(). A charger command still pending
    // fails; a requested limit is kept and must be confirmed again. The last
    // telemetry stays readable, but the product must be identified again before
    // anything is written.
    bool begin(HardwareSerial& serial, unsigned long baud = 19200,
               unsigned long timeoutMs = 3000);
    bool attach(Stream& stream, unsigned long probeTimeoutMs = 0);

    // Call from the sketch's loop(). Never blocks. Returns true when a valid
    // Text block was parsed. The limit is refreshed only while this is called.
    bool loop();

    unsigned long msSinceLastBlock() const { return _link.msSinceLastFrame(); }
    uint32_t validBlockCount() const { return _link.validBlockCount(); }
    uint32_t invalidBlockCount() const { return _link.invalidBlockCount(); }

    // -------------------------------------------------------------------------
    // Identity
    // -------------------------------------------------------------------------

    VeReading productId() const { return field(VE_FIELD_PID); }

    // PID valid, received since the last begin() / attach(), and 0xA3F0 or 0xA3F1.
    bool      isOrionXS() const;
    VeReading firmwareVersion24() const { return field(VE_FIELD_FWE); }  // 0xHHMMLL

    // While on (the default), nothing is written until isOrionXS() is true.
    void      requireProductMatch(bool on) { _requireMatch = on; }
    bool      writesAllowed() const { return !_requireMatch || isOrionXS(); }

    // -------------------------------------------------------------------------
    // Telemetry (Text)
    // -------------------------------------------------------------------------

    VeReading outputVoltage_mV() const { return field(VE_FIELD_V); }
    VeReading outputCurrent_mA() const { return field(VE_FIELD_I); }
    VeReading outputPower_W() const { return field(VE_FIELD_P); }
    VeReading inputVoltage_mV() const;        // DC_IN_V x 10
    VeReading inputCurrent_mA() const;        // DC_IN_I x 100
    VeReading inputPower_W() const { return field(VE_FIELD_DC_IN_P); }
    VeReading chargeState() const { return field(VE_FIELD_CS); }  // VeDirectArduino::ChargeState
    VeReading offReason() const { return field(VE_FIELD_OR); }    // VeDirectOffReason bits
    VeReading errorCode() const { return field(VE_FIELD_ERR); }
    VeReading deviceMode() const { return field(VE_FIELD_MODE); } // may never be sent
    VeReading field(VeDirectFieldId id) const { return _link.field(id); }
    const VeDirectFields& fields() const { return _link.fields(); }

    // -------------------------------------------------------------------------
    // Blocking reads for setup and diagnostics
    // -------------------------------------------------------------------------

    // Return false if a request is in flight.
    bool readFirmwareVersion(uint32_t* ver24, unsigned long timeoutMs = 500);     // 0x0102
    bool readDeviceMode(uint8_t* mode, unsigned long timeoutMs = 500);            // 0x0200
    bool readStoredCurrentLimit_mA(uint32_t* mA, unsigned long timeoutMs = 500);  // 0xEDF0, read only

    // -------------------------------------------------------------------------
    // Charger on/off
    // -------------------------------------------------------------------------

    // Queue one write of register 0x0200 (1 = on, 4 = off); there is no retry.
    // Returns false if writes are not allowed or a command is already pending.
    // A queued command fails, unsent, if writes stop being allowed.
    bool requestChargerEnabled(bool on);
    CommandStatus chargerCommandStatus() const { return _cmdStatus; }

    // -------------------------------------------------------------------------
    // Temporary charge-current limit. NOT a safety function (see top of file).
    // -------------------------------------------------------------------------

    // Rounded down to 0.1 A. Returns false, changing nothing, above
    // kMaxLimit_mA. Repeating the requested value has no effect, so this may be
    // called on every pass of a control loop.
    bool setTemporaryCurrentLimit(uint32_t mA);

    // Stop refreshing and hand control back to the charger's stored limit.
    void clearTemporaryCurrentLimit();

    LimitState limitState() const { return _limitState; }

    // Requested value after rounding; 0 when inactive or releasing. 0 is also a
    // valid request, so use limitState() to tell them apart.
    uint32_t temporaryCurrentLimit_mA() const { return (uint32_t)_limitRaw * 100UL; }

    // Time since the last confirmed limit write was sent. ULONG_MAX if never
    // confirmed.
    unsigned long msSinceLimitConfirmed() const;

    uint8_t lastLimitFlags() const { return _limitFlags; }  // flags of the last 0x2015 reply

    // Clamped to [kMinRefreshMs, kMaxRefreshMs]; used from the next refresh on.
    void setLimitRefreshInterval(unsigned long ms);

private:
    // Owner of the HEX request in flight.
    enum Request : uint8_t { REQ_NONE, REQ_COMMAND, REQ_RELEASE, REQ_NETWORK_MODE, REQ_LIMIT };

    void _prepareAttach();
    void _checkProductSeen();
    void _step();
    void _finishRequest(unsigned long now);
    void _updateLimitState(unsigned long now);
    bool _send(Request owner, uint16_t reg, uint32_t value, uint8_t valueLen);
    bool _sendCommand();
    bool _sendRelease(unsigned long now);
    bool _sendLimit(unsigned long now);

    bool _limitRequested() const;
    void _schedule(unsigned long fromMs, unsigned long waitMs);
    bool _due(unsigned long now) const { return (now - _waitFromMs) >= _waitMs; }

    VeDirectArduino _link;
    bool            _requireMatch;
    bool            _productSeen;  // PID received since the last begin() / attach()
    unsigned long   _attachMs;

    Request         _inFlight;
    uint32_t        _sentValue;    // value of the latest write

    CommandStatus _cmdStatus;
    bool          _cmdOn;

    LimitState    _limitState;
    uint16_t      _limitRaw;       // requested, 0.1 A
    uint8_t       _limitFlags;
    bool          _limitStepNext;  // 0x200E confirmed; 0x2015 is next
    bool          _haveConfirmed;
    bool          _haveSequence;
    unsigned long _limitSentMs;
    unsigned long _confirmedMs;
    unsigned long _sequenceMs;     // start of the latest sequence
    unsigned long _clearMs;
    unsigned long _refreshMs;

    // Next limit sequence, or next release write while releasing.
    unsigned long _waitFromMs;
    unsigned long _waitMs;
};

#endif // VEDIRECT_ORION_XS_H
