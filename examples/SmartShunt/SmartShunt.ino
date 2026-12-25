/*
 * SmartShunt — read a Victron SmartShunt over VE.Direct and print its values.
 *
 * The library only reads Text frames from the shunt; it never transmits.
 * SOC, consumed Ah and time-to-go read n/a until the shunt is synchronised.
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

#include <VeDirectSmartShunt.h>

VeDirectSmartShunt shunt;

const uint32_t kStaleMs = 5000;

// Print one reading as "label value unit", or n/a / stale.
void printReading(const __FlashStringHelper* label, const VeReading& r,
                  float divisor, int decimals, const __FlashStringHelper* unit) {
    Serial.print(label);
    if (!r.valid()) {
        Serial.println(F("n/a"));
    } else if (!r.fresh(kStaleMs)) {
        Serial.println(F("stale"));
    } else {
        Serial.print(r.value / divisor, decimals);
        Serial.print(' ');
        Serial.println(unit);
    }
}

void printLive() {
    Serial.println(F("---- SmartShunt ----"));
    printReading(F("Voltage     : "), shunt.voltage_mV(), 1000.0f, 3, F("V"));
    printReading(F("Current     : "), shunt.current_mA(), 1000.0f, 3, F("A"));
    printReading(F("Power       : "), shunt.power_W(), 1.0f, 0, F("W"));
    printReading(F("SOC         : "), shunt.soc_permille(), 10.0f, 1, F("%"));
    printReading(F("Consumed    : "), shunt.consumed_mAh(), 1000.0f, 3, F("Ah"));

    VeReading ttg = shunt.timeToGo_min();
    if (ttg.fresh(kStaleMs) && shunt.timeToGoInfinite()) {
        Serial.println(F("Time to go  : infinite"));
    } else {
        printReading(F("Time to go  : "), ttg, 1.0f, 0, F("min"));
    }
}

void printHistory() {
    Serial.println(F("---- History ----"));
    printReading(F("Deepest discharge     : "), shunt.deepestDischarge_mAh(), 1000.0f, 3, F("Ah"));
    printReading(F("Last discharge        : "), shunt.lastDischarge_mAh(), 1000.0f, 3, F("Ah"));
    printReading(F("Average discharge     : "), shunt.averageDischarge_mAh(), 1000.0f, 3, F("Ah"));
    printReading(F("Charge cycles         : "), shunt.chargeCycles(), 1.0f, 0, F(""));
    printReading(F("Full discharges       : "), shunt.fullDischarges(), 1.0f, 0, F(""));
    printReading(F("Cumulative drawn      : "), shunt.cumulativeDrawn_mAh(), 1000.0f, 3, F("Ah"));
    printReading(F("Minimum voltage       : "), shunt.minVoltage_mV(), 1000.0f, 3, F("V"));
    printReading(F("Maximum voltage       : "), shunt.maxVoltage_mV(), 1000.0f, 3, F("V"));
    printReading(F("Since full charge     : "), shunt.secondsSinceFullCharge(), 1.0f, 0, F("s"));
    printReading(F("Automatic syncs       : "), shunt.autoSyncs(), 1.0f, 0, F(""));
    printReading(F("Low voltage alarms    : "), shunt.lowVoltageAlarms(), 1.0f, 0, F(""));
    printReading(F("High voltage alarms   : "), shunt.highVoltageAlarms(), 1.0f, 0, F(""));
    printReading(F("Minimum aux voltage   : "), shunt.minAuxVoltage_mV(), 1000.0f, 3, F("V"));
    printReading(F("Maximum aux voltage   : "), shunt.maxAuxVoltage_mV(), 1000.0f, 3, F("V"));
    printReading(F("Discharged energy     : "), shunt.dischargedEnergy_Wh(), 1.0f, 0, F("Wh"));
    printReading(F("Charged energy        : "), shunt.chargedEnergy_Wh(), 1.0f, 0, F("Wh"));
}

void setup() {
    Serial.begin(115200);
    while (!Serial && millis() < 3000) { /* wait for USB serial, optionally */ }

    if (!shunt.begin(Serial1)) {
        Serial.println(F("VE.Direct: nothing detected (will keep trying)"));
    } else {
        Serial.println(F("VE.Direct: device detected"));
    }
}

void loop() {
    shunt.loop();

    static unsigned long lastLive = 0;
    if (millis() - lastLive >= 1000) {
        lastLive = millis();
        printLive();
    }

    static unsigned long lastHistory = 0;
    if (millis() - lastHistory >= 60000UL) {
        lastHistory = millis();
        printHistory();
    }
}
