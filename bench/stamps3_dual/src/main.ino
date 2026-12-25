// VEDIRECT-CI-BOARDS: m5stack-stamps3
/*
 * DualStampS3 — read a SmartShunt and an Orion XS from one M5Stack StampS3.
 *
 * Wiring (pins below; VE.Direct pin 1 GND -> GND, pin 2 TX -> MCU RX,
 * pin 3 RX -> MCU TX, pin 4 +5V disconnected):
 *   SmartShunt -> Serial1
 *   Orion XS   -> Serial2
 * Each VE.Direct link should have its own galvanic isolator.
 *
 * Serial is the native USB port when built with -DARDUINO_USB_CDC_ON_BOOT=1.
 *
 * The Orion XS is polled with HEX Get requests for the charger temperature.
 * This sketch writes no settings.
 *
 * Not validated on hardware.
 *
 * Part of the VeDirect_Arduino library. MIT licensed.
 */

#include <VeDirectSmartShunt.h>
#include <VeDirectOrionXS.h>

// RX/TX orientation and port wiring not verified: confirm on the bench
const int kShuntRxPin = 4;
// RX/TX orientation and port wiring not verified: confirm on the bench
const int kShuntTxPin = 5;
// RX/TX orientation and port wiring not verified: confirm on the bench
const int kOrionRxPin = 1;
// RX/TX orientation and port wiring not verified: confirm on the bench
const int kOrionTxPin = 2;

VeDirectSmartShunt shunt;
VeDirectOrionXS    orion;

const uint32_t kStaleMs = 5000;

// Print " label=value", or n/a / stale.
void printReading(const __FlashStringHelper* label, const VeReading& r,
                  float divisor, int decimals, uint32_t maxAgeMs = kStaleMs) {
    Serial.print(label);
    if (!r.valid()) {
        Serial.print(F("n/a"));
    } else if (!r.fresh(maxAgeMs)) {
        Serial.print(F("stale"));
    } else {
        Serial.print(r.value / divisor, decimals);
    }
}

void setup() {
    Serial.begin(115200);
    while (!Serial && millis() < 3000) { /* wait for USB serial, optionally */ }

    Serial1.begin(19200, SERIAL_8N1, kShuntRxPin, kShuntTxPin);
    shunt.attach(Serial1);
    Serial2.begin(19200, SERIAL_8N1, kOrionRxPin, kOrionTxPin);
    orion.attach(Serial2);

    orion.setPolling(VeDirectOrionXS::POLL_STATUS);
}

void loop() {
    shunt.loop();
    orion.loop();

    static unsigned long lastPrint = 0;
    if (millis() - lastPrint >= 1000) {
        lastPrint = millis();

        Serial.print(F("Shunt"));
        printReading(F(" V="), shunt.voltage_mV(), 1000.0f, 2);
        printReading(F(" A="), shunt.current_mA(), 1000.0f, 2);
        printReading(F(" SOC%="), shunt.soc_permille(), 10.0f, 1);

        Serial.print(F(" | Orion"));
        printReading(F(" Vin="), orion.inputVoltage_mV(), 1000.0f, 2);
        printReading(F(" Vout="), orion.outputVoltage_mV(), 1000.0f, 2);
        printReading(F(" Aout="), orion.outputCurrent_mA(), 1000.0f, 2);
        printReading(F(" CS="), orion.chargeState(), 1.0f, 0);
        // Polled values arrive every 5 s; allow a few missed cycles.
        printReading(F(" tempC="), orion.chargerTemperature_centiC(), 100.0f, 2,
                     3 * VeDirectOrionXS::kDefaultPollMs);
        Serial.println();
    }
}
