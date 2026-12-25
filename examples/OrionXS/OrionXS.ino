/*
 * OrionXS — monitor and control a Victron Orion XS DC-DC charger over VE.Direct.
 *
 * Serial console commands (one character each):
 *   0  charger off
 *   1  charger on
 *   l  set a 10 A temporary charge-current limit
 *   c  clear the temporary limit
 *   s  read and print the stored limit
 *   p  turn HEX polling on or off
 *
 * The temporary limit can only reduce current below the stored limit (register
 * 0xEDF0). It ends 60 s after the last refresh, at a controller reset, or when
 * the cable is removed, and the charger then returns to its stored limit.
 * Protect the supply with the stored limit set in VictronConnect. Do not use
 * the temporary limit as a safety function.
 *
 * Persistence of register 0x0200 (charger on/off) is not documented, so change
 * it on a state change only, not from a control loop.
 *
 * Nothing is written until the charger has been identified from its Text
 * output, so a command sent right after start-up can be refused.
 *
 * Wiring (Victron VE.Direct 4-pin JST-PH -> 3.3V MCU):
 *   VE.Direct pin 1 (GND)  -> MCU GND
 *   VE.Direct pin 2 (TX)   -> MCU RX  (Serial1 RX)
 *   VE.Direct pin 3 (RX)   -> MCU TX  (Serial1 TX)
 *   VE.Direct pin 4 (+5V)  -> leave disconnected
 *
 * Adjust the UART instance (Serial1 here) to match your board's VE.Direct port.
 * If you need custom pins, start the port in the sketch and use attach().
 *
 * Not validated on hardware.
 *
 * Part of the VeDirect_Arduino library. MIT licensed.
 */

#include <VeDirectOrionXS.h>

VeDirectOrionXS orion;

const uint32_t kStaleMs = 5000;

// Print "label value unit", or n/a / stale. maxAgeMs sets the stale threshold.
void printReading(const __FlashStringHelper* label, const VeReading& r,
                  float divisor, int decimals, const __FlashStringHelper* unit,
                  uint32_t maxAgeMs = kStaleMs) {
    Serial.print(label);
    if (!r.valid()) {
        Serial.println(F("n/a"));
    } else if (!r.fresh(maxAgeMs)) {
        Serial.println(F("stale"));
    } else {
        Serial.print(r.value / divisor, decimals);
        Serial.print(' ');
        Serial.println(unit);
    }
}

const __FlashStringHelper* limitStateName(VeDirectOrionXS::LimitState s) {
    switch (s) {
        case VeDirectOrionXS::LIMIT_PENDING:   return F("pending");
        case VeDirectOrionXS::LIMIT_ACTIVE:    return F("active");
        case VeDirectOrionXS::LIMIT_LOST:      return F("lost (not confirmed)");
        case VeDirectOrionXS::LIMIT_RELEASING: return F("releasing");
        default:                               return F("inactive");
    }
}

void printStatus() {
    Serial.println(F("---- Orion XS ----"));
    printReading(F("Input voltage  : "), orion.inputVoltage_mV(), 1000.0f, 2, F("V"));
    printReading(F("Input current  : "), orion.inputCurrent_mA(), 1000.0f, 2, F("A"));
    printReading(F("Input power    : "), orion.inputPower_W(), 1.0f, 0, F("W"));
    printReading(F("Output voltage : "), orion.outputVoltage_mV(), 1000.0f, 2, F("V"));
    printReading(F("Output current : "), orion.outputCurrent_mA(), 1000.0f, 2, F("A"));
    printReading(F("Output power   : "), orion.outputPower_W(), 1.0f, 0, F("W"));
    printReading(F("Charge state   : "), orion.chargeState(), 1.0f, 0, F(""));

    VeReading off = orion.offReason();
    Serial.print(F("Off reason     : "));
    if (!off.valid()) {
        Serial.println(F("n/a"));
    } else if (!off.fresh(kStaleMs)) {
        Serial.println(F("stale"));
    } else {
        Serial.print(F("0x"));
        Serial.println((uint32_t)off.value, HEX);
    }

    if (orion.pollingItems() != VeDirectOrionXS::POLL_NONE) {
        // Polled values arrive every 5 s; allow a few missed cycles.
        const uint32_t polledMaxAgeMs = 3 * VeDirectOrionXS::kDefaultPollMs;
        printReading(F("Charger temp   : "), orion.chargerTemperature_centiC(),
                     100.0f, 2, F("C"), polledMaxAgeMs);
        printReading(F("Network mode   : "), orion.networkMode(),
                     1.0f, 0, F(""), polledMaxAgeMs);
        printReading(F("Active limit   : "), orion.activeCurrentLimit_mA(),
                     1000.0f, 1, F("A"), polledMaxAgeMs);
    }
}

void requestCharger(bool on) {
    if (orion.requestChargerEnabled(on)) {
        Serial.println(on ? F("Charger on: queued") : F("Charger off: queued"));
    } else {
        Serial.println(F("Refused: charger not identified yet, or a command is pending"));
    }
}

// Each command makes one request.
void handleCommand(char c) {
    switch (c) {
        case '0':
            requestCharger(false);
            break;
        case '1':
            requestCharger(true);
            break;
        case 'l':
            if (!orion.setTemporaryCurrentLimit(10000)) {
                Serial.println(F("Refused: limit out of range"));
            } else if (!orion.writesAllowed()) {
                Serial.println(F("Limit not sent: charger not identified yet (stays pending)"));
            } else {
                Serial.println(F("Temporary limit 10 A requested"));
            }
            break;
        case 'c':
            orion.clearTemporaryCurrentLimit();
            Serial.println(F("Temporary limit clear requested"));
            break;
        case 's': {
            uint32_t mA = 0;
            if (orion.readStoredCurrentLimit_mA(&mA)) {
                Serial.print(F("Stored limit: "));
                Serial.print(mA / 1000.0f, 1);
                Serial.println(F(" A"));
            } else {
                Serial.println(F("Stored limit: read failed or refused (request in flight)"));
            }
            break;
        }
        case 'p':
            if (orion.pollingItems() == VeDirectOrionXS::POLL_NONE) {
                orion.setPolling(VeDirectOrionXS::POLL_STATUS |
                                 VeDirectOrionXS::POLL_LIMIT_CHECK);
                Serial.println(F("Polling on"));
                if (!orion.writesAllowed()) {
                    Serial.println(F("No requests sent until the charger is identified"));
                }
            } else {
                orion.setPolling(VeDirectOrionXS::POLL_NONE);
                Serial.println(F("Polling off"));
            }
            break;
        default:
            break;  // ignore line endings and unknown characters
    }
}

void setup() {
    Serial.begin(115200);
    while (!Serial && millis() < 3000) { /* wait for USB serial, optionally */ }

    if (!orion.begin(Serial1)) {
        Serial.println(F("VE.Direct: nothing detected (will keep trying)"));
    } else {
        Serial.println(F("VE.Direct: device detected"));
    }
    Serial.println(F("Commands: 0 off, 1 on, l limit 10 A, c clear, s stored limit, p polling"));
}

void loop() {
    orion.loop();

    if (Serial.available() > 0) {
        handleCommand((char)Serial.read());
    }

    static VeDirectOrionXS::LimitState lastLimit = VeDirectOrionXS::LIMIT_INACTIVE;
    if (orion.limitState() != lastLimit) {
        lastLimit = orion.limitState();
        Serial.print(F("Temporary limit: "));
        Serial.println(limitStateName(lastLimit));
    }

    static unsigned long lastPrint = 0;
    if (millis() - lastPrint >= 1000) {
        lastPrint = millis();
        printStatus();
    }
}
