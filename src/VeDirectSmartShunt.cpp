// VeDirectSmartShunt.cpp
//
// Read-only SmartShunt accessors over the VeDirectArduino link.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#include "VeDirectSmartShunt.h"

const int32_t VeDirectSmartShunt::kTimeToGoInfinite;

VeDirectSmartShunt::VeDirectSmartShunt() {}

bool VeDirectSmartShunt::begin(HardwareSerial& serial, unsigned long baud,
                               unsigned long timeoutMs) {
    return _link.begin(serial, baud, timeoutMs);
}

bool VeDirectSmartShunt::attach(Stream& stream, unsigned long probeTimeoutMs) {
    return _link.attach(stream, probeTimeoutMs);
}

bool VeDirectSmartShunt::loop() {
    return _link.loop();
}

unsigned long VeDirectSmartShunt::msSinceLastBlock() const {
    return _link.msSinceLastFrame();
}

uint32_t VeDirectSmartShunt::validBlockCount() const {
    return _link.validBlockCount();
}

uint32_t VeDirectSmartShunt::invalidBlockCount() const {
    return _link.invalidBlockCount();
}

VeReading VeDirectSmartShunt::productId() const {
    return _link.field(VE_FIELD_PID);
}

bool VeDirectSmartShunt::isSmartShunt() const {
    const VeReading pid = productId();
    return pid.valid() && VeDirectProductId::isSmartShunt((uint16_t)pid.value);
}

VeReading VeDirectSmartShunt::firmware() const {
    return _link.field(VE_FIELD_FW);
}

bool VeDirectSmartShunt::timeToGoInfinite() const {
    const VeReading ttg = timeToGo_min();
    return ttg.valid() && ttg.value == kTimeToGoInfinite;
}

VeReading VeDirectSmartShunt::voltage_mV() const {
    return _link.field(VE_FIELD_V);
}

VeReading VeDirectSmartShunt::current_mA() const {
    return _link.field(VE_FIELD_I);
}

VeReading VeDirectSmartShunt::power_W() const {
    return _link.field(VE_FIELD_P);
}

VeReading VeDirectSmartShunt::consumed_mAh() const {
    return _link.field(VE_FIELD_CE);
}

VeReading VeDirectSmartShunt::soc_permille() const {
    return _link.field(VE_FIELD_SOC);
}

VeReading VeDirectSmartShunt::timeToGo_min() const {
    return _link.field(VE_FIELD_TTG);
}

VeReading VeDirectSmartShunt::temperature_C() const {
    return _link.field(VE_FIELD_T);
}

VeReading VeDirectSmartShunt::auxVoltage_mV() const {
    return _link.field(VE_FIELD_VS);
}

VeReading VeDirectSmartShunt::midVoltage_mV() const {
    return _link.field(VE_FIELD_VM);
}

VeReading VeDirectSmartShunt::midDeviation_permille() const {
    return _link.field(VE_FIELD_DM);
}

VeReading VeDirectSmartShunt::alarm() const {
    return _link.field(VE_FIELD_ALARM);
}

VeReading VeDirectSmartShunt::alarmReason() const {
    return _link.field(VE_FIELD_AR);
}

VeReading VeDirectSmartShunt::monitorMode() const {
    return _link.field(VE_FIELD_MON);
}

VeReading VeDirectSmartShunt::deepestDischarge_mAh() const {
    return _link.field(VE_FIELD_H1);
}

VeReading VeDirectSmartShunt::lastDischarge_mAh() const {
    return _link.field(VE_FIELD_H2);
}

VeReading VeDirectSmartShunt::averageDischarge_mAh() const {
    return _link.field(VE_FIELD_H3);
}

VeReading VeDirectSmartShunt::chargeCycles() const {
    return _link.field(VE_FIELD_H4);
}

VeReading VeDirectSmartShunt::fullDischarges() const {
    return _link.field(VE_FIELD_H5);
}

VeReading VeDirectSmartShunt::cumulativeDrawn_mAh() const {
    return _link.field(VE_FIELD_H6);
}

VeReading VeDirectSmartShunt::minVoltage_mV() const {
    return _link.field(VE_FIELD_H7);
}

VeReading VeDirectSmartShunt::maxVoltage_mV() const {
    return _link.field(VE_FIELD_H8);
}

VeReading VeDirectSmartShunt::secondsSinceFullCharge() const {
    return _link.field(VE_FIELD_H9);
}

VeReading VeDirectSmartShunt::autoSyncs() const {
    return _link.field(VE_FIELD_H10);
}

VeReading VeDirectSmartShunt::lowVoltageAlarms() const {
    return _link.field(VE_FIELD_H11);
}

VeReading VeDirectSmartShunt::highVoltageAlarms() const {
    return _link.field(VE_FIELD_H12);
}

VeReading VeDirectSmartShunt::minAuxVoltage_mV() const {
    return _link.field(VE_FIELD_H15);
}

VeReading VeDirectSmartShunt::maxAuxVoltage_mV() const {
    return _link.field(VE_FIELD_H16);
}

VeReading VeDirectSmartShunt::dischargedEnergy_Wh() const {
    return _link.fields().scaled(VE_FIELD_H17, (uint32_t)millis(), 10);
}

VeReading VeDirectSmartShunt::chargedEnergy_Wh() const {
    return _link.fields().scaled(VE_FIELD_H18, (uint32_t)millis(), 10);
}

VeReading VeDirectSmartShunt::field(VeDirectFieldId id) const {
    return _link.field(id);
}

const VeDirectFields& VeDirectSmartShunt::fields() const {
    return _link.fields();
}
