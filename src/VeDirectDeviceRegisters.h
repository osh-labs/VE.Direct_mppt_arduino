// VeDirectDeviceRegisters.h
//
// Named VE.Direct HEX register ids, product ids and Text bit masks for the
// Orion XS and BMV / SmartShunt families. No Arduino dependency (only
// <stdint.h>) so it can be used on a host.
//
// Orion values come from the Orion XS HEX protocol document dated 16-06-2025.
// BMV values come from BMV700 HEX Rev 7 and are not confirmed on a SmartShunt.
// The BMV namespace lists read-only telemetry registers only.
//
// Part of the VeDirect_Arduino library. MIT licensed.

#ifndef VEDIRECT_DEVICE_REGISTERS_H
#define VEDIRECT_DEVICE_REGISTERS_H

#include <stdint.h>

namespace VeDirectProductId {
    constexpr uint16_t BMV_712_SMART      = 0xA381;
    constexpr uint16_t BMV_710H_SMART     = 0xA382;
    constexpr uint16_t BMV_712_SMART_REV2 = 0xA383;

    constexpr uint16_t SMARTSHUNT_500A    = 0xA389;
    constexpr uint16_t SMARTSHUNT_1000A   = 0xA38A;
    constexpr uint16_t SMARTSHUNT_2000A   = 0xA38B;

    constexpr uint16_t ORION_XS_12_12_50A = 0xA3F0;
    constexpr uint16_t ORION_XS_1400      = 0xA3F1;

    inline bool isSmartShunt(uint16_t id) {
        return id == SMARTSHUNT_500A || id == SMARTSHUNT_1000A ||
               id == SMARTSHUNT_2000A;
    }

    inline bool isOrionXS(uint16_t id) {
        return id == ORION_XS_12_12_50A || id == ORION_XS_1400;
    }
}

namespace VeDirectOrionRegisters {
    constexpr uint16_t PRODUCT_ID            = 0x0100;  // un32
    // un32: byte 0 identifier, bytes 1..3 version 0xHHMMLL
    constexpr uint16_t FIRMWARE_VERSION      = 0x0102;
    constexpr uint16_t CAPABILITIES          = 0x0140;  // un32

    // un8: 0 or 4 off, 1 or 3 on. Persistence not documented.
    constexpr uint16_t DEVICE_MODE           = 0x0200;
    constexpr uint16_t DEVICE_STATE          = 0x0201;  // un8
    constexpr uint16_t DEVICE_FUNCTION       = 0x0206;  // un8: 0 charger, 1 PSU
    constexpr uint16_t DEVICE_OFF_REASON     = 0x0207;  // un32 bit mask

    // un16, 0.1 A. Stored in flash. Read only in this library.
    constexpr uint16_t BATTERY_MAX_CURRENT   = 0xEDF0;

    constexpr uint16_t INPUT_VOLTAGE         = 0xEDBB;  // un16, 0.01 V
    constexpr uint16_t INPUT_CURRENT         = 0xEDBD;  // un16, 0.1 A
    constexpr uint16_t INPUT_POWER           = 0xEDBC;  // un32, 0.01 W
    constexpr uint16_t OUTPUT_VOLTAGE        = 0xED8D;  // un16, 0.01 V
    constexpr uint16_t OUTPUT_CURRENT        = 0xED8F;  // un16, 0.1 A
    constexpr uint16_t OUTPUT_POWER          = 0xED8E;  // un32, 0.01 W

    constexpr uint16_t CHARGER_TEMPERATURE   = 0xEDDB;  // sn16, 0.01 deg C
    constexpr uint16_t ERROR_CODE            = 0xEDDA;  // un8

    constexpr uint16_t NETWORK_INFO          = 0x200D;  // un8
    constexpr uint16_t NETWORK_MODE          = 0x200E;  // un8
    constexpr uint16_t NETWORK_STATUS        = 0x200F;  // un8

    // un16, 0.1 A. Volatile, 60 s timeout.
    constexpr uint16_t CHARGE_CURRENT_LIMIT  = 0x2015;

    // Values for NETWORK_MODE.
    constexpr uint8_t NETWORK_MODE_STANDALONE       = 0x00;
    constexpr uint8_t NETWORK_MODE_EXTERNAL_CONTROL = 0x05;
    // Never set this bit: it stores "BMS present" (0xEDE8) in flash.
    constexpr uint8_t NETWORK_MODE_BMS_BIT          = 0x08;

    // Values for DEVICE_MODE.
    constexpr uint8_t DEVICE_MODE_ON  = 1;
    constexpr uint8_t DEVICE_MODE_OFF = 4;
}

namespace VeDirectBmvRegisters {
    constexpr uint16_t MAIN_VOLTAGE = 0xED8D;  // sn16, 0.01 V
    constexpr uint16_t AUX_VOLTAGE  = 0xED7D;  // sn16, 0.01 V
    constexpr uint16_t CURRENT      = 0xED8F;  // sn16, 0.1 A
    constexpr uint16_t CURRENT_FINE = 0xED8C;  // sn32, 0.001 A
    constexpr uint16_t POWER        = 0xED8E;  // sn16, W
    constexpr uint16_t CONSUMED_AH  = 0xEEFF;  // sn32, 0.1 Ah
    constexpr uint16_t SOC          = 0x0FFF;  // un16, 0.01 %
    constexpr uint16_t TTG          = 0x0FFE;  // un16, minutes
    constexpr uint16_t TEMPERATURE  = 0xEDEC;  // un16, 0.01 K
    constexpr uint16_t SYNC_STATE   = 0xEEB6;  // un8
}

// Bits of the Text "OR" (off reason) field.
namespace VeDirectOffReason {
    constexpr uint32_t NO_INPUT_POWER  = 0x1;
    constexpr uint32_t POWER_SWITCH    = 0x2;
    constexpr uint32_t DEVICE_MODE     = 0x4;
    constexpr uint32_t REMOTE_INPUT    = 0x8;
    constexpr uint32_t PROTECTION      = 0x10;
    constexpr uint32_t PAYGO           = 0x20;
    constexpr uint32_t BMS             = 0x40;
    constexpr uint32_t ENGINE_SHUTDOWN = 0x80;
    constexpr uint32_t ANALYSING_INPUT = 0x100;
}

// Bits of the Text "AR" (alarm reason) field.
namespace VeDirectAlarmReason {
    constexpr uint32_t LOW_VOLTAGE          = 1;
    constexpr uint32_t HIGH_VOLTAGE         = 2;
    constexpr uint32_t LOW_SOC              = 4;
    constexpr uint32_t LOW_STARTER_VOLTAGE  = 8;
    constexpr uint32_t HIGH_STARTER_VOLTAGE = 16;
    constexpr uint32_t LOW_TEMPERATURE      = 32;
    constexpr uint32_t HIGH_TEMPERATURE     = 64;
    constexpr uint32_t MID_VOLTAGE          = 128;
}

#endif // VEDIRECT_DEVICE_REGISTERS_H
