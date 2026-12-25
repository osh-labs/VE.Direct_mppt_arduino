// VeDirectOrionXS.h
//
// Victron Orion XS DC-DC charger over VE.Direct: Text telemetry, charger on/off
// and a temporary charge-current limit that loop() keeps refreshed. Optional
// HEX polling reads values that Text does not carry.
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
// Text is the primary telemetry source; polling is optional and off by default.
// It is not documented whether Get requests restart the charger's 60 s limit
// timeout, which is why polling stops while a limit is being released.
// LIMIT_LOST means "not confirmed"; networkMode() and activeCurrentLimit_mA()
// give the charger's own view when POLL_LIMIT_CHECK is enabled. Polled register
// values are stored as read, with no "not available" sentinel handling, because
// the Orion document defines none for these registers.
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

    // Registers that setPolling() can read, as a bit mask.
    enum PollItem : uint16_t {
        POLL_NONE                = 0x0000,
        POLL_CHARGER_TEMPERATURE = 0x0001,  // 0.01 deg C, signed
        POLL_DEVICE_MODE         = 0x0002,
        POLL_OFF_REASON          = 0x0004,  // VeDirectOffReason bits
        POLL_DEVICE_STATE        = 0x0008,  // VeDirectArduino::ChargeState
        POLL_ERROR_CODE          = 0x0010,
        POLL_INPUT_VOLTAGE       = 0x0020,  // mV
        POLL_INPUT_CURRENT       = 0x0040,  // mA
        POLL_INPUT_POWER         = 0x0080,  // mW
        POLL_OUTPUT_VOLTAGE      = 0x0100,  // mV
        POLL_OUTPUT_CURRENT      = 0x0200,  // mA
        POLL_OUTPUT_POWER        = 0x0400,  // mW
        POLL_STORED_LIMIT        = 0x0800,  // mA
        POLL_NETWORK_MODE        = 0x1000,
        POLL_ACTIVE_LIMIT        = 0x2000,  // mA
        POLL_STATUS      = 0x0007,   // temperature, device mode, off reason
        POLL_TELEMETRY   = 0x07F8,   // state, error, input and output V, I, P
        POLL_LIMIT_CHECK = 0x3800,   // stored limit, network mode, active limit
        POLL_ALL         = 0x3FFF
    };

    enum : unsigned long {
        kDefaultPollMs = 5000UL,
        kMinPollMs     = 1000UL,
        kMaxPollMs     = 60000UL,
        kPollGapMs     = 200UL   // from the end of one poll request to the next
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

    // -------------------------------------------------------------------------
    // Periodic HEX reads (optional)
    // -------------------------------------------------------------------------

    // Read each register in `items` (PollItem bits) once per interval, clamped
    // to [kMinPollMs, kMaxPollMs]. Only Get requests are sent, only while
    // writesAllowed(), and after any charger command or limit write. A cycle
    // that takes longer than the interval delays the next one. New items start
    // a new cycle; repeating the current settings has no effect. POLL_NONE
    // stops; the stored values stay and age.
    void     setPolling(uint16_t items, unsigned long intervalMs = kDefaultPollMs);
    uint16_t pollingItems() const { return _pollItems; }

    // Latest value of exactly one item, in the unit given at PollItem. Also
    // filled by async frames from the charger, even while polling is off.
    // Unavailable if the charger answered with an error flag.
    VeReading polled(PollItem item) const;

    uint32_t pollFailureCount() const { return _pollFailures; }  // refused or timed out

    VeReading chargerTemperature_centiC() const { return polled(POLL_CHARGER_TEMPERATURE); }
    VeReading polledDeviceMode() const { return polled(POLL_DEVICE_MODE); }
    VeReading polledOffReason() const { return polled(POLL_OFF_REASON); }
    VeReading storedCurrentLimit_mA() const { return polled(POLL_STORED_LIMIT); }
    VeReading activeCurrentLimit_mA() const { return polled(POLL_ACTIVE_LIMIT); }
    VeReading networkMode() const { return polled(POLL_NETWORK_MODE); }

private:
    // Owner of the HEX request in flight.
    enum Request : uint8_t { REQ_NONE, REQ_COMMAND, REQ_RELEASE, REQ_NETWORK_MODE, REQ_LIMIT,
                             REQ_POLL };

    enum : uint8_t { kPollCount = 14 };
    struct PollSlot {
        int32_t            value;
        uint32_t           stampMs;
        VeDirectFieldState state;
    };

    void _prepareAttach();
    void _checkProductSeen();
    void _step();
    void _finishRequest(unsigned long now);
    void _updateLimitState(unsigned long now);
    bool _send(Request owner, uint16_t reg, uint32_t value, uint8_t valueLen);
    bool _sendCommand();
    bool _sendRelease(unsigned long now);
    bool _sendLimit(unsigned long now);
    bool _sendPoll(unsigned long now);

    void _finishPoll(unsigned long now);
    void _storePolled(uint8_t index, uint32_t raw, unsigned long now);
    static void _asyncTrampoline(uint16_t reg, uint32_t value, void* ctx);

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

    // Polling. A slot's index is the bit number of its PollItem.
    PollSlot      _polled[kPollCount];
    uint16_t      _pollItems;
    uint16_t      _pollLeft;       // items still to request in this cycle
    uint8_t       _pollIndex;      // slot of the poll request in flight
    bool          _haveCycle;
    bool          _havePollEnd;
    unsigned long _pollMs;
    unsigned long _cycleMs;        // start of the latest cycle
    unsigned long _pollEndMs;      // end of the latest poll request
    uint32_t      _pollFailures;
};

#endif // VEDIRECT_ORION_XS_H
