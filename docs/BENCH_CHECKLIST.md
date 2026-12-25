# Bench checklist: SmartShunt, Orion XS and StampS3

The SmartShunt and Orion XS support has been tested with synthetic frames only.
Use this checklist to test it on hardware.

**Redact serial numbers before committing results.**

## Results header

| Date | Device and firmware | Library commit |
|---|---|---|
| | | |
| | | |

## SmartShunt

| Step | Action | Expected | Observed | Pass/Fail |
|---|---|---|---|---|
| S1 | Connect and start the `SmartShunt` example | Blocks arrive within 3 s | | |
| S2 | Capture Text for several blocks | Record which labels arrive in which block | | |
| S3 | Read an unsynchronised shunt | SOC, CE and TTG are invalid | | |
| S4 | Synchronise, then compare with VictronConnect | SOC, current sign, power and consumed Ah match | | |
| S5 | Stop discharging | Time-to-go is infinite | | |
| S6 | Change the aux input setting | `T`, `VS`, `VM`, `DM` follow the setting | | |
| S7 | Compare `H1`..`H18` with VictronConnect history | Values match | | |
| S8 | Read `PID` and `FW` | Match the device | | |
| S9 | Run for one hour | Record `invalidBlockCount()` and the largest field age | | |
| S10 | If `invalidBlockCount()` is not 0, capture one rejected block | Name the label that caused it | | |

## Orion XS: read

| Step | Action | Expected | Observed | Pass/Fail |
|---|---|---|---|---|
| R1 | Capture Text | Record the labels present, including whether `MODE` is sent | | |
| R2 | Read `PID` | `0xA3F0` | | |
| R3 | Compare `FWE` with register `0x0102` | Equal | | |
| R4 | Send the App Version command (`:352`) | Record the raw reply | | |
| R5 | Send a frame with a bad checksum | Record the raw reply (nibble 2 expected) | | |
| R6 | Send one HEX request per second for 5 minutes | Record the Text block count | | |

## Orion XS: on/off

| Step | Action | Expected | Observed | Pass/Fail |
|---|---|---|---|---|
| O1 | Switch the charger off | `CS` 0 and `OR` bit `0x4` | | |
| O2 | Switch it on | Charging resumes | | |
| O3 | Capture the raw reply to the `0x0200` write, for off and for on | Reply echoes the value written (4 or 1); command status is OK | | |
| O4 | Power-cycle while off | Record whether it stays off | | |
| O5 | Get register `0x0202` | Record the reply (unknown-id flag expected) | | |

## Orion XS: temporary limit

| Step | Action | Expected | Observed | Pass/Fail |
|---|---|---|---|---|
| L1 | Read the stored limit | Equals VictronConnect | | |
| L2 | Set a 10 A temporary limit | Measured output at or under 10 A; `CS` stays bulk or absorption | | |
| L3 | Capture the raw reply to the `0x2015` write | Reply echoes the value written; state becomes ACTIVE | | |
| L4 | Set a temporary limit above the stored limit (the charger may clamp it) and capture the raw `0x2015` reply | Current does not rise. Record the echoed value: a different value leaves the state PENDING | | |
| L5 | Stop the refresh | Time the return to the stored limit (about 60 s expected) | | |
| L6 | Run 30 minutes at the default refresh | State ACTIVE throughout | | |
| L7 | Release the limit | `0x200E` reads 0, `0xEDE8` reads 0, `0xEDF0` unchanged, error 67 absent | | |

## Orion XS: polling

| Step | Action | Expected | Observed | Pass/Fail |
|---|---|---|---|---|
| P1 | `POLL_ALL` at 1 s for 30 minutes | Record Text block count, `invalidBlockCount()` and `pollFailureCount()` | | |
| P2 | Compare each polled value with VictronConnect or a meter | Values agree | | |
| P3 | Note flagged replies | Record which registers answer with a flag | | |
| P4 | Get `0x2015` with no limit set | Record the raw reply | | |
| P5 | Watch for async (`:A`) frames after HEX traffic | Record whether they start, for which registers, and their flags | | |
| P6 | With a limit active, stop the refresh but keep polling | Time the return to the stored limit (shows whether Get keeps the limit alive) | | |

## StampS3 and StamPLC

| Step | Action | Expected | Observed | Pass/Fail |
|---|---|---|---|---|
| B1 | Check RX/TX orientation on G4/G5 and G1/G2 | Record the working orientation | | |
| B2 | Check Port A pins | Record any I2C pull-ups or shared devices | | |
| B3 | Run three UARTs plus USB debug together | All work | | |
| B4 | Run both devices for 24 hours | No loss of data | | |
