// VeDirectSmartShunt.h
//
// Read-only access to a Victron SmartShunt over VE.Direct, with unit-named
// accessors that carry validity and age.
//
// Text only: BMV HEX Rev 7 states that Text is sent when no HEX queries are
// sent, so this class never transmits.
//
// SOC, CE and TTG are unavailable until the shunt is synchronised. An
// application must test valid() or fresh() before it uses a value.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#ifndef VEDIRECT_SMARTSHUNT_H
#define VEDIRECT_SMARTSHUNT_H

#include "VeDirectArduino.h"

class VeDirectSmartShunt {
public:
    static const int32_t kTimeToGoInfinite = -1;

    VeDirectSmartShunt();

    // As VeDirectArduino::begin() and attach().
    bool begin(HardwareSerial& serial, unsigned long baud = 19200,
               unsigned long timeoutMs = 3000);
    bool attach(Stream& stream, unsigned long probeTimeoutMs = 0);

    bool loop();                              // true when a valid Text block was parsed
    unsigned long msSinceLastBlock() const;   // any valid block
    uint32_t validBlockCount() const;
    uint32_t invalidBlockCount() const;

    VeReading productId() const;              // PID
    bool      isSmartShunt() const;           // PID valid and a SmartShunt id
    VeReading firmware() const;               // FW, e.g. 413 = v4.13

    VeReading voltage_mV() const;             // V
    VeReading current_mA() const;             // I, + charge, - discharge
    VeReading power_W() const;                // P
    VeReading consumed_mAh() const;           // CE
    VeReading soc_permille() const;           // SOC, 1000 = 100.0 %
    VeReading timeToGo_min() const;           // TTG, kTimeToGoInfinite when not discharging
    bool      timeToGoInfinite() const;       // TTG valid and == -1
    VeReading temperature_C() const;          // T
    VeReading auxVoltage_mV() const;          // VS
    VeReading midVoltage_mV() const;          // VM
    VeReading midDeviation_permille() const;  // DM
    VeReading alarm() const;                  // Alarm, 0 or 1
    VeReading alarmReason() const;            // AR, VeDirectAlarmReason bits
    VeReading monitorMode() const;            // MON

    VeReading deepestDischarge_mAh() const;   // H1
    VeReading lastDischarge_mAh() const;      // H2
    VeReading averageDischarge_mAh() const;   // H3
    VeReading chargeCycles() const;           // H4
    VeReading fullDischarges() const;         // H5
    VeReading cumulativeDrawn_mAh() const;    // H6
    VeReading minVoltage_mV() const;          // H7
    VeReading maxVoltage_mV() const;          // H8
    VeReading secondsSinceFullCharge() const; // H9
    VeReading autoSyncs() const;              // H10
    VeReading lowVoltageAlarms() const;       // H11
    VeReading highVoltageAlarms() const;      // H12
    VeReading minAuxVoltage_mV() const;       // H15
    VeReading maxAuxVoltage_mV() const;       // H16
    VeReading dischargedEnergy_Wh() const;    // H17 x 10
    VeReading chargedEnergy_Wh() const;       // H18 x 10

    VeReading field(VeDirectFieldId id) const;   // wire units
    const VeDirectFields& fields() const;

private:
    VeDirectArduino _link;
};

#endif // VEDIRECT_SMARTSHUNT_H
