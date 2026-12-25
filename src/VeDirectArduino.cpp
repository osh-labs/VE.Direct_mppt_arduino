// VeDirectArduino.cpp — see VeDirectArduino.h
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include "VeDirectArduino.h"

#include <limits.h>  // ULONG_MAX

VeDirectArduino::VeDirectArduino()
    : _stream(nullptr),
      _haveFrame(false),
      _lastFrameMs(0),
      _waiting(false),
      _expectResp(0),
      _matchReg(false),
      _expectReg(0),
      _matched(false),
      _errored(false),
      _reqStatus(HEX_REQ_IDLE),
      _reqExpectResp(0),
      _reqReg(0),
      _reqValue(0),
      _reqFlags(0),
      _reqStartMs(0),
      _reqTimeoutMs(0),
      _asyncCb(nullptr),
      _asyncCtx(nullptr),
      _asyncHead(0),
      _asyncCount(0) {}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

bool VeDirectArduino::begin(HardwareSerial& serial,
                            unsigned long   baud,
                            unsigned long   timeoutMs) {
    serial.begin(baud);
    return attach(serial, timeoutMs);
}

bool VeDirectArduino::attach(Stream& stream, unsigned long probeTimeoutMs) {
    _stream = &stream;

    _text.reset();
    _hex.reset();
    _text.setHexByteSink(&VeDirectArduino::_hexSinkTrampoline, this);

    _haveFrame   = false;
    _lastFrameMs = 0;
    _reqStatus   = HEX_REQ_IDLE;  // a request on the previous stream is void

    // Probe for a valid Text frame; always make at least one pass.
    unsigned long start = millis();
    do {
        if (_service()) {
            return true;
        }
    } while ((millis() - start) < probeTimeoutMs);
    return false;
}

bool VeDirectArduino::loop() {
    bool validCompleted = _service();
    // Read the clock again: an async callback may have started the request
    // after _service() took its sample.
    if (_reqStatus == HEX_REQ_PENDING &&
        (millis() - _reqStartMs) >= _reqTimeoutMs) {
        _reqStatus = HEX_REQ_TIMEOUT;
    }
    return validCompleted;
}

VeReading VeDirectArduino::field(VeDirectFieldId id) const {
    return _text.fields().reading(id, (uint32_t)millis());
}

unsigned long VeDirectArduino::msSinceLastFrame() const {
    if (!_haveFrame) {
        return ULONG_MAX;
    }
    return millis() - _lastFrameMs;
}

// ---------------------------------------------------------------------------
// Byte servicing / HEX dispatch
// ---------------------------------------------------------------------------

bool VeDirectArduino::_service() {
    bool validCompleted = false;
    if (!_stream) {
        return false;
    }
    const unsigned long now = millis();  // one timestamp for the whole pass
    while (_stream->available() > 0) {
        int c = _stream->read();
        if (c < 0) {
            break;
        }
        if (_text.parse((uint8_t)c, (uint32_t)now)) {
            // A Text frame completed. Record the timestamp only for valid ones.
            if (_text.lastFrameValid()) {
                _haveFrame   = true;
                _lastFrameMs = now;
                validCompleted = true;
            }
        }
    }
    return validCompleted;
}

bool VeDirectArduino::_hexSinkTrampoline(uint8_t b, void* ctx) {
    return static_cast<VeDirectArduino*>(ctx)->_hexFeed(b);
}

bool VeDirectArduino::_hexFeed(uint8_t b) {
    bool complete = _hex.feed(b);
    if (complete) {
        _handleHexFrame(_hex.lastFrame());
    }
    return complete;
}

void VeDirectArduino::_handleHexFrame(const VeDirectHexProtocol::Frame& f) {
    if (!f.checksumOk) {
        return;  // ignore corrupt frames
    }

    if (_waiting) {
        bool regOk = (!_matchReg) || (f.hasReg && f.reg == _expectReg);
        if (f.respType == _expectResp && regOk) {
            _respFrame = f;
            _matched   = true;
            return;
        }
        if (_isErrorResponse(f.respType)) {
            _errored = true;
            return;
        }
    }

    // The reply type must match too, so that a late Get reply cannot confirm a
    // Set of the same register.
    if (_reqStatus == HEX_REQ_PENDING) {
        if (f.respType == _reqExpectResp && f.hasReg && f.reg == _reqReg) {
            _reqValue  = f.value;
            _reqFlags  = f.flags;
            _reqStatus = (f.flags == VeDirectHex::FLAG_OK) ? HEX_REQ_OK
                                                           : HEX_REQ_FLAGS;
            return;
        }
        if (_isErrorResponse(f.respType)) {
            _reqStatus = HEX_REQ_ERROR;
            return;
        }
    }

    // Async notifications may arrive at any time.
    if (f.respType == VeDirectHex::RSP_ASYNC && f.hasReg) {
        _dispatchAsync(f.reg, f.value);
    }
}

bool VeDirectArduino::_isErrorResponse(uint8_t respType) {
    return respType == VeDirectHex::RSP_ERROR ||
           respType == VeDirectHex::RSP_CHECKSUM_ERROR ||
           respType == VeDirectHex::RSP_UNKNOWN;
}

void VeDirectArduino::_dispatchAsync(uint16_t reg, uint32_t value) {
    if (_asyncCb) {
        _asyncCb(reg, value, _asyncCtx);
        return;  // callback consumes it; do not queue
    }
    // Poll model: enqueue, discarding the oldest on overflow.
    if (_asyncCount < VEDIRECT_ASYNC_QUEUE_DEPTH) {
        uint8_t tail = (uint8_t)((_asyncHead + _asyncCount) % VEDIRECT_ASYNC_QUEUE_DEPTH);
        _asyncQueue[tail].reg   = reg;
        _asyncQueue[tail].value = value;
        _asyncCount++;
    } else {
        // Overflow: overwrite oldest, advance head.
        _asyncQueue[_asyncHead].reg   = reg;
        _asyncQueue[_asyncHead].value = value;
        _asyncHead = (uint8_t)((_asyncHead + 1) % VEDIRECT_ASYNC_QUEUE_DEPTH);
    }
}

// ---------------------------------------------------------------------------
// Async accessors
// ---------------------------------------------------------------------------

void VeDirectArduino::onAsync(VeDirectAsyncCallback cb, void* ctx) {
    _asyncCb  = cb;
    _asyncCtx = ctx;
}

bool VeDirectArduino::popAsync(uint16_t* reg, uint32_t* value) {
    if (_asyncCount == 0) {
        return false;
    }
    if (reg)   *reg   = _asyncQueue[_asyncHead].reg;
    if (value) *value = _asyncQueue[_asyncHead].value;
    _asyncHead = (uint8_t)((_asyncHead + 1) % VEDIRECT_ASYNC_QUEUE_DEPTH);
    _asyncCount--;
    return true;
}

// ---------------------------------------------------------------------------
// Blocking transceive
// ---------------------------------------------------------------------------
//
// NOTE: HEX Error responses (RSP_ERROR) carry no register id (the wire format
// has none), so a stale Error frame from an already-abandoned prior exchange
// could in principle be misattributed to a *new* request if that new request
// is issued for a different register with no intervening loop()/hexGet/hexSet
// call to drain it first. Deliberately not "fixed" by pre-draining the RX
// buffer here: that would also discard any Text protocol bytes mid-flight at
// that moment, which is worse than this narrow, low-probability race.

VeDirectArduino::WaitResult
VeDirectArduino::_attempt(const uint8_t* frame, size_t len,
                          uint8_t expectResp, bool matchReg, uint16_t reg,
                          unsigned long timeoutMs) {
    if (!_stream) {
        return WAIT_TIMEOUT;
    }

    _waiting    = true;
    _matched    = false;
    _errored    = false;
    _expectResp = expectResp;
    _matchReg   = matchReg;
    _expectReg  = reg;

    _stream->write(frame, len);
    _stream->flush();

    unsigned long start = millis();
    WaitResult result = WAIT_TIMEOUT;
    while ((millis() - start) < timeoutMs) {
        _service();  // pumps bytes; may set _matched/_errored via dispatch
        if (_matched) { result = WAIT_MATCHED; break; }
        if (_errored) { result = WAIT_ERROR;   break; }
    }

    _waiting = false;
    return result;
}

bool VeDirectArduino::_transceive(const uint8_t* frame, size_t len,
                                  uint8_t expectResp, bool matchReg,
                                  uint16_t reg, unsigned long timeoutMs) {
    if (_reqStatus == HEX_REQ_PENDING) {
        return false;  // the line is in use; only loop() resolves the request
    }
    WaitResult r = _attempt(frame, len, expectResp, matchReg, reg, timeoutMs);
    if (r == WAIT_TIMEOUT) {
        r = _attempt(frame, len, expectResp, matchReg, reg, timeoutMs);  // retry once
    }
    return r == WAIT_MATCHED;
}

// ---------------------------------------------------------------------------
// Generic HEX interface
// ---------------------------------------------------------------------------

bool VeDirectArduino::hexGet(uint16_t reg, uint32_t* valueOut,
                             unsigned long timeoutMs) {
    uint8_t frame[VeDirectHexProtocol::kMaxFrame];
    size_t len = VeDirectHexProtocol::buildGet(frame, reg);
    if (!_transceive(frame, len, VeDirectHex::RSP_GET, true, reg, timeoutMs)) {
        return false;
    }
    if (_respFrame.flags != VeDirectHex::FLAG_OK) {
        return false;  // unknown id / not supported / param error
    }
    if (valueOut) {
        *valueOut = _respFrame.value;
    }
    return true;
}

bool VeDirectArduino::hexSet(uint16_t reg, uint32_t value, uint8_t valueLen,
                             unsigned long timeoutMs) {
    uint8_t frame[VeDirectHexProtocol::kMaxFrame];
    size_t len = VeDirectHexProtocol::buildSet(frame, reg, value, valueLen);
    if (!_transceive(frame, len, VeDirectHex::RSP_SET, true, reg, timeoutMs)) {
        return false;
    }
    return _respFrame.flags == VeDirectHex::FLAG_OK;
}

bool VeDirectArduino::hexPing(unsigned long timeoutMs) {
    uint8_t frame[VeDirectHexProtocol::kMaxFrame];
    size_t len = VeDirectHexProtocol::buildPing(frame);
    return _transceive(frame, len, VeDirectHex::RSP_PING, false, 0, timeoutMs);
}

// ---------------------------------------------------------------------------
// Non-blocking request
// ---------------------------------------------------------------------------

bool VeDirectArduino::_startRequest(const uint8_t* frame, size_t len,
                                    uint8_t expectResp, uint16_t reg,
                                    unsigned long timeoutMs) {
    // _waiting: called from an async callback during a blocking exchange.
    if (!_stream || _waiting || _reqStatus == HEX_REQ_PENDING) {
        return false;
    }
    _reqExpectResp = expectResp;
    _reqReg        = reg;
    _reqValue      = 0;
    _reqFlags      = 0;
    _reqTimeoutMs  = timeoutMs;

    _stream->write(frame, len);  // no flush(): it would block until sent

    _reqStartMs = millis();
    _reqStatus  = HEX_REQ_PENDING;
    return true;
}

bool VeDirectArduino::hexRequestGet(uint16_t reg, unsigned long timeoutMs) {
    uint8_t frame[VeDirectHexProtocol::kMaxFrame];
    size_t len = VeDirectHexProtocol::buildGet(frame, reg);
    return _startRequest(frame, len, VeDirectHex::RSP_GET, reg, timeoutMs);
}

bool VeDirectArduino::hexRequestSet(uint16_t reg, uint32_t value,
                                    uint8_t valueLen, unsigned long timeoutMs) {
    uint8_t frame[VeDirectHexProtocol::kMaxFrame];
    size_t len = VeDirectHexProtocol::buildSet(frame, reg, value, valueLen);
    return _startRequest(frame, len, VeDirectHex::RSP_SET, reg, timeoutMs);
}

// ---------------------------------------------------------------------------
// Convenience methods
// ---------------------------------------------------------------------------

bool VeDirectArduino::getProductId(uint16_t* pid, unsigned long timeoutMs) {
    uint8_t frame[VeDirectHexProtocol::kMaxFrame];
    size_t len = VeDirectHexProtocol::buildCommand(
        frame, VeDirectHex::CMD_PRODUCT_ID, nullptr, 0);
    if (!_transceive(frame, len, VeDirectHex::RSP_DONE, false, 0, timeoutMs)) {
        return false;
    }
    if (pid) {
        // 4-byte reply: byte0=instance(0x00), bytes1-2=product id, byte3=0xFF.
        // 2-byte reply (old fw): product id directly (endianness unreliable).
        if (_respFrame.valueLen >= 3) {
            *pid = (uint16_t)((_respFrame.value >> 8) & 0xFFFF);
        } else {
            *pid = (uint16_t)(_respFrame.value & 0xFFFF);
        }
    }
    return true;
}

bool VeDirectArduino::getFirmwareVersion(uint16_t* ver, unsigned long timeoutMs) {
    uint8_t frame[VeDirectHexProtocol::kMaxFrame];
    size_t len = VeDirectHexProtocol::buildCommand(
        frame, VeDirectHex::CMD_APP_VERSION, nullptr, 0);
    if (!_transceive(frame, len, VeDirectHex::RSP_DONE, false, 0, timeoutMs)) {
        return false;
    }
    if (ver) {
        // e.g. 0x0116 -> v1.16. Top two bits of the high byte are the fw type.
        *ver = (uint16_t)(_respFrame.value & 0xFFFF);
    }
    return true;
}

bool VeDirectArduino::getFirmwareVersion24(uint32_t* ver24, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectOrionRegisters::FIRMWARE_VERSION, &v, timeoutMs)) {
        return false;
    }
    if (ver24) *ver24 = (v >> 8) & 0xFFFFFFUL;  // byte 0 is an identifier
    return true;
}

bool VeDirectArduino::setLoadOutput(LoadMode mode, unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::LOAD_OUTPUT_CONTROL,
                  (uint32_t)mode, 1, timeoutMs);
}

bool VeDirectArduino::getLoadOutput(LoadMode* mode, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::LOAD_OUTPUT_CONTROL, &v, timeoutMs)) {
        return false;
    }
    if (mode) {
        *mode = (LoadMode)(v & 0x0F);  // lower nibble = mode; upper bits reserved
    }
    return true;
}

// --- Charger settings: mV <-> 0.01 V (÷10), mA <-> 0.1 A (÷100) ---

bool VeDirectArduino::setChargeCurrentLimit(uint16_t mA, unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::MAX_CHARGE_CURRENT,
                  (uint32_t)(mA / 100), 2, timeoutMs);
}

bool VeDirectArduino::getChargeCurrentLimit(uint16_t* mA, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::MAX_CHARGE_CURRENT, &v, timeoutMs)) {
        return false;
    }
    if (mA) *mA = (uint16_t)(v * 100);
    return true;
}

bool VeDirectArduino::setAbsorptionVoltage(uint16_t mV, unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::ABSORPTION_VOLTAGE,
                  (uint32_t)(mV / 10), 2, timeoutMs);
}

bool VeDirectArduino::getAbsorptionVoltage(uint16_t* mV, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::ABSORPTION_VOLTAGE, &v, timeoutMs)) {
        return false;
    }
    if (mV) *mV = (uint16_t)(v * 10);
    return true;
}

bool VeDirectArduino::setFloatVoltage(uint16_t mV, unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::FLOAT_VOLTAGE,
                  (uint32_t)(mV / 10), 2, timeoutMs);
}

bool VeDirectArduino::getFloatVoltage(uint16_t* mV, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::FLOAT_VOLTAGE, &v, timeoutMs)) {
        return false;
    }
    if (mV) *mV = (uint16_t)(v * 10);
    return true;
}

bool VeDirectArduino::setEqualisationVoltage(uint16_t mV, unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::EQUALISATION_VOLTAGE,
                  (uint32_t)(mV / 10), 2, timeoutMs);
}

bool VeDirectArduino::getEqualisationVoltage(uint16_t* mV, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::EQUALISATION_VOLTAGE, &v, timeoutMs)) {
        return false;
    }
    if (mV) *mV = (uint16_t)(v * 10);
    return true;
}

// --- Battery type: 0xFF = user-defined (required before writing the user
// charge parameters, else the controller rejects them with error 119) ---

bool VeDirectArduino::setBatteryTypeUser(unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::BATTERY_TYPE, 0xFF, 1, timeoutMs);
}

bool VeDirectArduino::getBatteryType(uint8_t* out, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::BATTERY_TYPE, &v, timeoutMs)) {
        return false;
    }
    if (out) *out = (uint8_t)(v & 0xFF);
    return true;
}

// --- Temperature compensation: sn16, 0.01 mV/K. Written/read as a 2-byte
// register; the signed value is carried in the low 16 bits. ---

bool VeDirectArduino::setTempCompensation(int16_t centiMvPerK, unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::TEMP_COMPENSATION,
                  (uint32_t)(uint16_t)centiMvPerK, 2, timeoutMs);
}

bool VeDirectArduino::getTempCompensation(int16_t* out, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::TEMP_COMPENSATION, &v, timeoutMs)) {
        return false;
    }
    if (out) *out = (int16_t)(uint16_t)(v & 0xFFFF);  // reinterpret un16 as sn16
    return true;
}

// --- Automatic equalisation mode: un8, 0 = off ---

bool VeDirectArduino::setAutoEqualisation(uint8_t mode, unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::AUTO_EQUALISE_MODE, mode, 1, timeoutMs);
}

bool VeDirectArduino::getAutoEqualisation(uint8_t* out, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::AUTO_EQUALISE_MODE, &v, timeoutMs)) {
        return false;
    }
    if (out) *out = (uint8_t)(v & 0xFF);
    return true;
}

// --- System voltage: un8, whole volts ---

bool VeDirectArduino::setSystemVoltage(uint8_t volts, unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::SYSTEM_VOLTAGE, volts, 1, timeoutMs);
}

bool VeDirectArduino::getSystemVoltage(uint8_t* out, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::SYSTEM_VOLTAGE, &v, timeoutMs)) {
        return false;
    }
    if (out) *out = (uint8_t)(v & 0xFF);
    return true;
}

// --- Maximum absorption time: un16, 0.01 hours (register unit, no scaling) ---

bool VeDirectArduino::setMaxAbsorptionTime(uint16_t centiHours, unsigned long timeoutMs) {
    return hexSet(VeDirectRegisters::MAX_ABSORPTION_TIME, centiHours, 2, timeoutMs);
}

bool VeDirectArduino::getMaxAbsorptionTime(uint16_t* out, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::MAX_ABSORPTION_TIME, &v, timeoutMs)) {
        return false;
    }
    if (out) *out = (uint16_t)(v & 0xFFFF);
    return true;
}

// --- Charger on/off via remote control ---
//
// Enabling on/off control requires two writes: first arm the remote-control
// on/off feature (REMOTE_CONTROL_USED bit 1 = 0x02), then write DEVICE_MODE
// (1 = on, 0 = off). The enable mask is re-sent every call by design — it
// clears on the controller's power-up and its bits are set-only, so re-sending
// is harmless. If the enable write fails we do not attempt the mode write.

bool VeDirectArduino::setCharger(bool on, unsigned long timeoutMs) {
    if (!hexSet(VeDirectRegisters::REMOTE_CONTROL_USED, 0x00000002UL, 4, timeoutMs)) {
        return false;
    }
    return hexSet(VeDirectRegisters::DEVICE_MODE, on ? 1 : 0, 1, timeoutMs);
}

bool VeDirectArduino::isCharging(bool* out, unsigned long timeoutMs) {
    uint32_t v = 0;
    if (!hexGet(VeDirectRegisters::DEVICE_STATE, &v, timeoutMs)) {
        return false;
    }
    if (out) *out = (v != 0);  // 0 = OFF / not charging; any other state = charging
    return true;
}
