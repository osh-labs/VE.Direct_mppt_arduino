// VeDirectOrionXS.cpp — see VeDirectOrionXS.h
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include "VeDirectOrionXS.h"

#include <limits.h>  // ULONG_MAX

static_assert((VeDirectOrionRegisters::NETWORK_MODE_EXTERNAL_CONTROL & VeDirectOrionRegisters::NETWORK_MODE_BMS_BIT) == 0, "BMS bit must never be set");

namespace {

struct PollEntry {
    uint16_t reg;
    uint8_t  mul;       // register unit to stored unit
    bool     signed16;
};

// In the bit order of VeDirectOrionXS::PollItem.
const PollEntry kPollTable[] = {
    {VeDirectOrionRegisters::CHARGER_TEMPERATURE,    1, true},
    {VeDirectOrionRegisters::DEVICE_MODE,            1, false},
    {VeDirectOrionRegisters::DEVICE_OFF_REASON,      1, false},
    {VeDirectOrionRegisters::DEVICE_STATE,           1, false},
    {VeDirectOrionRegisters::ERROR_CODE,             1, false},
    {VeDirectOrionRegisters::INPUT_VOLTAGE,         10, false},
    {VeDirectOrionRegisters::INPUT_CURRENT,        100, false},
    {VeDirectOrionRegisters::INPUT_POWER,           10, false},
    {VeDirectOrionRegisters::OUTPUT_VOLTAGE,        10, false},
    {VeDirectOrionRegisters::OUTPUT_CURRENT,       100, false},
    {VeDirectOrionRegisters::OUTPUT_POWER,          10, false},
    {VeDirectOrionRegisters::BATTERY_MAX_CURRENT,  100, false},
    {VeDirectOrionRegisters::NETWORK_MODE,           1, false},
    {VeDirectOrionRegisters::CHARGE_CURRENT_LIMIT, 100, false},
};

// Number of the lowest set bit; mask must not be 0.
uint8_t lowestBit(uint16_t mask) {
    uint8_t i = 0;
    while (!(mask & 1)) {
        mask = (uint16_t)(mask >> 1);
        ++i;
    }
    return i;
}

}  // namespace

VeDirectOrionXS::VeDirectOrionXS()
    : _requireMatch(true),
      _productSeen(false),
      _attachMs(0),
      _inFlight(REQ_NONE),
      _sentValue(0),
      _cmdStatus(CMD_NONE),
      _cmdOn(false),
      _limitState(LIMIT_INACTIVE),
      _limitRaw(0),
      _limitFlags(0),
      _limitStepNext(false),
      _haveConfirmed(false),
      _haveSequence(false),
      _limitSentMs(0),
      _confirmedMs(0),
      _sequenceMs(0),
      _clearMs(0),
      _refreshMs(kDefaultRefreshMs),
      _waitFromMs(0),
      _waitMs(0),
      _polled(),  // all VE_STATE_NEVER
      _pollItems(POLL_NONE),
      _pollLeft(0),
      _pollIndex(0),
      _haveCycle(false),
      _havePollEnd(false),
      _pollMs(kDefaultPollMs),
      _cycleMs(0),
      _pollEndMs(0),
      _pollFailures(0) {
    static_assert(sizeof(kPollTable) / sizeof(kPollTable[0]) == kPollCount &&
                      POLL_ALL == (1UL << kPollCount) - 1,
                  "one table entry per PollItem");
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

bool VeDirectOrionXS::begin(HardwareSerial& serial, unsigned long baud,
                            unsigned long timeoutMs) {
    _prepareAttach();
    bool seen = _link.begin(serial, baud, timeoutMs);
    _checkProductSeen();
    return seen;
}

bool VeDirectOrionXS::attach(Stream& stream, unsigned long probeTimeoutMs) {
    _prepareAttach();
    bool seen = _link.attach(stream, probeTimeoutMs);
    _checkProductSeen();
    return seen;
}

bool VeDirectOrionXS::loop() {
    bool validCompleted = _link.loop();
    _checkProductSeen();
    _step();
    return validCompleted;
}

// The link drops its request on begin() / attach(), so its result never comes.
// The new stream may lead to another device: nothing about it is confirmed yet.
void VeDirectOrionXS::_prepareAttach() {
    _productSeen   = false;
    _attachMs      = millis();
    _inFlight      = REQ_NONE;
    _limitStepNext = false;
    if (_cmdStatus == CMD_PENDING) {
        _cmdStatus = CMD_FAILED;
    }
    if (_limitRequested()) {
        _limitState = LIMIT_PENDING;
    }
    _schedule(_attachMs, 0);

    _pollLeft  = 0;
    _haveCycle = false;
    _link.onAsync(&VeDirectOrionXS::_asyncTrampoline, this);
}

// The field store survives begin() / attach(), so an old product id must not
// count. "Less than" also rejects one received in the same millisecond.
void VeDirectOrionXS::_checkProductSeen() {
    if (!_productSeen) {
        const unsigned long now = millis();
        _productSeen = fields().ageMs(VE_FIELD_PID, (uint32_t)now) <
                       (uint32_t)(now - _attachMs);
    }
}

// ---------------------------------------------------------------------------
// Identity and telemetry
// ---------------------------------------------------------------------------

bool VeDirectOrionXS::isOrionXS() const {
    VeReading pid = productId();
    return _productSeen && pid.valid() && pid.value >= 0 && pid.value <= 0xFFFF &&
           VeDirectProductId::isOrionXS((uint16_t)pid.value);
}

VeReading VeDirectOrionXS::inputVoltage_mV() const {
    return fields().scaled(VE_FIELD_DC_IN_V, (uint32_t)millis(), 10);
}

VeReading VeDirectOrionXS::inputCurrent_mA() const {
    return fields().scaled(VE_FIELD_DC_IN_I, (uint32_t)millis(), 100);
}

// ---------------------------------------------------------------------------
// Blocking reads
// ---------------------------------------------------------------------------

bool VeDirectOrionXS::readFirmwareVersion(uint32_t* ver24, unsigned long timeoutMs) {
    return _link.getFirmwareVersion24(ver24, timeoutMs);
}

bool VeDirectOrionXS::readDeviceMode(uint8_t* mode, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!_link.hexGet(VeDirectOrionRegisters::DEVICE_MODE, &v, timeoutMs)) {
        return false;
    }
    if (mode) *mode = (uint8_t)v;
    return true;
}

bool VeDirectOrionXS::readStoredCurrentLimit_mA(uint32_t* mA, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!_link.hexGet(VeDirectOrionRegisters::BATTERY_MAX_CURRENT, &v, timeoutMs)) {
        return false;
    }
    if (mA) *mA = v * 100UL;
    return true;
}

// ---------------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------------

bool VeDirectOrionXS::requestChargerEnabled(bool on) {
    if (!writesAllowed() || _cmdStatus == CMD_PENDING) {
        return false;
    }
    _cmdOn     = on;
    _cmdStatus = CMD_PENDING;
    return true;
}

bool VeDirectOrionXS::setTemporaryCurrentLimit(uint32_t mA) {
    if (mA > kMaxLimit_mA) {
        return false;
    }
    uint16_t raw = (uint16_t)(mA / 100UL);  // round down: never above the request
    if (_limitRequested() && raw == _limitRaw) {
        return true;
    }
    _limitRaw   = raw;
    _limitState = LIMIT_PENDING;
    if (_haveSequence) {
        _schedule(_sequenceMs, kMinSequenceGapMs);
    } else {
        _schedule(0, 0);
    }
    return true;
}

void VeDirectOrionXS::clearTemporaryCurrentLimit() {
    // A repeated clear must not restart the 60 s release timeout.
    if (!_limitRequested()) {
        return;
    }
    _limitRaw      = 0;
    _limitState    = LIMIT_RELEASING;
    _limitStepNext = false;
    _clearMs       = millis();
    _schedule(0, 0);
}

unsigned long VeDirectOrionXS::msSinceLimitConfirmed() const {
    return _haveConfirmed ? millis() - _confirmedMs : ULONG_MAX;
}

void VeDirectOrionXS::setLimitRefreshInterval(unsigned long ms) {
    if (ms < kMinRefreshMs) {
        ms = kMinRefreshMs;
    } else if (ms > kMaxRefreshMs) {
        ms = kMaxRefreshMs;
    }
    _refreshMs = ms;
}

// ---------------------------------------------------------------------------
// Scheduler
// ---------------------------------------------------------------------------

bool VeDirectOrionXS::_limitRequested() const {
    return _limitState == LIMIT_PENDING || _limitState == LIMIT_ACTIVE ||
           _limitState == LIMIT_LOST;
}

void VeDirectOrionXS::_schedule(unsigned long fromMs, unsigned long waitMs) {
    _waitFromMs = fromMs;
    _waitMs     = waitMs;
}

// One pass: take the result of a finished request, update the limit state, then
// send at most one new request.
void VeDirectOrionXS::_step() {
    const unsigned long now = millis();

    if (_inFlight != REQ_NONE && !_link.hexRequestBusy()) {
        _finishRequest(now);
    }
    _updateLimitState(now);

    if (_inFlight != REQ_NONE) {
        return;
    }
    if (!writesAllowed()) {
        _limitStepNext = false;  // start over with a full sequence
        if (_cmdStatus == CMD_PENDING) {
            _cmdStatus = CMD_FAILED;  // do not act on it at some later time
        }
        return;
    }

    // Sources in order of priority; each returns true if it sent a request.
    if (_sendCommand()) return;
    if (_sendRelease(now)) return;
    if (_sendLimit(now)) return;
    _sendPoll(now);
}

void VeDirectOrionXS::_finishRequest(unsigned long now) {
    if (_inFlight == REQ_POLL) {
        _inFlight = REQ_NONE;
        _finishPoll(now);
        return;
    }

    const VeDirectArduino::HexRequestStatus status = _link.hexRequestStatus();
    // A Set reply echoes the value. Another value means a late reply to an
    // earlier write of the same register, which confirms nothing.
    const bool ok = (status == VeDirectArduino::HEX_REQ_OK) &&
                    _link.hexRequestValue() == _sentValue;
    const Request owner = _inFlight;
    _inFlight = REQ_NONE;

    if (owner == REQ_COMMAND) {
        _cmdStatus = ok ? CMD_OK : CMD_FAILED;
        return;
    }

    if (owner == REQ_RELEASE) {
        // A limit requested since then has replaced the release.
        if (_limitState == LIMIT_RELEASING) {
            if (ok) {
                _limitState = LIMIT_INACTIVE;
            } else {
                _schedule(now, kRetryMs);
            }
        }
        return;
    }

    if (owner == REQ_LIMIT && (status == VeDirectArduino::HEX_REQ_OK ||
                               status == VeDirectArduino::HEX_REQ_FLAGS)) {
        _limitFlags = _link.hexRequestFlags();
    }
    if (!_limitRequested()) {
        return;  // cleared while the request was in flight
    }
    if (!ok) {
        _schedule(now, kRetryMs);
    } else if (owner == REQ_NETWORK_MODE) {
        _limitStepNext = true;
    } else if (_sentValue == _limitRaw) {
        // Timed from the write, not the reply: if the sketch was slow to call
        // loop(), the charger's own 60 s timer is already well advanced.
        _haveConfirmed = true;
        _confirmedMs   = _limitSentMs;
        _limitState    = LIMIT_ACTIVE;
        _schedule(_confirmedMs, _refreshMs);
    }
    // Otherwise the value changed in flight, and setTemporaryCurrentLimit() has
    // already scheduled the sequence that will confirm the new one.
}

void VeDirectOrionXS::_updateLimitState(unsigned long now) {
    if (_limitState == LIMIT_ACTIVE && (now - _confirmedMs) >= kLimitLostAfterMs) {
        _limitState = LIMIT_LOST;
    } else if (_limitState == LIMIT_RELEASING &&
               (now - _clearMs) >= kDeviceLimitTimeoutMs) {
        _limitState = LIMIT_INACTIVE;  // the charger has timed out by itself
    }
}

bool VeDirectOrionXS::_send(Request owner, uint16_t reg, uint32_t value,
                            uint8_t valueLen) {
    if (!_link.hexRequestSet(reg, value, valueLen, kRequestTimeoutMs)) {
        return false;  // no stream yet; try again on the next pass
    }
    _inFlight  = owner;
    _sentValue = value;
    return true;
}

bool VeDirectOrionXS::_sendCommand() {
    if (_cmdStatus != CMD_PENDING) {
        return false;
    }
    return _send(REQ_COMMAND, VeDirectOrionRegisters::DEVICE_MODE,
                 _cmdOn ? VeDirectOrionRegisters::DEVICE_MODE_ON
                        : VeDirectOrionRegisters::DEVICE_MODE_OFF, 1);
}

bool VeDirectOrionXS::_sendRelease(unsigned long now) {
    if (_limitState != LIMIT_RELEASING || !_due(now)) {
        return false;
    }
    return _send(REQ_RELEASE, VeDirectOrionRegisters::NETWORK_MODE,
                 VeDirectOrionRegisters::NETWORK_MODE_STANDALONE, 1);
}

bool VeDirectOrionXS::_sendLimit(unsigned long now) {
    if (!_limitRequested()) {
        return false;
    }
    if (_limitStepNext) {
        if (!_send(REQ_LIMIT, VeDirectOrionRegisters::CHARGE_CURRENT_LIMIT,
                   _limitRaw, 2)) {
            return false;
        }
        _limitStepNext = false;
        _limitSentMs   = now;
        return true;
    }
    if (!_due(now) ||
        !_send(REQ_NETWORK_MODE, VeDirectOrionRegisters::NETWORK_MODE,
               VeDirectOrionRegisters::NETWORK_MODE_EXTERNAL_CONTROL, 1)) {
        return false;
    }
    _haveSequence = true;
    _sequenceMs   = now;
    return true;
}

// ---------------------------------------------------------------------------
// Polling
// ---------------------------------------------------------------------------

void VeDirectOrionXS::setPolling(uint16_t items, unsigned long intervalMs) {
    if (intervalMs < kMinPollMs) {
        intervalMs = kMinPollMs;
    } else if (intervalMs > kMaxPollMs) {
        intervalMs = kMaxPollMs;
    }
    _pollMs = intervalMs;

    items &= POLL_ALL;
    if (items != _pollItems) {
        _pollItems = items;
        _pollLeft  = 0;
        _haveCycle = false;
    }
}

VeReading VeDirectOrionXS::polled(PollItem item) const {
    VeReading r = {0, VE_STATE_NEVER, VeDirectFields::kAgeNever};
    const uint16_t mask = (uint16_t)item;
    if ((mask & POLL_ALL) == 0 || (mask & (mask - 1)) != 0) {
        return r;  // not exactly one item
    }
    const PollSlot& slot = _polled[lowestBit(mask)];
    if (slot.state != VE_STATE_NEVER) {
        r.value = slot.value;
        r.state = slot.state;
        r.ageMs = (uint32_t)millis() - slot.stampMs;
    }
    return r;
}

bool VeDirectOrionXS::_sendPoll(unsigned long now) {
    // A Get might restart the charger's 60 s timeout and so delay the release.
    if (_pollItems == POLL_NONE || _limitState == LIMIT_RELEASING) {
        return false;
    }
    if (_havePollEnd && (now - _pollEndMs) < kPollGapMs) {
        return false;
    }
    const bool newCycle = (_pollLeft == 0);
    if (newCycle && _haveCycle && (now - _cycleMs) < _pollMs) {
        return false;
    }
    const uint16_t left  = newCycle ? _pollItems : _pollLeft;
    const uint8_t  index = lowestBit(left);
    if (!_link.hexRequestGet(kPollTable[index].reg, kRequestTimeoutMs)) {
        return false;
    }
    if (newCycle) {
        _haveCycle = true;
        _cycleMs   = now;
    }
    _pollLeft  = (uint16_t)(left & (left - 1));  // clear the lowest bit
    _pollIndex = index;
    _inFlight  = REQ_POLL;
    return true;
}

void VeDirectOrionXS::_finishPoll(unsigned long now) {
    _havePollEnd = true;
    _pollEndMs   = now;

    const VeDirectArduino::HexRequestStatus status = _link.hexRequestStatus();
    if (status == VeDirectArduino::HEX_REQ_OK) {
        _storePolled(_pollIndex, _link.hexRequestValue(), now);
    } else if (status == VeDirectArduino::HEX_REQ_FLAGS) {
        PollSlot& slot = _polled[_pollIndex];
        slot.value   = 0;
        slot.stampMs = (uint32_t)now;
        slot.state   = VE_STATE_UNAVAILABLE;
    } else {
        ++_pollFailures;  // keep the earlier value; its age shows the gap
    }
}

void VeDirectOrionXS::_storePolled(uint8_t index, uint32_t raw, unsigned long now) {
    const PollEntry& entry = kPollTable[index];
    PollSlot& slot = _polled[index];
    slot.value   = entry.signed16 ? (int32_t)(int16_t)(uint16_t)raw
                                  : (int32_t)(raw * entry.mul);
    slot.stampMs = (uint32_t)now;
    slot.state   = VE_STATE_VALID;
}

void VeDirectOrionXS::_asyncTrampoline(uint16_t reg, uint32_t value, void* ctx) {
    for (uint8_t i = 0; i < kPollCount; ++i) {
        if (kPollTable[i].reg == reg) {
            static_cast<VeDirectOrionXS*>(ctx)->_storePolled(i, value, millis());
            return;
        }
    }
}
