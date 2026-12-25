# VeDirect_Arduino

A portable Arduino library for the **Victron Energy VE.Direct** serial protocol,
both the **Text** telemetry protocol and the **HEX** register protocol, for three
device families:

- **MPPT solar charge controllers**: Text telemetry, HEX register read/write,
  load-output control, ping and async notifications (`VeDirectArduino`).
- **SmartShunt battery monitors**: read-only Text telemetry with per-field
  validity and age (`VeDirectSmartShunt`).
- **Orion XS DC-DC chargers**: Text telemetry, charger on/off, a temporary
  charge-current limit and optional HEX polling (`VeDirectOrionXS`).
- **Portable:** `begin()` takes any `HardwareSerial`; `attach()` takes any
  `Stream`. No RTOS, no heap, no dynamic allocation in the hot path. Primary
  target: **STM32L4 (Blues Swan)**; compile-checked for STM32 and ESP32.

> Status: `v0.1.0` draft.
> - **MPPT:** the register map has been verified against Victron's official
>   *VE.Direct Protocol* document (Rev 18), but on-hardware validation against a
>   real MPPT 75/15 is still pending (see [Testing](#testing)).
> - **SmartShunt:** implemented from Victron documents; tested with synthetic frames only; not hardware-validated.
> - **Orion XS:** implemented from Victron documents; tested with synthetic frames only; not hardware-validated.

## Contents

- [Supported hardware](#supported-hardware)
- [Wiring](#wiring)
- [Installation](#installation)
- [Quick start](#quick-start)
- [API overview](#api-overview)
- [Field validity and age](#field-validity-and-age)
- [Multi-block Text](#multi-block-text)
- [Units](#units)
- [HEX requests and Text behavior](#hex-requests-and-text-behavior)
- [Orion XS control](#orion-xs-control)
- [UART and pins](#uart-and-pins)
- [Isolation](#isolation)
- [Register map](#register-map)
- [Protocol notes](#protocol-notes--corrections)
- [Examples](#examples)
- [Testing](#testing)
- [License](#license)

## Supported hardware

| Device | Status |
|---|---|
| Victron BlueSolar / SmartSolar MPPT **75/15** | Primary target (bench test pending) |
| MPPT 75/10, 100/15, 100/20 (models **with a load output**) | Expected-compatible |
| Larger MPPTs **without** a load output | Text + HEX work; `setLoadOutput()` is a no-op / unsupported (see [Load control](#load-output-control)) |
| SmartShunt 500 A (PID `0xA389`), 1000 A (`0xA38A`), 2000 A (`0xA38B`) | Implemented from Victron documents; tested with synthetic frames only; not hardware-validated |
| Orion XS 12/12-50A (PID `0xA3F0`) | Implemented from Victron documents; tested with synthetic frames only; not hardware-validated |
| Orion XS 1400 (PID `0xA3F1`) | Accepted by `isOrionXS()` but untested |

### VE.Direct electrical interface

| Parameter | Value |
|---|---|
| Baud rate | 19200 |
| Format | 8N1 |
| Logic levels | 3.3 V TTL (no level shifting to a 3.3 V MCU) |
| Connector | Victron VE.Direct 4-pin JST-PH |

## Wiring

Only pins 1–3 are used. **Do not** connect pin 4 (+5 V) to MCU logic.

| VE.Direct pin | Signal | Connect to |
|---|---|---|
| 1 | GND | MCU GND |
| 2 | TX (controller → MCU) | MCU UART **RX** |
| 3 | RX (MCU → controller) | MCU UART **TX** |
| 4 | +5 V | leave disconnected |

On the Blues Swan the VE.Direct port is `Serial1`. Adjust the `HardwareSerial`
instance in your sketch to match your board.

**Adafruit Feather ESP32 V2:** the labeled `RX`/`TX` header pins are GPIO7/GPIO8,
mapped to `Serial1` by the board's pin definitions, and are physically separate
from the USB debug UART (`Serial`). `Serial1.begin(19200)` uses these pins by
default on this board, so `vedirect.begin(Serial1, ...)` works with no extra pin
configuration:

| VE.Direct pin | Signal | Feather V2 pin |
|---|---|---|
| 1 | GND | GND |
| 2 | TX | `RX` (GPIO7) |
| 3 | RX | `TX` (GPIO8) |
| 4 | +5 V | leave disconnected |

## Installation

### PlatformIO

```ini
lib_deps =
    https://github.com/osh-labs/VE.Direct_mppt_arduino.git
```

Pinned to a released version (recommended once a tag exists):

```ini
lib_deps =
    https://github.com/osh-labs/VE.Direct_mppt_arduino.git#v0.1.0
```

Once published to the PlatformIO Registry:

```ini
lib_deps =
    VeDirect_Arduino @ ^0.1.0
```

### Arduino IDE

Download the repository as a ZIP and use *Sketch → Include Library → Add .ZIP
Library…*, or clone it into your `libraries/` folder.

## Quick start

### MPPT

```cpp
#include <VeDirectArduino.h>

VeDirectArduino vedirect;

void setup() {
    Serial.begin(115200);
    if (!vedirect.begin(Serial1, 19200, 3000)) {
        Serial.println("VE.Direct: no controller detected");
    }
}

void loop() {
    if (vedirect.loop()) {                 // true once per valid Text frame
        const VeDirectData& d = vedirect.data();
        Serial.print("Batt "); Serial.print(d.battV_mV / 1000.0f, 3);
        Serial.print(" V  Panel "); Serial.print(d.panelW);
        Serial.print(" W  CS "); Serial.println(d.chargeState);
    }
}
```

Force the load output off, then back to automatic:

```cpp
vedirect.setLoadOutput(VeDirectArduino::LOAD_OFF);
vedirect.setLoadOutput(VeDirectArduino::LOAD_AUTO);
```

### SmartShunt

```cpp
#include <VeDirectSmartShunt.h>

VeDirectSmartShunt shunt;

void setup() {
    Serial.begin(115200);
    shunt.begin(Serial1);
}

void loop() {
    if (shunt.loop()) {
        VeReading soc = shunt.soc_permille();
        if (soc.fresh(5000)) {                 // valid and at most 5 s old
            Serial.println(soc.value / 10.0f, 1);
        } else {
            Serial.println("SOC n/a");         // never treat this as 0 %
        }
    }
}
```

The class is read-only and never transmits. `SOC`, consumed Ah and time-to-go
are unavailable until the shunt is synchronised. `isSmartShunt()` tests the
stored `PID`, so after a new `begin()` / `attach()` it can stay true from the old
device until a new `PID` arrives; check `productId().fresh(...)` if the cable may
have moved.

### Orion XS

```cpp
#include <VeDirectOrionXS.h>

VeDirectOrionXS orion;

void setup() {
    Serial.begin(115200);
    orion.begin(Serial1);
}

void loop() {
    if (orion.loop()) {                        // also refreshes a temporary limit
        VeReading out = orion.outputCurrent_mA();
        if (out.fresh(5000)) {
            Serial.println(out.value);
        }
    }
}
```

See [Orion XS control](#orion-xs-control) before writing anything to the charger.

## API overview

Each device class has its own header: `VeDirectArduino.h`,
`VeDirectSmartShunt.h` and `VeDirectOrionXS.h`. The list below is
`VeDirectArduino`, the MPPT interface and shared link.

### Lifecycle
- `bool begin(HardwareSerial& serial, unsigned long baud = 19200, unsigned long timeoutMs = 3000)`
  — starts the port and probes for a valid Text frame; returns `true` if the
  controller is present.
- `bool attach(Stream& stream, unsigned long probeTimeoutMs = 0)` — use a
  stream the sketch has already started (see [UART and pins](#uart-and-pins)).
- `bool loop()` — call every iteration; non-blocking; returns `true` when a
  complete, checksum-valid Text frame was parsed.

### Text telemetry
- `const VeDirectData& data()` — latest parsed values (see below).
- `bool lastFrameValid()` — did the last completed frame pass checksum?
- `unsigned long msSinceLastFrame()` — staleness watchdog (`ULONG_MAX` if none).

- `VeReading field(VeDirectFieldId id)`, `const VeDirectFields& fields()` —
  every known label with its own state and age.
- `validBlockCount()`, `invalidBlockCount()` — blocks accepted and rejected.

### HEX — non-blocking
- `hexRequestGet(reg)`, `hexRequestSet(reg, value, valueLen)`,
  `hexRequestStatus()`, `hexRequestBusy()`, `hexRequestRegister()`,
  `hexRequestValue()`, `hexRequestFlags()`.

### HEX — generic
- `bool hexGet(uint16_t reg, uint32_t* valueOut, unsigned long timeoutMs = 500)`
- `bool hexSet(uint16_t reg, uint32_t value, uint8_t valueLen = 1, unsigned long timeoutMs = 500)`
- `bool hexPing(unsigned long timeoutMs = 500)`

Blocking calls pump the receiver while waiting and retry once on timeout.

### HEX — async notifications
- `void onAsync(VeDirectAsyncCallback cb, void* ctx = nullptr)` — callback model.
- `bool asyncPending()` / `bool popAsync(uint16_t* reg, uint32_t* value)` — poll
  model (fixed queue, depth 4 by default, overridable via
  `VEDIRECT_ASYNC_QUEUE_DEPTH`). When a callback is registered, notifications are
  delivered to it and **not** queued.

### HEX — convenience
- `getProductId()`, `getFirmwareVersion()`, `getFirmwareVersion24()`
- `setLoadOutput(LoadMode)`, `getLoadOutput(LoadMode*)`
- `setChargeCurrentLimit(mA)` / `getChargeCurrentLimit(mA*)`
- `setAbsorptionVoltage(mV)` / `getAbsorptionVoltage(mV*)`
- `setFloatVoltage(mV)` / `getFloatVoltage(mV*)`
- `setEqualisationVoltage(mV)` / `getEqualisationVoltage(mV*)`

Voltages are exchanged in **mV**, currents in **mA**; the library converts
to/from the controller's `0.01 V` / `0.1 A` register units.

### `VeDirectData` fields

| Field | Unit | Text label |
|---|---|---|
| `battV_mV` | mV | `V` |
| `battI_mA` | mA (+charge / −discharge) | `I` |
| `panelV_mV` | mV | `VPV` |
| `panelW` | W | `PPV` |
| `loadI_mA` | mA | `IL` |
| `loadOn` | bool | `LOAD` |
| `chargeState` | enum (`ChargeState`) | `CS` |
| `mpptMode` | 0/1/2 | `MPPT` |
| `errorCode` | enum | `ERR` |
| `yieldTodayWh` | Wh | `H20` |
| `yieldYesterdayWh` | Wh | `H22` |
| `daySequence` | — | `HSDS` |

> **State of charge (SOC)** is not provided — the MPPT does not report it over
> VE.Direct Text. Derive it from `battV_mV` for your battery chemistry, or use a
> connected BMV battery monitor.

## Field validity and age

Every field read through the device classes (and `field()`) is a `VeReading`:
`value`, `state` and `ageMs`. There are three states:

| State | Meaning |
|---|---|
| `VE_STATE_NEVER` | the label has not been received |
| `VE_STATE_VALID` | the last received value was well-formed |
| `VE_STATE_UNAVAILABLE` | the device sent `---` or text that is not a value |

`value` is 0 unless the state is valid, so **never treat an invalid reading as
0**. Test `valid()`, or `fresh(maxAgeMs)` (valid and no older than `maxAgeMs`).

- `---` makes that one field unavailable and keeps the rest of the block.
- Any other malformed value of a decimal field rejects the whole block, as a bad
  checksum does; it is counted in `invalidBlockCount()`.
- `LOAD`, `Alarm`, `Relay`, `OR`, `PID`, `FW` and `FWE` are not decimal fields:
  unreadable text marks only that field unavailable.
- Time-to-go (`TTG`) is -1 (`VeDirectSmartShunt::kTimeToGoInfinite`) when the
  battery is not discharging; see `timeToGoInfinite()`.

## Multi-block Text

Some devices split their fields over several Text blocks. Valid blocks are
merged into one field store.

**Behavior change for `data()`:** blocks are merged, so a field that stops
arriving keeps its last value in `data()`. A `---` value, or a `LOAD` value
other than `ON` / `OFF`, also leaves the earlier `data()` value in place (for
`LOAD`, the previous `loadOn`). Use `field(id)` for state and age.

An unterminated HEX frame just before a block's `Checksum` line may cost the
following block as well as that one. This is possible but untested.

## Units

Accessors return `VeReading`. `field(id)` returns the wire unit.

### SmartShunt (`VeDirectSmartShunt`)

| Label | Wire unit | Accessor | Accessor unit |
|---|---|---|---|
| `PID` | hex id | `productId()` | id |
| `FW` | number | `firmware()` | 413 = v4.13 |
| `V` | mV | `voltage_mV()` | mV |
| `I` | mA | `current_mA()` | mA (+charge / -discharge) |
| `P` | W | `power_W()` | W |
| `CE` | mAh | `consumed_mAh()` | mAh |
| `SOC` | per mille | `soc_permille()` | per mille (1000 = 100.0 %) |
| `TTG` | minutes | `timeToGo_min()` | minutes, -1 = infinite |
| `T` | deg C | `temperature_C()` | deg C |
| `VS` | mV | `auxVoltage_mV()` | mV |
| `VM` | mV | `midVoltage_mV()` | mV |
| `DM` | per mille | `midDeviation_permille()` | per mille |
| `Alarm` | ON / OFF | `alarm()` | 0 or 1 |
| `AR` | bit mask | `alarmReason()` | `VeDirectAlarmReason` bits |
| `MON` | code | `monitorMode()` | code |
| `H1` | mAh | `deepestDischarge_mAh()` | mAh |
| `H2` | mAh | `lastDischarge_mAh()` | mAh |
| `H3` | mAh | `averageDischarge_mAh()` | mAh |
| `H4` | count | `chargeCycles()` | count |
| `H5` | count | `fullDischarges()` | count |
| `H6` | mAh | `cumulativeDrawn_mAh()` | mAh |
| `H7` | mV | `minVoltage_mV()` | mV |
| `H8` | mV | `maxVoltage_mV()` | mV |
| `H9` | s | `secondsSinceFullCharge()` | s |
| `H10` | count | `autoSyncs()` | count |
| `H11` | count | `lowVoltageAlarms()` | count |
| `H12` | count | `highVoltageAlarms()` | count |
| `H15` | mV | `minAuxVoltage_mV()` | mV |
| `H16` | mV | `maxAuxVoltage_mV()` | mV |
| `H17` | 0.01 kWh | `dischargedEnergy_Wh()` | Wh |
| `H18` | 0.01 kWh | `chargedEnergy_Wh()` | Wh |

The HEX SOC register `0x0FFF` (`VeDirectBmvRegisters::SOC`) uses 0.01 %, not per
mille. That comes from the BMV document and is not confirmed on a SmartShunt.

### Orion XS (`VeDirectOrionXS`), Text

| Label | Wire unit | Accessor | Accessor unit |
|---|---|---|---|
| `PID` | hex id | `productId()` | id |
| `FWE` | hex | `firmwareVersion24()` | `0xHHMMLL` |
| `V` | mV | `outputVoltage_mV()` | mV |
| `I` | mA | `outputCurrent_mA()` | mA |
| `P` | W | `outputPower_W()` | W |
| `DC_IN_V` | 0.01 V | `inputVoltage_mV()` | mV |
| `DC_IN_I` | 0.1 A | `inputCurrent_mA()` | mA |
| `DC_IN_P` | W | `inputPower_W()` | W |
| `CS` | code | `chargeState()` | `VeDirectArduino::ChargeState` |
| `OR` | hex bit mask | `offReason()` | `VeDirectOffReason` bits |
| `ERR` | code | `errorCode()` | code |
| `MODE` | code | `deviceMode()` | code (may never be sent) |

## HEX requests and Text behavior

The non-blocking request sends one Get or Set and returns at once; `loop()`
resolves it. One request can be in flight, and there is no retry.

```cpp
if (!vedirect.hexRequestBusy()) {
    vedirect.hexRequestGet(VeDirectRegisters::DEVICE_STATE);
}

// on later passes of loop()
vedirect.loop();
if (vedirect.hexRequestStatus() == VeDirectArduino::HEX_REQ_OK) {
    uint32_t state = vedirect.hexRequestValue();
}
```

The blocking calls (`hexGet`, `hexSet`, `hexPing` and the convenience methods)
wait for up to two timeouts (one retry), 1 s with the default 500 ms.
`setCharger()` does two writes, so it can wait for up to four timeouts (2 s).
All of them return `false` without transmitting while a non-blocking request is
pending.

Text behavior under HEX traffic differs by device:

- **Orion XS** always sends Text.
- **BMV-class devices and MPPT firmware below 1.53** pause Text while HEX queries
  arrive. This is why the SmartShunt class sends nothing.

## Orion XS control

### Product-ID write gate

Nothing is written, including poll requests, until a `PID` of an Orion XS has
been received **since the last `begin()` / `attach()`**. An earlier `PID` does not
count. `writesAllowed()` shows the state. `requireProductMatch(false)` turns the
gate off.

### On / off

`requestChargerEnabled(bool)` writes register `0x0200` only (1 = on, 4 = off),
once, without retry; see `chargerCommandStatus()`. Whether the setting persists
is not documented, so call it on a state change only, not from a control loop.

Read the firmware version from `FWE` (`firmwareVersion24()`) or register
`0x0102` (`readFirmwareVersion()`), not with `getFirmwareVersion()`.
`setCharger()` and `setChargeCurrentLimit()` are MPPT methods and must not be
used for dynamic control of an Orion XS: register `0xEDF0` is stored in flash.

### Temporary current limit

```cpp
orion.setTemporaryCurrentLimit(10000);   // 10 A, rounded down to 0.1 A
// ... orion.loop() on every pass ...
orion.clearTemporaryCurrentLimit();
```

> **The temporary limit is not a safety function. The supply is protected by the
> stored limit set in VictronConnect.**

- The library writes register `0x200E` = `0x05`, then `0x2015`.
- It refreshes both every 15 s (`setLimitRefreshInterval()`, 5 to 30 s), only
  while `loop()` is called. The charger drops the limit 60 s after the last
  refresh.
- The effective limit is the lower of `0x2015` and the stored limit `0xEDF0`.
- Bit 3 of `0x200E` is never set: it stores "BMS present" (`0xEDE8`) in flash.
- The product-ID gate applies. Without it a requested limit is not sent.
- A write is confirmed only if the reply carries the value that was written. A
  charger that clamps the value, or does not echo it, is not confirmed: a new limit
  stays `LIMIT_PENDING` (retried every 2 s). This is not checked on hardware.

| `limitState()` | Meaning |
|---|---|
| `LIMIT_INACTIVE` | no limit requested |
| `LIMIT_PENDING` | requested; not yet confirmed |
| `LIMIT_ACTIVE` | confirmed less than 55 s ago |
| `LIMIT_LOST` | was active, now not confirmed; assume the stored limit applies |
| `LIMIT_RELEASING` | clear requested; waiting for release or the 60 s timeout |

### HEX polling

Polling is off by default. `setPolling(items, intervalMs)` reads the chosen
registers once per interval (default 5 s, 1 to 60 s). Item groups:
`POLL_STATUS`, `POLL_TELEMETRY`, `POLL_LIMIT_CHECK`, `POLL_ALL`.

| Item | Register | Unit | Accessor |
|---|---|---|---|
| `POLL_CHARGER_TEMPERATURE` | `0xEDDB` | 0.01 deg C, signed | `chargerTemperature_centiC()` |
| `POLL_DEVICE_MODE` | `0x0200` | code | `polledDeviceMode()` |
| `POLL_OFF_REASON` | `0x0207` | bit mask | `polledOffReason()` |
| `POLL_DEVICE_STATE` | `0x0201` | code | `polled()` |
| `POLL_ERROR_CODE` | `0xEDDA` | code | `polled()` |
| `POLL_INPUT_VOLTAGE` | `0xEDBB` | mV | `polled()` |
| `POLL_INPUT_CURRENT` | `0xEDBD` | mA | `polled()` |
| `POLL_INPUT_POWER` | `0xEDBC` | mW | `polled()` |
| `POLL_OUTPUT_VOLTAGE` | `0xED8D` | mV | `polled()` |
| `POLL_OUTPUT_CURRENT` | `0xED8F` | mA | `polled()` |
| `POLL_OUTPUT_POWER` | `0xED8E` | mW | `polled()` |
| `POLL_STORED_LIMIT` | `0xEDF0` | mA | `storedCurrentLimit_mA()` |
| `POLL_NETWORK_MODE` | `0x200E` | code | `networkMode()` |
| `POLL_ACTIVE_LIMIT` | `0x2015` | mA | `activeCurrentLimit_mA()` |

- Values are `VeReading`s with state and age. A flagged Get reply marks the value
  unavailable; a refused or timed-out one is counted in `pollFailureCount()`.
- Async (`:A`) frames also fill these values, even with polling off. An async
  frame with nonzero flags is still stored as valid.
- Polling sends Get only, has the lowest priority, needs the product-ID gate, and
  stops while a limit is being released.
- It is not documented whether Get requests restart the charger's 60 s limit
  timeout. So `LIMIT_LOST` means "not confirmed", and `POLL_LIMIT_CHECK` gives
  the charger's own view.

The SmartShunt class has no polling, because HEX queries pause Text on BMV-class
devices.

## UART and pins

`begin()` calls `serial.begin(baud)`. `attach(Stream&)` uses a port the sketch
has already started. On ESP32 with custom pins:

```cpp
Serial1.begin(19200, SERIAL_8N1, rx, tx);
shunt.attach(Serial1);
```

arduino-esp32 2.0.17, and the core in PlatformIO `espressif32` 9.0.0, keep
earlier pins on `begin(baud)` (from reading the source). Other core versions are
not verified, so `attach()` is the recommended path for custom pins.

The M5Stack StampS3 board ID is `m5stack-stamps3`. Add
`-DARDUINO_USB_CDC_ON_BOOT=1` to `build_flags` for debug output on USB.

## Isolation

The library has no electrical role. When one controller connects to more than one
Victron device, we recommend one galvanic isolator per VE.Direct link. This is a
recommendation; confirm it with the Victron manuals.

## Register map

The table below is the MPPT map. Orion XS and BMV names are in
`VeDirectDeviceRegisters.h`.

All addresses live in the `VeDirectRegisters` namespace — always use the names,
never raw hex. Every address was verified against Victron *VE.Direct Protocol*
Rev 18.

| Name | Address | Type / scale |
|---|---|---|
| `PRODUCT_ID` | `0x0100` | un32 (prefer `getProductId()`) |
| `SERIAL_NUMBER` | `0x010A` | string |
| `DEVICE_STATE` / `CHARGE_STATE` | `0x0201` | un8 enum |
| `ABSORPTION_VOLTAGE` | `0xEDF7` | un16, 0.01 V |
| `FLOAT_VOLTAGE` | `0xEDF6` | un16, 0.01 V |
| `EQUALISATION_VOLTAGE` | `0xEDF4` | un16, 0.01 V |
| `MAX_ABSORPTION_TIME` | `0xEDFB` | un16, 0.01 h |
| `MAX_CHARGE_CURRENT` | `0xEDF0` | un16, 0.1 A |
| `LOAD_OUTPUT_CONTROL` | `0xEDAB` | un8 enum |
| `LOAD_OUTPUT_STATE` | `0xEDA8` | un8 (0/1, read-only) |
| `LOAD_OUTPUT_CURRENT` | `0xEDAD` | un16, 0.1 A |
| `BATTERY_VOLTAGE` | `0xEDD5` | un16, 0.01 V |
| `BATTERY_CURRENT` | `0xEDD7` | un16, 0.1 A (charger output = battery + load) |
| `PANEL_VOLTAGE` | `0xEDBB` | un16, 0.01 V |
| `PANEL_POWER` | `0xEDBC` | un32, 0.01 W |
| `ERROR_CODE` | `0xEDDA` | un8 enum |
| `YIELD_TOTAL` | `0xEDDD` | un32, 0.01 kWh |
| `YIELD_TODAY` | `0xEDD3` | un16, 0.01 kWh |
| `YIELD_YESTERDAY` | `0xEDD1` | un16, 0.01 kWh |
| `MAX_POWER_TODAY` | `0xEDD2` | un16, 1 W |
| `MAX_POWER_YESTERDAY` | `0xEDD0` | un16, 1 W |

> **WARNING — non-volatile settings:** the charger *setting* registers
> (absorption/float/equalisation/current) are stored in flash. Do **not** write
> them from a control loop; repeated writes wear out the memory. Voltage writes
> also require the battery type (`0xEDF1`) to be set to user-defined (`0xFF`),
> otherwise the controller rejects them with error 119.

## Protocol notes / corrections

This library corrects several details that were wrong in the original library
spec draft. If you are cross-referencing that draft, note:

### Load output control
The control register is **`0xEDAB`**, *not* `0xEDA8` (which is the read-only
on/off *state*). The `LoadMode` enum therefore uses the controller's real
encoding:

| `LoadMode` | Value | Meaning |
|---|---|---|
| `LOAD_OFF` | 0 | forced off |
| `LOAD_AUTO` | 1 | automatic / BatteryLife (default) |
| `LOAD_ON` | 4 | forced on (no low-voltage disconnect guard) |
| `LOAD_ALT1/ALT2/USER1/USER2/AES` | 2/3/5/6/7 | additional modes |

Load output exists **only on 10 A/15 A/20 A models**. On larger models without a
load output there is no `0xEDAB`; some offer a "virtual load output" driven from
the VE.Direct TX pin instead. Check the capabilities register (`0x0140`, bit 0)
before assuming load control works.

### HEX wire format
- Command nibbles: **Get = 7, Set = 8, Async = 0xA, Ping = 1** (ping reply = 5).
- Frame: `:<cmd><payload…><checksum>\n`, ASCII hex, multi-byte values
  little-endian.
- Checksum: `(cmd + Σ payload bytes + checksum) & 0xFF == 0x55`.
- Text and HEX frames share one UART; the parser demultiplexes them
  byte-by-byte, so HEX responses/async frames interleaved with Text telemetry
  are handled without corruption.

## Examples

| Example | Shows |
|---|---|
| `BasicTelemetry` | Parse and print every Text field |
| `LoadControl` | Toggle the load output via `setLoadOutput()` |
| `RegisterAccess` | Generic `hexGet`/`hexSet` with named registers |
| `AsyncNotifications` | Register an async callback; log charge-state changes |
| `SmartShunt` | Print SmartShunt readings and history with validity and age |
| `OrionXS` | Orion XS telemetry, on/off, temporary limit and polling from a serial console |
| `DualStampS3` | SmartShunt and Orion XS together on one M5Stack StampS3 |

## Testing

Host-side unit tests (no hardware) cover the Text parser (multi-block merge,
`---`, negative values, bad checksums, HEX interleaved with Text), the HEX
builder/decoder, async queue and timeout/retry, the SmartShunt and Orion XS
classes, limit refresh and expiry, and HEX polling. All test frames are
synthetic:

```sh
pio test -e native
```

Examples are compile-checked in CI on four boards (`blues_swan_r5`,
`adafruit_feather_esp32_v2`, `esp32dev`, `m5stack-stamps3`); `DualStampS3` is
built for the StampS3 only. See `.github/workflows/ci.yml`.

The SmartShunt, Orion XS and StampS3 bench checks are in
[`docs/BENCH_CHECKLIST.md`](docs/BENCH_CHECKLIST.md).

The bench-test plan against a real MPPT 75/15 (register values, load switching,
async transitions) is documented in `VeDirect_Arduino_Spec.md` §8.4.

### Flashing an example to real hardware

Each example has a standalone companion PlatformIO project under `bench/` that
depends on this library via a relative symlink, so edits to `src/` take effect
immediately without reinstalling anything:

| Example | Companion project |
|---|---|
| `BasicTelemetry` | `bench/feather_v2_basic` |
| `LoadControl` | `bench/feather_v2_loadcontrol` |
| `RegisterAccess` | `bench/feather_v2_registers` |
| `AsyncNotifications` | `bench/feather_v2_async` |
| `DualStampS3` | `bench/stamps3_dual` |

```sh
cd bench/feather_v2_basic
pio run -t upload -t monitor
```

The `feather_v2_*` projects target `adafruit_feather_esp32_v2`;
`stamps3_dual` targets `m5stack-stamps3`. To bench-test a different board,
copy one of these folders and change the `board =` line in its
`platformio.ini` (find the exact ID with `pio boards | grep -i <name>`).

## License

MIT — see [LICENSE](LICENSE). No attribution required for end products.
