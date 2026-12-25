# PLAN: SmartShunt and Orion XS support

Plan path: `docs/plans/smartshunt-orion-xs/PLAN.md`
Integration branch: `claude/eager-euler-tk8e57`. Base: `main` at `0d0093d` (rebased 2026-12-25).
Date: 2026-12-25. Revision 3. Author: planner. Status: design approved by the user on 2026-12-25 (D1 to D14). Ready for the orchestrator.

Revision history: 1 initial plan. 2 adds Orion XS HEX polling (S7). 3 rebases on `main` `0d0093d` and aligns S1 with the malformed-value rule merged there (see D2).

## 1. Bottom line

The library gains a per-field data store with validity and age, a multi-block Text parser, a non-blocking HEX request path, and two device classes: `VeDirectSmartShunt` (Text only, no writes) and `VeDirectOrionXS` (telemetry, on/off, temporary current limit, optional HEX polling). The existing `VeDirectArduino` API, examples, and tests stay valid. The work is 9 slices in 5 waves.

Nothing in this plan is hardware-validated for the SmartShunt or the Orion XS. All test frames are synthetic. The user runs `docs/BENCH_CHECKLIST.md` when the devices arrive.

### Sources read

| Document | Revision used |
|---|---|
| VE.Direct Protocol (Text) | 3.34, 14 April 2025 |
| Orion XS HEX protocol | initial version, 16-06-2025 |
| BMV700 Series HEX Protocol | Rev 7, 01-07-2021 |
| BlueSolar and SmartSolar MPPT HEX protocol | Rev 18 |
| arduino-esp32 `HardwareSerial.cpp` | tag 2.0.17, and the core shipped with PlatformIO `espressif32` 9.0.0 |
| `osh-labs/trailer-monitor` `docs/VISION.md` | 2026-12-25 |

### Findings against the task prompt

| Gap | Finding in source at `0d0093d` and in the documents |
|---|---|
| 1 Multi-block data lost | Confirmed. `VeDirectTextParser.cpp` copies a fresh `_scratch` over `_data` on every valid block. |
| 2 `---` parses as 0 | Changed on `main` by PR #10 (`c823c7f`): a malformed numeric value now rejects the whole block. `---` therefore no longer reads as 0, but one `SOC ---` discards the voltage and current in the same block. No field has a validity state or an age. |
| 3, 4 Missing fields | Confirmed. Only 12 MPPT labels are mapped. |
| 5 Units | Confirmed against Text 3.34 Table I. SOC and DM are in per mille. |
| 6 Firmware version | Confirmed. The Orion answers App Version with `Unknown`; the library waits for `Done`, so it blocks for two timeouts and fails. |
| 7 `setCharger()` | Confirmed. The Orion document has no register 0x0202. |
| 8 `setChargeCurrentLimit()` | Confirmed. It writes 0xEDF0. |
| 9 Blocking HEX | Confirmed. `_attempt()` loops on `millis()` and calls `flush()`. |
| 10 HEX discards Text blocks | Already fixed on `main` (commit `4dcb143`, after the reviewed `fadcc4e`). The parser resumes the Text block after the HEX frame. Tests exist. This plan adds merge-level and device-level tests only. |
| 11 UART pins | In arduino-esp32 2.0.17 and in the core shipped with PlatformIO `espressif32` 9.0.0 (source read), `begin(baud)` keeps pins set by an earlier `begin(baud, config, rx, tx)` or `setPins()`. Other core versions are not verified. The plan adds `attach(Stream&)`, which never calls `begin()`. |

Differences between the documents and the prompt:

1. The Orion XS reports a bad-checksum frame with response nibble 2 (`:2AAAAFF`). MPPTs use nibble 4. The library handles only 4 today.
2. The Orion document's App Version example reply `:30300F4` does not satisfy the HEX checksum (`:303004F` does). It is treated as a document typo. Tests use `:303004F`. The bench checklist captures the real reply.
3. BMV HEX Rev 7 section 2 says Text is sent "when no VE.Direct queries are sent". HEX polling can therefore pause Text on a BMV-class device. `VeDirectSmartShunt` sends nothing. The Orion document says Text is always sent.
4. Text 3.34 marks MODE for the Orion XS in Table I, but the 3.33 change note omits it. The parser accepts MODE; the Orion class treats it as optional.
5. Board ID for the M5Stack StampS3: `m5stack-stamps3` (confirmed with `pio boards` and by a successful `pio ci` build).

## 2. Design (for approval)

### 2.1 Layers

| Layer | File | Role |
|---|---|---|
| Field store | `src/VeDirectFields.*` (new) | One slot per Text label: value in wire units, state, timestamp |
| Text parser | `src/VeDirectTextParser.*` | Fills the store. Merges per block. Bad checksum changes nothing |
| Link | `src/VeDirectArduino.*` | Text and HEX on one stream. Existing API, plus `attach()`, `fields()`, non-blocking HEX requests |
| Device | `src/VeDirectSmartShunt.*`, `src/VeDirectOrionXS.*` (new) | Typed, unit-named accessors. Orion control and optional HEX polling. Each owns a private link |

### 2.2 Decisions

| ID | Decision | Reason |
|---|---|---|
| D1 | Device classes wrap a private `VeDirectArduino`. They do not inherit from it | The SmartShunt class can then expose no HEX method at all |
| D2 | Every field has a state: never, valid, unavailable. `---` gives unavailable with value 0, and the rest of the block is kept. Any other malformed decimal value rejects the whole block, as `main` does since PR #10. Accessors return `VeReading {value, state, ageMs}` | An application cannot read 0 % SOC without also seeing `valid() == false`. Amended in revision 3: the approved text made all malformed text "unavailable"; the tests merged on `main` require block rejection, and rule C4 keeps them |
| D3 | A valid block updates only the fields it carries. Behavior change for `data()`: a field that stops arriving keeps its last value | Required for multi-block devices. Per-field age shows staleness |
| D4 | The store keeps wire units. Device accessors convert and name the unit (`_mV`, `_mA`, `_W`, `_Wh`, `_permille`) | One place per conversion |
| D5 | Non-blocking HEX: one request in flight, resolved by `loop()`, no `flush()`, no automatic retry. Blocking calls stay and return false while a request is pending | Trailer firmware needs a non-blocking path; MPPT users keep the old one |
| D6 | Orion on/off writes only 0x0200: 1 = on, 4 = off. One write per call. No repeat, no retry | Persistence of 0x0200 is unknown |
| D7 | Temporary limit: write 0x200E = 0x05, then 0x2015, every 15 s (settable 5 to 30 s). State becomes LOST 55 s after the last confirmed pair. Release writes 0x200E = 0x00 until confirmed, for at most 60 s | Victron times out at 60 s |
| D8 | The Orion class has no generic HEX write, no 0xEDF0 write, and no way to pass a network-mode value. A `static_assert` checks bit 3 is clear | Bit 3 stores "BMS present" in flash |
| D9 | Orion writes are sent only after a Text block has shown PID 0xA3F0 or 0xA3F1. Can be turned off | Protects against swapped cables |
| D10 | `setChargeCurrentLimit()` and `setCharger()` stay unchanged, with stronger comments | API compatibility |
| D11 | No version bump, tag, release, or PR in this plan | User instruction |
| D12 | `src/` stays C++11-compatible, heap-free, RTOS-free | Portability rule of the library |
| D13 | Orion XS HEX polling is opt-in (off by default). It sends Get requests only, at the lowest priority, behind the product-ID gate, and stops while a limit is being released. Polled values carry state and age like Text fields | Text stays the primary source. It is not documented whether Get traffic restarts the 60 s limit timeout |
| D14 | The SmartShunt class still sends nothing, with polling included for the Orion only | BMV HEX Rev 7: HEX queries pause Text |

RAM cost per instance: about 0.9 kB (53 slots, 9 bytes each, plus a 32-entry block buffer). The Orion class adds about 0.15 kB for 14 polled slots.

### 2.3 What the temporary limit is not

The temporary limit can only lower current below the stored limit (0xEDF0). It is lost after 60 s without refresh, at controller reset, and when the cable is removed. The 40 A supply is protected by the stored limit set in VictronConnect. Code comments, README, and examples must say that the temporary limit is not a safety function.

## 3. Common rules (every slice)

- C1. `src/` code: C++11 only. No heap (`new`, `malloc`, `String`, STL containers). No RTOS calls. No `delay()`. `loop()` paths must not block. Tests may use the STL.
- C2. In-class `static const` integers that are used by reference need an out-of-class definition, or use `enum`/`constexpr` values that are only read by value.
- C3. `src/VeDirectFields.*`, `src/VeDirectTextParser.*`, `src/VeDirectHexProtocol.*`, `src/VeDirectData.h`, and `src/VeDirectDeviceRegisters.h` must not include `<Arduino.h>`.
- C4. Do not delete or weaken an existing test case. Add tests only.
- C5. Every test frame is synthetic. Name helpers `synthetic...` and put the comment `SYNTHETIC frame: not captured from hardware` at each frame definition. Do not use a real-format serial number. Use `SER#` value `SYNTHETIC00` where a serial is needed.
- C6. Public repository: no secrets, no serial numbers, no personal details, no claim of hardware validation.
- C7. Existing public signatures in `src/VeDirectArduino.h`, `src/VeDirectTextParser.h`, `src/VeDirectHexProtocol.h`, and the layout of `VeDirectData` do not change.
- C8. File header style: copy the comment header style of `src/VeDirectData.h` (purpose, then `Part of the VeDirect_Arduino library. MIT licensed.`).
- C9. If `pio` is not found, run `pip install platformio`.
- C10. Follow the testing policy in `CLAUDE.md`. Commands end with `2>&1 | tail -n 40`.
- C11. The first `pio ci` run for a platform downloads its toolchain (several GB for `espressif32`; allow 10 minutes). This is not a test failure. Do not delete `~/.platformio`.
- C12. Work from the integration branch at its current head. `main` at `0d0093d` already contains the HEX-resume fix and the malformed-value rule (`_badValue`); do not revert either.

### Source-to-test mapping for this plan

| Source | Test directory |
|---|---|
| `src/VeDirectFields.*` | `test/test_fields/` |
| `src/VeDirectTextParser.*` | `test/test_text_parser/` |
| `src/VeDirectHexProtocol.*`, `test/mock/Arduino.h` | `test/test_hex_protocol/` |
| `src/VeDirectArduino.*` | `test/test_link/`, `test/test_hex_protocol/` |
| `src/VeDirectSmartShunt.*` | `test/test_smartshunt/` |
| `src/VeDirectOrionXS.*` | `test/test_orion_xs/`, `test/test_orion_poll/` |
| `src/VeDirectDeviceRegisters.h`, examples | compile check |

### Wave table

| Wave | Slices |
|---|---|
| 1 | S1, S2, S3 |
| 2 | S4 |
| 3 | S5, S6 |
| 4 | S7 |
| 5 | S8, S9 |

## 4. Slices

### S1: Field store and multi-block Text parser

Read section 3 first.

- Goal: Add the per-field store and make the Text parser merge valid blocks into it, with `---` handling and all SmartShunt and Orion XS labels.
- Files:
  - create `src/VeDirectFields.h`, `src/VeDirectFields.cpp`, `test/test_fields/test_fields.cpp`
  - modify `src/VeDirectTextParser.h`, `src/VeDirectTextParser.cpp`, `src/VeDirectData.h` (comments only), `test/test_text_parser/test_text_parser.cpp`
- Depends on: none
- Wave: 1
- Model: opus
- Review tier: R2 (shared interface, data-integrity code, diff over 400 lines)
- Test targets: `pio test -e native -f test_fields`, `pio test -e native -f test_text_parser`
- Contract tests: `test/test_fields/test_fields.cpp`, `test/test_text_parser/test_text_parser.cpp`

Interfaces exposed (`src/VeDirectFields.h`):

```cpp
enum VeDirectFieldId : uint8_t {
    VE_FIELD_V = 0, VE_FIELD_VS, VE_FIELD_VM, VE_FIELD_DM, VE_FIELD_VPV, VE_FIELD_PPV,
    VE_FIELD_I, VE_FIELD_IL, VE_FIELD_LOAD, VE_FIELD_T, VE_FIELD_P, VE_FIELD_CE,
    VE_FIELD_SOC, VE_FIELD_TTG, VE_FIELD_ALARM, VE_FIELD_RELAY, VE_FIELD_AR, VE_FIELD_OR,
    VE_FIELD_H1,  VE_FIELD_H2,  VE_FIELD_H3,  VE_FIELD_H4,  VE_FIELD_H5,  VE_FIELD_H6,
    VE_FIELD_H7,  VE_FIELD_H8,  VE_FIELD_H9,  VE_FIELD_H10, VE_FIELD_H11, VE_FIELD_H12,
    VE_FIELD_H13, VE_FIELD_H14, VE_FIELD_H15, VE_FIELD_H16, VE_FIELD_H17, VE_FIELD_H18,
    VE_FIELD_H19, VE_FIELD_H20, VE_FIELD_H21, VE_FIELD_H22, VE_FIELD_H23,
    VE_FIELD_ERR, VE_FIELD_CS, VE_FIELD_FW, VE_FIELD_FWE, VE_FIELD_PID, VE_FIELD_HSDS,
    VE_FIELD_MODE, VE_FIELD_MPPT, VE_FIELD_MON,
    VE_FIELD_DC_IN_V, VE_FIELD_DC_IN_I, VE_FIELD_DC_IN_P,
    VE_FIELD_COUNT            // 53
};

enum VeDirectFieldState : uint8_t {
    VE_STATE_NEVER = 0,        // label not received since power-up
    VE_STATE_VALID = 1,        // last received value was well-formed
    VE_STATE_UNAVAILABLE = 2   // device sent "---" or text that is not a value
};

enum VeDirectFieldKind : uint8_t { VE_KIND_DEC, VE_KIND_HEX, VE_KIND_ONOFF, VE_KIND_FW };

enum VeDirectParseResult : uint8_t {
    VE_PARSE_VALUE,        // well-formed; *out holds the value
    VE_PARSE_UNAVAILABLE,  // "---", or unreadable text for a HEX, ONOFF or FW label
    VE_PARSE_MALFORMED     // DEC label only: not a number. The parser rejects the block
};

struct VeReading {
    int32_t            value;   // 0 unless state == VE_STATE_VALID
    VeDirectFieldState state;
    uint32_t           ageMs;   // VeDirectFields::kAgeNever when state == VE_STATE_NEVER
    bool valid() const;                      // state == VE_STATE_VALID
    bool fresh(uint32_t maxAgeMs) const;     // valid() && ageMs <= maxAgeMs
};

class VeDirectFields {
public:
    static const uint32_t kAgeNever = 0xFFFFFFFFUL;
    VeDirectFields();
    void clear();                                            // all slots to NEVER
    VeDirectFieldState state(VeDirectFieldId id) const;
    bool     valid(VeDirectFieldId id) const;
    int32_t  raw(VeDirectFieldId id) const;                  // wire units; 0 unless VALID
    uint32_t ageMs(VeDirectFieldId id, uint32_t nowMs) const;// nowMs - stamp, wrap-safe
    VeReading reading(VeDirectFieldId id, uint32_t nowMs) const;             // wire units
    VeReading scaled(VeDirectFieldId id, uint32_t nowMs, int32_t mul) const; // value * mul
    // Parser use. state must be VALID or UNAVAILABLE; UNAVAILABLE stores value 0.
    void set(VeDirectFieldId id, int32_t value, VeDirectFieldState state, uint32_t nowMs);

    static bool lookup(const char* label, VeDirectFieldId* id, VeDirectFieldKind* kind);
    static const char* label(VeDirectFieldId id);            // canonical label
    static int32_t scaleGuard(VeDirectFieldId id);           // largest multiplier an accessor applies
    static VeDirectParseResult parseValue(VeDirectFieldKind kind, const char* text, int32_t* out);
};
```

An out-of-range `id` (>= `VE_FIELD_COUNT`) reads as NEVER and is ignored by `set()`.

Label table (exact, case-sensitive match; the store keeps the wire unit):

| Label | Kind | Wire unit | Label | Kind | Wire unit |
|---|---|---|---|---|---|
| `V`, `VS`, `VM` | DEC | mV | `H1`, `H2`, `H3`, `H6` | DEC | mAh |
| `DM` | DEC | per mille | `H4`, `H5`, `H10`..`H14` | DEC | count |
| `VPV` | DEC | mV | `H7`, `H8`, `H15`, `H16` | DEC | mV |
| `PPV`, `P`, `DC_IN_P` | DEC | W | `H9` | DEC | s |
| `I`, `IL` | DEC | mA | `H17`..`H20`, `H22` | DEC | 0.01 kWh |
| `LOAD`, `Alarm`, `Relay` | ONOFF | 0 or 1 | `H21`, `H23` | DEC | W |
| `T` | DEC | deg C | `ERR`, `CS`, `MODE`, `MPPT`, `MON` | DEC | code |
| `CE` | DEC | mAh | `FW` | FW | number |
| `SOC` | DEC | per mille | `FWE` | HEX | 0xHHMMLL |
| `TTG` | DEC | minutes, -1 = infinite | `PID`, `OR` | HEX | id, bit mask |
| `AR` | DEC | bit mask | `HSDS` (alias `Hsds`) | DEC | day number |
| `DC_IN_V` | DEC | 0.01 V | `DC_IN_I` | DEC | 0.1 A |

`parseValue` rules. `*out` is 0 unless the result is `VE_PARSE_VALUE`:

- `---` gives `VE_PARSE_UNAVAILABLE` for every kind.
- DEC: optional `-`, then one or more digits, nothing else, value inside `int32_t`. This is the rule `main` applies in `parseInt()` (no `+`, no spaces, no trailing characters). Any other text gives `VE_PARSE_MALFORMED`.
- HEX: optional `0x` or `0X`, then 1 to 8 hex digits, stored as the bit pattern. Any other text gives `VE_PARSE_UNAVAILABLE`.
- ONOFF: `ON` gives 1, `OFF` gives 0, case-insensitive. Any other text gives `VE_PARSE_UNAVAILABLE`.
- FW: optional one letter `A`..`Z` (release-candidate mark, dropped), then 1 to 5 digits, decimal. `0413` gives 413. `C208` gives 208. Any other text gives `VE_PARSE_UNAVAILABLE`.

Only DEC labels can reject a block. Identity and state labels (HEX, ONOFF, FW kinds) vary by product, and an unknown format there must not discard the measurements in the same block.

`scaleGuard(id)` returns 10 for `H17`, `H18`, `H19`, `H20`, `H22`, and `DC_IN_V`; 100 for `DC_IN_I`; 1 for every other id. A DEC value `v` with `v > INT32_MAX / guard` or `v < INT32_MIN / guard` is malformed. This keeps the `H20`/`H22` overflow rule that `main` has in `parseYield()` and makes `scaled()` safe for the documented multipliers.

Interfaces exposed (`src/VeDirectTextParser.h`, additions only):

```cpp
bool parse(uint8_t b);                    // existing; same as parse(b, 0)
bool parse(uint8_t b, uint32_t nowMs);    // nowMs stamps the fields a completing block commits
const VeDirectFields& fields() const;
uint32_t validBlockCount() const;
uint32_t invalidBlockCount() const;       // bad checksum or overflow
```

Parser behavior:

1. For each record, call `VeDirectFields::lookup`. Unknown labels (`SER#`, `BMV`, others) are ignored but still counted in the checksum.
2. Known labels are parsed with `parseValue`. `VE_PARSE_VALUE` (after the `scaleGuard` check) and `VE_PARSE_UNAVAILABLE` go to a block buffer of 32 entries `{id, value, state}`. A repeated id in one block overwrites its entry. A 33rd distinct id sets the overflow flag. `VE_PARSE_MALFORMED`, or a failed guard check, sets the existing `_badValue` flag and stores nothing.
3. Valid block (checksum 0, no overflow, no bad value): call `set()` for each entry with `nowMs`. Then update the legacy `VeDirectData` from entries whose state is VALID only: `V`, `I`, `VPV`, `PPV`, `IL`, `LOAD`, `CS`, `MPPT`, `ERR`, `H20` (x10 to Wh), `H22` (x10), `HSDS`. Set `frameValid = true`. Legacy members not in the block keep their value.
4. Invalid block: the store, the legacy struct, and all stamps are unchanged. `lastFrameValid()` is false.
5. `reset()` drops the block in progress and keeps the store, the legacy struct, and the counters.
6. HEX handling (`:` detection, sink, resume) is unchanged.
7. Remove the `_scratch` member and the private `parseInt()`, `parseYield()`, and `commitField()` helpers; the table path replaces them. Keep `_badValue` and its reset points. Update the `VeDirectData.h` comments to describe the merged behavior.

Synthetic reference frames for tests (build checksums with the existing `makeFrame` helper):

- SmartShunt block A: `PID 0xA389`, `V 13312`, `I -5210`, `P -69`, `CE -12500`, `SOC 975`, `TTG 1420`, `Alarm OFF`, `AR 0`, `BMV SmartShunt 500A/50mV`, `FW 0413`, `MON 0`
- SmartShunt block B: `H1 -98000`, `H2 -12500`, `H3 -45000`, `H4 12`, `H5 0`, `H6 -1250000`, `H7 11020`, `H8 14450`, `H9 86400`, `H10 3`, `H11 0`, `H12 0`, `H15 0`, `H16 0`, `H17 1650`, `H18 1720`
- Orion XS block: `PID 0xA3F0`, `FWE 0112FF`, `SER# SYNTHETIC00`, `V 13420`, `I 32000`, `P 429`, `DC_IN_V 1412`, `DC_IN_I 325`, `DC_IN_P 459`, `CS 3`, `OR 0x00000000`, `ERR 0`

Required new tests:

- `test_fields`: lookup of every label and of an unknown label; `Hsds` alias; `parseValue` per kind: `---` is unavailable for all four kinds; DEC `-1`, `2147483647`, `-2147483648` are values; DEC `abc`, `12a`, `--`, `+12`, ` 12`, empty text, and `2147483648` are malformed; HEX `0x00000081` and `0112FF` are values and `0xZZ` is unavailable; ONOFF `On` and `off` are values and `maybe` is unavailable; FW `0413` and `C208` are values and `4.13` is unavailable; `scaleGuard` for `H17`, `DC_IN_I`, and `V`; `set`/`state`/`raw`; age with a 32-bit wrap; never-seen reading; `scaled`; out-of-range id.
- `test_text_parser`: block A then block B leaves both sets valid; block A again does not disturb block B values or stamps; `---` for SOC, CE, TTG, T gives unavailable with value 0 while `V` and `I` in the same block commit, and a later number restores valid; `SOC --` and `SOC 97x` reject the block and change nothing; `H17 214748365` and `DC_IN_I 21474837` reject the block; `PID 0xZZ` gives an unavailable PID in a valid block; negative `I`, `P`, `CE`, `T`, `MON`; `TTG -1` is valid with raw -1; a corrupted block B changes no value, state, or stamp; stamps differ per block when `nowMs` differs; the Orion block parses with `CS 11` and `OR 0x00000081`; a HEX frame inside block A still commits block A; `Alarm On` parses; unknown label ignored; 33 distinct known labels reject the block; legacy `yieldTodayWh` survives a later block without `H20`; a HEX frame with no terminating newline costs at most the current block and the next block parses; counters count.

Acceptance:

- `pio test -e native -f test_fields 2>&1 | tail -n 40` reports 0 failures.
- `pio test -e native -f test_text_parser 2>&1 | tail -n 40` reports 0 failures, and all 20 existing cases still run unmodified.
- `grep -n "Arduino.h" src/VeDirectFields.h src/VeDirectFields.cpp src/VeDirectTextParser.h src/VeDirectTextParser.cpp` prints nothing.
- `grep -nE "malloc|std::|<vector>|<string>|<map>" src/VeDirectFields.h src/VeDirectFields.cpp src/VeDirectTextParser.h src/VeDirectTextParser.cpp` prints nothing.

Out of scope: `src/VeDirectArduino.*`, `test/mock/`, HEX decoding, README.

### S2: Test mock, HEX response code, device register constants

Read section 3 first.

- Goal: Give later slices a `Stream` base class in the host mock, the Orion checksum-error response code, and named constants for Orion XS and BMV registers and product IDs.
- Files:
  - modify `test/mock/Arduino.h`, `src/VeDirectHexProtocol.h`
  - create `src/VeDirectDeviceRegisters.h`
- Depends on: none
- Wave: 1
- Model: sonnet
- Review tier: R1 (register addresses and values must match the table below)
- Test targets: `pio test -e native -f test_hex_protocol`
- Contract tests: `test/test_hex_protocol/test_hex_protocol.cpp` (existing file; must still pass unchanged)

Mock changes (`test/mock/Arduino.h`), keeping every existing helper:

```cpp
class Print {
public:
    virtual ~Print() {}
    virtual size_t write(uint8_t b) = 0;
    virtual size_t write(const uint8_t* buf, size_t n);   // loops over write(uint8_t)
    virtual void flush() {}
};
class Stream : public Print {
public:
    virtual int available() = 0;
    virtual int read() = 0;
    virtual int peek() = 0;
};
class HardwareSerial : public Stream { /* existing members, now overrides */ };
```

Add to `HardwareSerial`: `unsigned beginCount() const` (number of `begin()` calls) and `unsigned flushCount() const` (number of `flush()` calls). The clock helpers stay as they are (`millis()` advances 1 ms per call).

`src/VeDirectHexProtocol.h`: add `constexpr uint8_t RSP_CHECKSUM_ERROR = 0x2;` in namespace `VeDirectHex`, with the comment "Orion XS: frame or checksum error, payload 0xAAAA". Nothing else changes.

`src/VeDirectDeviceRegisters.h` (only `<stdint.h>`; all `constexpr`):

| Namespace | Name | Value | Type, scale, note |
|---|---|---|---|
| `VeDirectProductId` | `BMV_712_SMART`, `BMV_710H_SMART`, `BMV_712_SMART_REV2` | 0xA381, 0xA382, 0xA383 | `uint16_t` |
| | `SMARTSHUNT_500A`, `SMARTSHUNT_1000A`, `SMARTSHUNT_2000A` | 0xA389, 0xA38A, 0xA38B | |
| | `ORION_XS_12_12_50A`, `ORION_XS_1400` | 0xA3F0, 0xA3F1 | |
| | `inline bool isSmartShunt(uint16_t)`, `inline bool isOrionXS(uint16_t)` | | true for the three, and the two, IDs above |
| `VeDirectOrionRegisters` | `PRODUCT_ID` | 0x0100 | un32 |
| | `FIRMWARE_VERSION` | 0x0102 | un32: byte 0 identifier, bytes 1..3 version 0xHHMMLL |
| | `CAPABILITIES` | 0x0140 | un32 |
| | `DEVICE_MODE` | 0x0200 | un8: 0 or 4 off, 1 or 3 on. Persistence not documented |
| | `DEVICE_STATE` | 0x0201 | un8 |
| | `DEVICE_FUNCTION` | 0x0206 | un8: 0 charger, 1 PSU |
| | `DEVICE_OFF_REASON` | 0x0207 | un32 bit mask |
| | `BATTERY_MAX_CURRENT` | 0xEDF0 | un16, 0.1 A. Stored in flash. Read only in this library |
| | `INPUT_VOLTAGE`, `INPUT_CURRENT`, `INPUT_POWER` | 0xEDBB, 0xEDBD, 0xEDBC | un16 0.01 V, un16 0.1 A, un32 0.01 W |
| | `OUTPUT_VOLTAGE`, `OUTPUT_CURRENT`, `OUTPUT_POWER` | 0xED8D, 0xED8F, 0xED8E | un16 0.01 V, un16 0.1 A, un32 0.01 W |
| | `CHARGER_TEMPERATURE`, `ERROR_CODE` | 0xEDDB, 0xEDDA | sn16 0.01 deg C, un8 |
| | `NETWORK_INFO`, `NETWORK_MODE`, `NETWORK_STATUS` | 0x200D, 0x200E, 0x200F | un8 |
| | `CHARGE_CURRENT_LIMIT` | 0x2015 | un16, 0.1 A. Volatile, 60 s timeout |
| | `NETWORK_MODE_STANDALONE`, `NETWORK_MODE_EXTERNAL_CONTROL`, `NETWORK_MODE_BMS_BIT` | 0x00, 0x05, 0x08 | `uint8_t`. Comment on the BMS bit: never set; it stores "BMS present" (0xEDE8) in flash |
| | `DEVICE_MODE_ON`, `DEVICE_MODE_OFF` | 1, 4 | `uint8_t` |
| `VeDirectBmvRegisters` | `MAIN_VOLTAGE`, `AUX_VOLTAGE` | 0xED8D, 0xED7D | sn16, 0.01 V |
| | `CURRENT`, `CURRENT_FINE` | 0xED8F, 0xED8C | sn16 0.1 A, sn32 0.001 A |
| | `POWER`, `CONSUMED_AH` | 0xED8E, 0xEEFF | sn16 W, sn32 0.1 Ah |
| | `SOC`, `TTG` | 0x0FFF, 0x0FFE | un16 0.01 %, un16 minutes |
| | `TEMPERATURE`, `SYNC_STATE` | 0xEDEC, 0xEEB6 | un16 0.01 K, un8 |
| `VeDirectOffReason` | `NO_INPUT_POWER`, `POWER_SWITCH`, `DEVICE_MODE`, `REMOTE_INPUT`, `PROTECTION`, `PAYGO`, `BMS`, `ENGINE_SHUTDOWN`, `ANALYSING_INPUT` | 0x1, 0x2, 0x4, 0x8, 0x10, 0x20, 0x40, 0x80, 0x100 | `uint32_t`, Text `OR` bits |
| `VeDirectAlarmReason` | `LOW_VOLTAGE`, `HIGH_VOLTAGE`, `LOW_SOC`, `LOW_STARTER_VOLTAGE`, `HIGH_STARTER_VOLTAGE`, `LOW_TEMPERATURE`, `HIGH_TEMPERATURE`, `MID_VOLTAGE` | 1, 2, 4, 8, 16, 32, 64, 128 | `uint32_t`, Text `AR` bits |

Header comments must state: Orion values come from the Orion XS HEX protocol document dated 16-06-2025; BMV values come from BMV700 HEX Rev 7 and are not confirmed on a SmartShunt; the BMV namespace lists read-only telemetry registers only.

Acceptance:

- `pio test -e native -f test_hex_protocol 2>&1 | tail -n 40` reports 0 failures with the test file unmodified.
- `grep -c "constexpr" src/VeDirectDeviceRegisters.h` prints 50 or more.
- `grep -n "Arduino.h" src/VeDirectDeviceRegisters.h` prints nothing.

Out of scope: `src/VeDirectArduino.*`, `src/VeDirectRegisters.h`, any use of the new constants.

### S3: CI matrix for the ESP32-S3

Read section 3 first.

- Goal: Compile the examples for `m5stack-stamps3` in CI and let a sketch restrict the boards it is built for.
- Files: modify `.github/workflows/ci.yml`
- Depends on: none
- Wave: 1
- Model: sonnet
- Review tier: R0
- Test targets: none (no test directory); run the acceptance commands
- Contract tests: none

Interface exposed (consumed by S8): a sketch may contain one line `// VEDIRECT-CI-BOARDS: <id> [<id> ...]`. CI builds that sketch only for the listed board IDs. A sketch without the line is built for every board.

Changes:

1. Board matrix: `blues_swan_r5`, `adafruit_feather_esp32_v2`, `esp32dev`, `m5stack-stamps3`. Use `matrix.include` so that `m5stack-stamps3` carries an extra field `options: --project-option="build_flags=-DARDUINO_USB_CDC_ON_BOOT=1"`; the other boards carry an empty `options`.
2. In the compile loop, read the marker line with `grep`. If it exists and does not list `${{ matrix.board }}`, print a notice and `continue`.
3. Call `pio ci --lib="." --board=${{ matrix.board }} ${{ matrix.options }} "$ex"`.
4. Keep `fail-fast: false`, the unit-test job, and the triggers as they are.

Acceptance:

- `python3 -c "import yaml,sys; d=yaml.safe_load(open('.github/workflows/ci.yml')); print(sorted(i['board'] for i in d['jobs']['build-examples']['strategy']['matrix']['include']))"` prints the four board IDs.
- `pio ci --lib="." --board=m5stack-stamps3 --project-option="build_flags=-DARDUINO_USB_CDC_ON_BOOT=1" examples/BasicTelemetry/BasicTelemetry.ino 2>&1 | tail -n 40` ends with `[SUCCESS]`.

Out of scope: `platformio.ini`, examples, any `src/` file.

### S4: Link: attach, field access, non-blocking HEX

Read section 3 first.

- Goal: Extend `VeDirectArduino` with a pre-started stream entry point, access to the field store, a non-blocking HEX request, Orion-compatible error handling, and a 24-bit firmware read.
- Files:
  - modify `src/VeDirectArduino.h`, `src/VeDirectArduino.cpp`
  - create `test/test_link/test_link.cpp`
- Depends on: S1, S2
- Wave: 2
- Model: opus
- Review tier: R2 (shared interface consumed by S5 and S6)
- Test targets: `pio test -e native -f test_link`, `pio test -e native -f test_hex_protocol`
- Contract tests: `test/test_link/test_link.cpp`

Interfaces consumed: `VeDirectFields`, `VeReading`, `VeDirectTextParser::parse(b, nowMs)`, `fields()`, block counters (S1); mock `Stream`, `beginCount()`, `flushCount()`, `VeDirectHex::RSP_CHECKSUM_ERROR`, `VeDirectDeviceRegisters.h` (S2).

Interfaces exposed (additions to `class VeDirectArduino`; existing members keep their signatures):

```cpp
#include "VeDirectFields.h"
#include "VeDirectDeviceRegisters.h"

// Use a stream the sketch has already configured (baud, pins, isolation).
// Never calls begin(). Probes for a valid Text block for up to probeTimeoutMs;
// 0 does one non-blocking service pass. Returns true if a valid block was seen.
bool attach(Stream& stream, unsigned long probeTimeoutMs = 0);

const VeDirectFields& fields() const;
VeReading field(VeDirectFieldId id) const;      // wire units, age from millis()
uint32_t validBlockCount() const;
uint32_t invalidBlockCount() const;

enum HexRequestStatus : uint8_t {
    HEX_REQ_IDLE,      // no request made yet
    HEX_REQ_PENDING,   // sent, waiting; resolved only by loop()
    HEX_REQ_OK,        // reply received, flags == 0
    HEX_REQ_FLAGS,     // reply received, flags != 0 (see hexRequestFlags())
    HEX_REQ_ERROR,     // device answered Error (4), Checksum error (2) or Unknown (3)
    HEX_REQ_TIMEOUT
};
bool hexRequestGet(uint16_t reg, unsigned long timeoutMs = 500);
bool hexRequestSet(uint16_t reg, uint32_t value, uint8_t valueLen = 1,
                   unsigned long timeoutMs = 500);
HexRequestStatus hexRequestStatus() const;
bool     hexRequestBusy() const;        // status == HEX_REQ_PENDING
uint16_t hexRequestRegister() const;
uint32_t hexRequestValue() const;       // reply value; valid for OK and FLAGS
uint8_t  hexRequestFlags() const;

// Register 0x0102. *ver24 = 0xHHMMLL (vHH.MM; LL == 0xFF means release).
bool getFirmwareVersion24(uint32_t* ver24, unsigned long timeoutMs = 500);
```

Add to `enum ChargeState`: `CS_LOW_POWER = 1`, `CS_INVERTING = 9`, `CS_POWER_SUPPLY = 11`, `CS_REPEATED_ABSORPTION = 246`, `CS_BATTERY_SAFE = 248`, `CS_BLOCKED = 250`, `CS_UNAVAILABLE = 255`.

Behavior:

1. Store a `Stream*`. `begin(HardwareSerial&, baud, timeoutMs)` still calls `serial.begin(baud)` once, then does what `attach(serial, timeoutMs)` does.
2. The service routine samples `millis()` once per call and passes it to `parse(b, nowMs)`. The same sample is used for `msSinceLastFrame()`.
3. `hexRequestGet`/`hexRequestSet` return false and send nothing when no stream is attached or a request is pending. Otherwise they write the frame without calling `flush()`, set the status to PENDING, and return true.
4. `loop()` resolves a pending request after servicing bytes: a Get or Set reply for the same register gives OK or FLAGS; a frame with response nibble 4, 2, or 3 gives ERROR; elapsed time at or over the timeout gives TIMEOUT. There is no retry. The status stays until the next request starts.
5. Blocking calls (`hexGet`, `hexSet`, `hexPing`, `getProductId`, `getFirmwareVersion`, and all convenience methods) return false at once, without transmitting, while a request is pending. Otherwise they behave as before, with one change: a reply with nibble 2 or 3 ends the wait at once as a failure, the same as nibble 4.
6. Async (`:A`) frames are dispatched as before in every state. A late reply to a request that already timed out is ignored.
7. `getFirmwareVersion24` is a blocking Get of `VeDirectOrionRegisters::FIRMWARE_VERSION`; the result is `(value >> 8) & 0xFFFFFF`.
8. Comment changes only: `setChargeCurrentLimit()` writes the stored setting 0xEDF0 and must not be used for dynamic control; `setCharger()` is for MPPTs (it writes 0x0202 first) and is not for the Orion XS; `getFirmwareVersion()` does not work on 24-bit devices.

Reference frames from the Orion XS document (each ends with `\n`): product id reply `:1F0A3C1` (0xA3F0); firmware reply `:702010000FF120139` (0x0112FF); ping reply `:5FF7FD2`; checksum-error reply `:2AAAAFF`; unknown-command reply to App Version `:303004F` (the document prints `:30300F4`, which fails the checksum).

Required tests (`test/test_link/test_link.cpp`; reuse the helper style of `test/test_hex_protocol/test_hex_protocol.cpp`):

- `attach()` works through a `Stream&`, leaves `beginCount()` at 0, and returns true when a block is waiting; `begin()` gives `beginCount() == 1` and `lastBaud() == 19200`.
- `fields()` and `field()` show SmartShunt blocks A and B (see below) merged after both arrive, with different ages when the clock advances between them.
- Request life cycle: OK with value; FLAGS with flags 0x04; ERROR for nibbles 4, 2, and 3; TIMEOUT; a second request while pending returns false and sends nothing; `flushCount()` is unchanged by a request.
- A blocking `hexGet` while a request is pending returns false and adds no TX bytes.
- A Set reply placed in the middle of a Text block resolves the request, and the Text block still commits (`validBlockCount()` rises, `invalidBlockCount()` stays 0).
- Ten Text blocks with a Get reply between each pair: all ten commit.
- `getFirmwareVersion24` returns 0x0112FF for the reference reply. `getFirmwareVersion` returns false for `:303004F` in fewer than 50 mock milliseconds. `getProductId` returns 0xA3F0 for `:1F0A3C1`. `hexPing` returns true for `:5FF7FD2`. A blocking `hexGet` answered by `:2AAAAFF` returns false in fewer than 50 mock milliseconds.

Synthetic frames for these tests: block A `PID 0xA389`, `V 13312`, `I -5210`, `SOC 975`; block B `H4 12`, `H17 1650`.

Acceptance:

- `pio test -e native -f test_link 2>&1 | tail -n 40` reports 0 failures.
- `pio test -e native -f test_hex_protocol 2>&1 | tail -n 40` reports 0 failures with the test file unmodified.
- `pio ci --lib="." --board=esp32dev examples/BasicTelemetry/BasicTelemetry.ino 2>&1 | tail -n 40` ends with `[SUCCESS]`.
- `pio ci --lib="." --board=blues_swan_r5 examples/RegisterAccess/RegisterAccess.ino 2>&1 | tail -n 40` ends with `[SUCCESS]`.

Out of scope: device classes, `src/VeDirectTextParser.*`, `src/VeDirectFields.*`, `test/mock/`, existing test files, examples, README.

### S5: SmartShunt device class

Read section 3 first.

- Goal: Provide a read-only SmartShunt class with unit-named accessors that carry validity and age.
- Files: create `src/VeDirectSmartShunt.h`, `src/VeDirectSmartShunt.cpp`, `test/test_smartshunt/test_smartshunt.cpp`
- Depends on: S4
- Wave: 3
- Model: sonnet
- Review tier: R1
- Test targets: `pio test -e native -f test_smartshunt`
- Contract tests: none

Interfaces consumed (from `VeDirectArduino`, S4): `begin`, `attach`, `loop`, `msSinceLastFrame`, `fields`, `field`, `validBlockCount`, `invalidBlockCount`; `VeDirectFields::reading`/`scaled`; `VeDirectProductId::isSmartShunt`.

Interface exposed:

```cpp
#include "VeDirectArduino.h"

class VeDirectSmartShunt {
public:
    static const int32_t kTimeToGoInfinite = -1;

    VeDirectSmartShunt();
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
```

Rules:

1. The class has no method that transmits. It exposes no HEX get, set, request, ping, and no access to `_link`.
2. Header comment: Text only, because BMV HEX Rev 7 states that Text is sent when no HEX queries are sent; SOC, CE, and TTG are unavailable until the shunt is synchronised; an application must test `valid()` or `fresh()` before it uses a value.
3. Each accessor is one call to `_link.field(id)` or `_link.fields().scaled(id, millis(), mul)`.

Required tests (synthetic SmartShunt blocks; define them in the test file):

- Blocks A (`PID 0xA389`, `V 13312`, `I -5210`, `P -69`, `CE -12500`, `SOC 975`, `TTG 1420`, `Alarm OFF`, `AR 0`, `FW 0413`, `MON 0`) and B (`H1 -98000`, `H2 -12500`, `H4 12`, `H7 11020`, `H8 14450`, `H9 86400`, `H17 1650`, `H18 1720`): every accessor returns the value in its named unit (`dischargedEnergy_Wh()` is 16500).
- Unsynchronised block (`SOC ---`, `CE ---`, `TTG ---`): `soc_permille().valid()` is false, value 0, state unavailable; `voltage_mV()` stays valid.
- `TTG -1`: `timeToGoInfinite()` is true and the reading is valid.
- `T` never sent: state never, `ageMs == VeDirectFields::kAgeNever`.
- Bad checksum in block B: block A values and earlier block B values are unchanged.
- `fresh(5000)` is true just after a block and false after `mockAdvanceMillis(6000)` with no new block.
- `isSmartShunt()` is false for PID 0xA3F0 and before any block.
- After all of the above, `serial.txBuffer()` is empty.
- A compile-time check (SFINAE member detection) that `VeDirectSmartShunt` has no member named `hexSet`, `hexGet`, `hexRequestSet`, or `setCharger`.

Acceptance:

- `pio test -e native -f test_smartshunt 2>&1 | tail -n 40` reports 0 failures.
- `grep -nE "hexSet|hexGet|hexRequest|hexPing|write\(" src/VeDirectSmartShunt.h src/VeDirectSmartShunt.cpp` prints nothing.
- `pio ci --lib="." --board=esp32dev examples/BasicTelemetry/BasicTelemetry.ino 2>&1 | tail -n 40` ends with `[SUCCESS]`.

Out of scope: any other `src/` file, HEX access to BMV registers, SmartShunt configuration, examples, README.

### S6: Orion XS device class

Read section 3 first.

- Goal: Provide Orion XS telemetry, charger on/off, and a self-refreshing temporary charge-current limit, all non-blocking in `loop()`.
- Files: create `src/VeDirectOrionXS.h`, `src/VeDirectOrionXS.cpp`, `test/test_orion_xs/test_orion_xs.cpp`
- Depends on: S4
- Wave: 3
- Model: opus
- Review tier: R2 (device control and data integrity; diff over 400 lines)
- Test targets: `pio test -e native -f test_orion_xs`
- Contract tests: none

Interfaces consumed (S4): `begin`, `attach`, `loop`, `msSinceLastFrame`, `fields`, `field`, block counters, `hexRequestSet`, `hexRequestStatus`, `hexRequestBusy`, `hexRequestFlags`, `hexRequestValue`, `hexGet` (blocking), `getFirmwareVersion24`; `VeDirectOrionRegisters`, `VeDirectProductId::isOrionXS` (S2).

Interface exposed:

```cpp
#include "VeDirectArduino.h"

class VeDirectOrionXS {
public:
    enum LimitState : uint8_t {
        LIMIT_INACTIVE,   // no limit requested
        LIMIT_PENDING,    // requested; current value not yet confirmed by the charger
        LIMIT_ACTIVE,     // both writes confirmed less than kLimitLostAfterMs ago
        LIMIT_LOST,       // was active; no confirmation for kLimitLostAfterMs.
                          // Assume the charger is back at its stored limit.
        LIMIT_RELEASING   // clear requested; waiting for release or for the 60 s timeout
    };
    enum CommandStatus : uint8_t { CMD_NONE, CMD_PENDING, CMD_OK, CMD_FAILED };

    enum : unsigned long {
        kDeviceLimitTimeoutMs = 60000UL,  // Victron: stand-alone after 1 minute without data
        kLimitLostAfterMs     = 55000UL,
        kDefaultRefreshMs     = 15000UL,
        kMinRefreshMs         = 5000UL,
        kMaxRefreshMs         = 30000UL,
        kRetryMs              = 2000UL,
        kMinSequenceGapMs     = 1000UL,
        kRequestTimeoutMs     = 500UL,
        kMaxLimit_mA          = 50000UL
    };

    VeDirectOrionXS();
    bool begin(HardwareSerial& serial, unsigned long baud = 19200,
               unsigned long timeoutMs = 3000);
    bool attach(Stream& stream, unsigned long probeTimeoutMs = 0);
    bool loop();                              // non-blocking; true when a valid Text block was parsed
    unsigned long msSinceLastBlock() const;
    uint32_t validBlockCount() const;
    uint32_t invalidBlockCount() const;

    // Identity
    VeReading productId() const;              // PID
    bool      isOrionXS() const;              // PID valid and 0xA3F0 or 0xA3F1
    VeReading firmwareVersion24() const;      // FWE, 0xHHMMLL
    void      requireProductMatch(bool on);   // default true
    bool      writesAllowed() const;          // !requireProductMatch || isOrionXS()

    // Telemetry (Text)
    VeReading outputVoltage_mV() const;       // V
    VeReading outputCurrent_mA() const;       // I
    VeReading outputPower_W() const;          // P
    VeReading inputVoltage_mV() const;        // DC_IN_V x 10
    VeReading inputCurrent_mA() const;        // DC_IN_I x 100
    VeReading inputPower_W() const;           // DC_IN_P
    VeReading chargeState() const;            // CS, VeDirectArduino::ChargeState values
    VeReading offReason() const;              // OR, VeDirectOffReason bits
    VeReading errorCode() const;              // ERR
    VeReading deviceMode() const;             // MODE; may never be sent
    VeReading field(VeDirectFieldId id) const;
    const VeDirectFields& fields() const;

    // Blocking reads for setup and diagnostics. Return false if a request is in flight.
    bool readFirmwareVersion(uint32_t* ver24, unsigned long timeoutMs = 500);     // 0x0102
    bool readDeviceMode(uint8_t* mode, unsigned long timeoutMs = 500);            // 0x0200
    bool readStoredCurrentLimit_mA(uint32_t* mA, unsigned long timeoutMs = 500);  // 0xEDF0, read only

    // Charger on/off: one write of register 0x0200 (1 = on, 4 = off).
    bool requestChargerEnabled(bool on);
    CommandStatus chargerCommandStatus() const;

    // Temporary charge-current limit. NOT a safety function.
    bool setTemporaryCurrentLimit(uint32_t mA);
    void clearTemporaryCurrentLimit();
    LimitState limitState() const;
    uint32_t temporaryCurrentLimit_mA() const;      // requested value after rounding; 0 when inactive
    unsigned long msSinceLimitConfirmed() const;    // ULONG_MAX if never confirmed
    uint8_t lastLimitFlags() const;                 // flags of the last 0x2015 reply
    void setLimitRefreshInterval(unsigned long ms); // clamped to [kMinRefreshMs, kMaxRefreshMs]
private:
    VeDirectArduino _link;
    // scheduler state
};
```

Rules:

1. Write gate: no HEX write of any kind is sent while `writesAllowed()` is false.
2. Written registers and values are limited to: 0x0200 with 1 or 4 (1 byte); 0x200E with 0x05 or 0x00 (1 byte); 0x2015 with the limit (2 bytes). The class never writes 0xEDF0, 0xEDE8, 0x0202, or 0x0004. It has no generic HEX write and no access to `_link`.
3. Put `static_assert((VeDirectOrionRegisters::NETWORK_MODE_EXTERNAL_CONTROL & VeDirectOrionRegisters::NETWORK_MODE_BMS_BIT) == 0, "BMS bit must never be set");` in the `.cpp` file.
4. `loop()` calls `_link.loop()`, then runs one scheduler step. At most one HEX request is in flight. Priority when idle: charger command, then release write, then limit refresh. Keep the step in one private method that tries its sources in order; S7 adds a polling source after these three.
5. `requestChargerEnabled(on)`: returns false if `writesAllowed()` is false or a charger command is pending. Otherwise the status becomes CMD_PENDING and one Set of 0x0200 is sent when the link is free. Reply OK gives CMD_OK. FLAGS, ERROR, or TIMEOUT gives CMD_FAILED. No retry.
6. `setTemporaryCurrentLimit(mA)`: returns false if `mA > kMaxLimit_mA`. The register value is `mA / 100` (rounded down, so the limit is never above the request). A new or changed value sets the state to PENDING and makes a refresh due, but not sooner than `kMinSequenceGapMs` after the previous sequence started. The same value again changes nothing.
7. Refresh sequence: Set 0x200E = 0x05; on OK, Set 0x2015 = value; on OK, record the confirmation time, set the state to ACTIVE, and schedule the next sequence `refresh interval` later. Any other result schedules a new sequence after `kRetryMs` and leaves the state as it is.
8. While the state is ACTIVE and `kLimitLostAfterMs` has passed since the last confirmation, the state becomes LOST. Refresh attempts continue. A confirmed sequence returns it to ACTIVE.
9. While `writesAllowed()` is false, a requested limit stays PENDING and nothing is sent.
10. `clearTemporaryCurrentLimit()`: from INACTIVE it does nothing. Otherwise refresh stops, the state becomes RELEASING, and a Set of 0x200E = 0x00 is sent (not sent while `writesAllowed()` is false). Reply OK gives INACTIVE. On any other result the Set is sent again after `kRetryMs`. If no reply OK arrives within `kDeviceLimitTimeoutMs` of the clear call, the state becomes INACTIVE and the retries stop.
11. The blocking reads call `_link.hexGet` or `_link.getFirmwareVersion24`. `readStoredCurrentLimit_mA` multiplies the 0.1 A register value by 100.
12. Header comment block, in these words or close to them: "The temporary limit can only reduce current below the stored limit (register 0xEDF0). It ends 60 s after the last refresh, at a controller reset, or when the cable is removed, and the charger then returns to its stored limit. Protect the supply with the stored limit set in VictronConnect. Do not use the temporary limit as a safety function." Also state: persistence of register 0x0200 is not documented, so call `requestChargerEnabled()` on a state change only; none of this is hardware-validated.

Required tests. Decode transmitted frames with `VeDirectHexProtocol` as `decodeTxFrames` does in `test/test_hex_protocol/test_hex_protocol.cpp`. Synthetic Orion block: `PID 0xA3F0`, `FWE 0112FF`, `SER# SYNTHETIC00`, `V 13420`, `I 32000`, `P 429`, `DC_IN_V 1412`, `DC_IN_I 325`, `DC_IN_P 459`, `CS 3`, `OR 0x00000000`, `ERR 0`. Reply frames are built with a `makeHexFrame` helper.

- Telemetry and units: `inputVoltage_mV()` is 14120, `inputCurrent_mA()` is 32500, `firmwareVersion24()` is 0x0112FF, `deviceMode()` state is never; `CS 11` equals `VeDirectArduino::CS_POWER_SUPPLY`; `OR 0x00000004` has `VeDirectOffReason::DEVICE_MODE` set.
- Write gate: before any block, and after a block with PID 0xA389, `setTemporaryCurrentLimit(20000)` leaves the state PENDING and TX empty for 120 s of simulated time; `requestChargerEnabled(false)` returns false. With `requireProductMatch(false)` the writes go out.
- Limit, normal: after the Orion block, `setTemporaryCurrentLimit(20000)` sends a Set of 0x200E with value 0x05 and length 1; after its reply, a Set of 0x2015 with value 200 and length 2; after its reply, the state is ACTIVE.
- Refresh: over 60 s of simulated time with replies supplied, the pair repeats about every 15 s, never more than 30 s apart, and nothing else is transmitted.
- Expiry: with no replies after ACTIVE, the state is still ACTIVE 54 s after the last confirmation and is LOST at 56 s; attempts continue every 2 to 3 s; a later confirmed pair returns the state to ACTIVE.
- Never confirmed: the state stays PENDING and never becomes ACTIVE or LOST.
- Value change while ACTIVE: the state becomes PENDING, a new pair with the new value starts within 2 s, then ACTIVE.
- Rounding and range: 19990 mA writes 199; 50001 mA returns false and sends nothing.
- Parameter error: a 0x2015 reply with flags 0x04 does not give ACTIVE; `lastLimitFlags()` is 0x04.
- Clear: a Set of 0x200E with value 0x00; reply gives INACTIVE; no later 0x2015 or 0x200E write over 60 s. Without a reply, the Set repeats every 2 to 3 s, the state is RELEASING until 60 s after the clear call, then INACTIVE with no further writes.
- Charger command: `requestChargerEnabled(false)` sends exactly one Set of 0x0200 with value 4 and length 1; reply gives CMD_OK. `true` sends value 1. With no reply the status is CMD_FAILED after the timeout and the TX frame count is still one. No frame for register 0x0202 is ever sent.
- Global TX audit over every scenario above: each Set frame targets 0x0200, 0x200E, or 0x2015 only; each 0x200E value is 0x00 or 0x05.
- Text during control: with a limit active and replies inserted in the middle of Text blocks, every block commits (`invalidBlockCount()` is 0) and telemetry ages stay under 2 s of simulated time.
- Non-blocking: `flushCount()` stays 0, and each `loop()` call advances the mock clock by fewer than 20 ms.
- `readFirmwareVersion` returns 0x0112FF for `:702010000FF120139\n`. `readStoredCurrentLimit_mA` returns 32000 for a Get reply of 320 on 0xEDF0, and sends a Get, not a Set.

Acceptance:

- `pio test -e native -f test_orion_xs 2>&1 | tail -n 40` reports 0 failures.
- `grep -nE "EDF0|BATTERY_MAX_CURRENT" src/VeDirectOrionXS.cpp` shows the register only in `readStoredCurrentLimit_mA` (a Get).
- `grep -nE "0x08|BMS_BIT" src/VeDirectOrionXS.cpp` shows only the `static_assert`.
- `grep -nE "delay\(|flush\(|while *\(.*millis" src/VeDirectOrionXS.cpp` prints nothing.
- `pio ci --lib="." --board=esp32dev examples/BasicTelemetry/BasicTelemetry.ino 2>&1 | tail -n 40` ends with `[SUCCESS]`.

Out of scope: any other `src/` file, charge-profile registers, voltage set-point 0x2001, remote sense registers, HEX polling (S7), examples, README.

### S7: Orion XS HEX polling

Read section 3 first.

- Goal: Add opt-in periodic HEX Get requests to `VeDirectOrionXS` for values that Text does not carry, and as a second source for those it does, with state and age on every value.
- Files:
  - modify `src/VeDirectOrionXS.h`, `src/VeDirectOrionXS.cpp`
  - create `test/test_orion_poll/test_orion_poll.cpp`
- Depends on: S6
- Wave: 4
- Model: opus
- Review tier: R2 (changes device-control scheduling; interacts with limit release)
- Test targets: `pio test -e native -f test_orion_poll`, `pio test -e native -f test_orion_xs`
- Contract tests: none

Interfaces consumed: the scheduler, write gate, and limit states of `VeDirectOrionXS` (S6); `VeDirectArduino::hexRequestGet`, `hexRequestStatus`, `hexRequestRegister`, `hexRequestValue`, `hexRequestFlags`, `onAsync` (S4); `VeDirectOrionRegisters` (S2); `VeReading`, `VeDirectFieldState`, `VeDirectFields::kAgeNever` (S1).

Interface exposed (additions to `class VeDirectOrionXS`):

```cpp
enum PollItem : uint16_t {
    POLL_NONE                = 0x0000,
    POLL_CHARGER_TEMPERATURE = 0x0001,
    POLL_DEVICE_MODE         = 0x0002,
    POLL_OFF_REASON          = 0x0004,
    POLL_DEVICE_STATE        = 0x0008,
    POLL_ERROR_CODE          = 0x0010,
    POLL_INPUT_VOLTAGE       = 0x0020,
    POLL_INPUT_CURRENT       = 0x0040,
    POLL_INPUT_POWER         = 0x0080,
    POLL_OUTPUT_VOLTAGE      = 0x0100,
    POLL_OUTPUT_CURRENT      = 0x0200,
    POLL_OUTPUT_POWER        = 0x0400,
    POLL_STORED_LIMIT        = 0x0800,
    POLL_NETWORK_MODE        = 0x1000,
    POLL_ACTIVE_LIMIT        = 0x2000,
    POLL_STATUS      = 0x0007,   // temperature, device mode, off reason
    POLL_TELEMETRY   = 0x07F8,   // state, error, input and output V, I, P
    POLL_LIMIT_CHECK = 0x3800,   // stored limit, network mode, active limit
    POLL_ALL         = 0x3FFF
};
enum : unsigned long {
    kDefaultPollMs = 5000UL, kMinPollMs = 1000UL, kMaxPollMs = 60000UL, kPollGapMs = 200UL
};

void setPolling(uint16_t items, unsigned long intervalMs = kDefaultPollMs);  // POLL_NONE stops
uint16_t pollingItems() const;
VeReading polled(PollItem item) const;      // exactly one item bit; unit per the table below
uint32_t pollFailureCount() const;          // poll requests that ended in ERROR or TIMEOUT

VeReading chargerTemperature_centiC() const;   // polled(POLL_CHARGER_TEMPERATURE)
VeReading polledDeviceMode() const;            // polled(POLL_DEVICE_MODE)
VeReading polledOffReason() const;             // polled(POLL_OFF_REASON)
VeReading storedCurrentLimit_mA() const;       // polled(POLL_STORED_LIMIT)
VeReading activeCurrentLimit_mA() const;       // polled(POLL_ACTIVE_LIMIT)
VeReading networkMode() const;                 // polled(POLL_NETWORK_MODE)
```

Poll table (register names are in `VeDirectOrionRegisters`):

| Item | Register | Wire type | Stored value |
|---|---|---|---|
| `POLL_CHARGER_TEMPERATURE` | `CHARGER_TEMPERATURE` 0xEDDB | sn16, 0.01 deg C | centi-degrees C, sign-extended from 16 bits |
| `POLL_DEVICE_MODE` | `DEVICE_MODE` 0x0200 | un8 | as read |
| `POLL_OFF_REASON` | `DEVICE_OFF_REASON` 0x0207 | un32 | bit mask as read |
| `POLL_DEVICE_STATE` | `DEVICE_STATE` 0x0201 | un8 | as read |
| `POLL_ERROR_CODE` | `ERROR_CODE` 0xEDDA | un8 | as read |
| `POLL_INPUT_VOLTAGE` | `INPUT_VOLTAGE` 0xEDBB | un16, 0.01 V | mV (x10) |
| `POLL_INPUT_CURRENT` | `INPUT_CURRENT` 0xEDBD | un16, 0.1 A | mA (x100) |
| `POLL_INPUT_POWER` | `INPUT_POWER` 0xEDBC | un32, 0.01 W | mW (x10) |
| `POLL_OUTPUT_VOLTAGE` | `OUTPUT_VOLTAGE` 0xED8D | un16, 0.01 V | mV (x10) |
| `POLL_OUTPUT_CURRENT` | `OUTPUT_CURRENT` 0xED8F | un16, 0.1 A | mA (x100) |
| `POLL_OUTPUT_POWER` | `OUTPUT_POWER` 0xED8E | un32, 0.01 W | mW (x10) |
| `POLL_STORED_LIMIT` | `BATTERY_MAX_CURRENT` 0xEDF0 | un16, 0.1 A | mA (x100). Get only |
| `POLL_NETWORK_MODE` | `NETWORK_MODE` 0x200E | un8 | as read |
| `POLL_ACTIVE_LIMIT` | `CHARGE_CURRENT_LIMIT` 0x2015 | un16, 0.1 A | mA (x100) |

Rules:

1. Polling is off after construction. `setPolling()` clamps `intervalMs` to `[kMinPollMs, kMaxPollMs]` and ignores bits outside `POLL_ALL`. `setPolling(POLL_NONE)` stops polling; stored values stay and age.
2. Polling sends Get requests only. It never sends a Set.
3. No poll request is sent while `writesAllowed()` is false. A Get sent to the wrong device can pause that device's Text output.
4. Polling is the fourth and last source in the S6 scheduler step. A poll request starts only when no HEX request is in flight, no charger command is waiting, no release write is due, and no limit refresh is due. A poll request already in flight is allowed to finish.
5. No poll request is sent while `limitState()` is `LIMIT_RELEASING`.
6. A poll cycle requests the enabled items in ascending bit order, one request at a time, with at least `kPollGapMs` between the end of one poll request and the start of the next. A new cycle starts `intervalMs` after the previous cycle started, or when the previous cycle ends if that is later.
7. Result handling: OK converts the value as in the table, sets the slot VALID, and stamps it. FLAGS sets the slot `VE_STATE_UNAVAILABLE` with value 0 and stamps it. ERROR or TIMEOUT leaves the slot as it is and adds 1 to `pollFailureCount()`. In every case the cycle goes to the next item.
8. Async frames: register a callback with `_link.onAsync` in `begin()` and `attach()`. An async frame whose register is in the table updates that slot as an OK reply does, whether or not the item is enabled. Other async frames are dropped.
9. `polled()` returns a reading with state `VE_STATE_NEVER` and `ageMs == VeDirectFields::kAgeNever` for an argument that is not exactly one item bit, and for a slot never filled.
10. The S6 behavior is unchanged. `test/test_orion_xs/test_orion_xs.cpp` must pass without modification.
11. Add to the class header comment: Text is the primary telemetry source and polling is optional; it is not documented whether Get requests restart the charger's 60 s limit timeout, which is why polling stops during release; `LIMIT_LOST` means "not confirmed", and `networkMode()` and `activeCurrentLimit_mA()` give the charger's own view when `POLL_LIMIT_CHECK` is enabled; register values are stored as read, with no "not available" sentinel handling, because the Orion document defines none for these registers.

Required tests (`test/test_orion_poll/test_orion_poll.cpp`; same helpers and synthetic Orion block as `test/test_orion_xs/test_orion_xs.cpp`):

- Off by default: 60 s of simulated time with Text blocks and no control calls gives an empty TX buffer.
- Gate: with polling enabled, nothing is sent before a block with PID 0xA3F0 arrives, or after a block with PID 0xA389.
- Cycle: with `setPolling(POLL_STATUS, 5000)` and replies supplied, the TX frames are Get requests for 0xEDDB, 0x0200, 0x0207 in that order, at least 200 ms apart, and the cycle repeats about every 5 s.
- Conversion: a 0xEDDB reply of 0x0BB8 gives 3000; a reply of 0xFF38 gives -200; 0xEDBB reply 1412 gives 14120 mV; 0xEDBD reply 325 gives 32500 mA; 0xEDBC reply 45900 gives 459000 mW; 0xEDF0 reply 320 gives 32000 mA; 0x0207 reply 0x00000004 is returned unchanged.
- FLAGS reply (0x01) gives an unavailable reading with value 0. A timeout leaves the earlier value, lets its age grow, and raises `pollFailureCount()` by 1.
- Priority: with a limit active and `POLL_ALL` enabled at 1000 ms, over 120 s of simulated time the 0x200E and 0x2015 Set pairs are never more than 30 s apart and the limit state stays ACTIVE.
- Charger command during a poll cycle: the Set of 0x0200 is sent before the next poll Get.
- Release: after `clearTemporaryCurrentLimit()` with no reply, no Get is sent while the state is RELEASING; polling resumes after INACTIVE.
- Async: an async frame for 0x0201 with value 5 makes `polled(POLL_DEVICE_STATE)` valid with value 5 while polling is off; an async frame for a register outside the table changes nothing.
- `polled()` with `POLL_STATUS` (three bits) returns state never.
- TX audit over every scenario in this file: polling adds no Set frame; every Set targets 0x0200, 0x200E, or 0x2015.
- Text during polling: with `POLL_ALL` at 1000 ms and replies placed inside Text blocks, every block commits and `invalidBlockCount()` is 0.
- Non-blocking: `flushCount()` stays 0 and each `loop()` call advances the mock clock by fewer than 20 ms.

Acceptance:

- `pio test -e native -f test_orion_poll 2>&1 | tail -n 40` reports 0 failures.
- `pio test -e native -f test_orion_xs 2>&1 | tail -n 40` reports 0 failures with the test file unmodified.
- `grep -nE "delay\(|flush\(|while *\(.*millis" src/VeDirectOrionXS.cpp` prints nothing.
- `grep -nE "hexRequestSet|hexSet" src/VeDirectOrionXS.cpp` shows no call inside the polling code.
- `pio ci --lib="." --board=esp32dev examples/BasicTelemetry/BasicTelemetry.ino 2>&1 | tail -n 40` ends with `[SUCCESS]`.

Out of scope: any other `src/` file, `test/test_orion_xs/`, SmartShunt polling, string registers (serial number, model name), history registers, battery temperature and voltage-sense registers, examples, README.

### S8: Examples and bench projects

Read section 3 first.

- Goal: Add three examples and a bench project for the StampS3.
- Files: create
  - `examples/SmartShunt/SmartShunt.ino`
  - `examples/OrionXS/OrionXS.ino`
  - `examples/DualStampS3/DualStampS3.ino`
  - `bench/stamps3_dual/platformio.ini`, `bench/stamps3_dual/src/main.ino`
- Depends on: S3, S5, S6, S7
- Wave: 5
- Model: sonnet
- Review tier: R1 (the Orion example must not write in a loop)
- Test targets: compile checks in Acceptance
- Contract tests: none

Interfaces consumed: the full public interfaces of `VeDirectSmartShunt` (S5) and `VeDirectOrionXS` (S6, S7) as declared in `src/VeDirectSmartShunt.h` and `src/VeDirectOrionXS.h`; the CI marker line from S3.

Requirements:

1. Style: follow `examples/BasicTelemetry/BasicTelemetry.ino` (header comment with wiring, `Serial` at 115200, `F()` strings).
2. `SmartShunt.ino`: `Serial1`, `begin()`. Print voltage, current, power, SOC, consumed Ah, and time-to-go once per second. Print `n/a` when a reading is not valid, `stale` when it is older than 5 s, and `infinite` for time-to-go -1. Show the two-block history values once per minute. Must compile on all four CI boards.
3. `OrionXS.ino`: `Serial1`, `begin()`. Print input and output values, charge state, and off reason. Serial console commands, one character each: `0` charger off, `1` charger on, `l` set a 10 A temporary limit, `c` clear it, `s` read and print the stored limit, `p` turn HEX polling on (`POLL_STATUS | POLL_LIMIT_CHECK`) or off. Print `limitState()` on change. When polling is on, print the charger temperature and the charger's own network mode and active limit, with `n/a` for readings that are not valid. Each command makes one request; no Set is sent from a timer or from `loop()` directly. The header comment repeats the "not a safety function" text from S6 rule 12. Must compile on all four CI boards.
4. `DualStampS3.ino`: the first line of the file, before the header comment, is `// VEDIRECT-CI-BOARDS: m5stack-stamps3`. Pin constants at the top: SmartShunt on G4 and G5 (`Serial1`), Orion XS on G1 and G2 (`Serial2`), each with the comment "RX/TX orientation and port wiring not verified: confirm on the bench". Start each port with `SerialN.begin(19200, SERIAL_8N1, rxPin, txPin)`, then call `attach(SerialN)`. Enable `setPolling(VeDirectOrionXS::POLL_STATUS)` on the Orion and include the charger temperature in the output. Print one combined status line per second. State in the header that `Serial` is the native USB port when built with `-DARDUINO_USB_CDC_ON_BOOT=1`, and that each VE.Direct link should have its own galvanic isolator.
5. `bench/stamps3_dual/platformio.ini`: copy the layout of `bench/feather_v2_basic/platformio.ini` with `board = m5stack-stamps3`, `lib_deps = symlink://../..`, `build_flags = -DARDUINO_USB_CDC_ON_BOOT=1`, `monitor_speed = 115200`. `src/main.ino` is a copy of `DualStampS3.ino`.
6. No example claims hardware validation. No example writes register 0xEDF0.

Acceptance (each ends with `[SUCCESS]`):

- `pio ci --lib="." --board=m5stack-stamps3 --project-option="build_flags=-DARDUINO_USB_CDC_ON_BOOT=1" examples/DualStampS3/DualStampS3.ino 2>&1 | tail -n 40`
- `pio ci --lib="." --board=m5stack-stamps3 --project-option="build_flags=-DARDUINO_USB_CDC_ON_BOOT=1" examples/OrionXS/OrionXS.ino 2>&1 | tail -n 40`
- `pio ci --lib="." --board=blues_swan_r5 examples/SmartShunt/SmartShunt.ino 2>&1 | tail -n 40`
- `pio ci --lib="." --board=blues_swan_r5 examples/OrionXS/OrionXS.ino 2>&1 | tail -n 40`
- `pio ci --lib="." --board=esp32dev examples/SmartShunt/SmartShunt.ino 2>&1 | tail -n 40`
- `sed -n 1p examples/DualStampS3/DualStampS3.ino` prints the marker line.
- `diff examples/DualStampS3/DualStampS3.ino bench/stamps3_dual/src/main.ino` prints nothing.

Out of scope: `src/`, tests, CI, README, existing examples and bench projects.

### S9: Documentation and metadata

Read section 3 first.

- Goal: Document the new devices, units, validity, isolation, and current-limit behavior, and give the user a bench-test checklist.
- Files:
  - modify `README.md`, `keywords.txt`, `library.properties`, `CLAUDE.md`, `VeDirect_Arduino_Spec.md`
  - create `docs/BENCH_CHECKLIST.md`
- Depends on: S1, S4, S5, S6, S7
- Wave: 5
- Model: sonnet
- Review tier: R1 (the text makes safety-relevant statements)
- Test targets: none; run the acceptance commands
- Contract tests: none

Interfaces consumed: public names in `src/VeDirectFields.h`, `src/VeDirectArduino.h`, `src/VeDirectSmartShunt.h`, `src/VeDirectOrionXS.h`, `src/VeDirectDeviceRegisters.h`. Read those headers; document only names that exist in them.

README requirements (keep the existing structure and the MPPT content; add or update these parts):

1. Intro and status: three device families. MPPT status unchanged. SmartShunt and Orion XS marked "implemented from Victron documents; tested with synthetic frames only; not hardware-validated".
2. Supported hardware table: add SmartShunt 500 A, 1000 A, 2000 A (PID 0xA389, 0xA38A, 0xA38B) and Orion XS 12/12-50A (0xA3F0); Orion XS 1400 (0xA3F1) as accepted but untested.
3. Quick start for each device class, including a `valid()`/`fresh()` check before SOC is used.
4. Field validity and age: the three states; `---` makes one field unavailable and keeps the block; any other malformed numeric value rejects the whole block (count in `invalidBlockCount()`); time-to-go -1; the rule "never treat an invalid reading as 0"; and `fresh(maxAgeMs)`.
5. Multi-block behavior: blocks are merged; behavior change for `data()` (a field that stops arriving keeps its last value; use `field(id)` for age).
6. Units table: label, wire unit, accessor, accessor unit, for every SmartShunt and Orion accessor. Include SOC in per mille (1000 = 100.0 %), `DC_IN_V` 0.01 V, `DC_IN_I` 0.1 A, `H17`/`H18` 0.01 kWh to Wh, and HEX SOC register 0x0FFF in 0.01 % (BMV document; not confirmed on a SmartShunt).
7. HEX: the non-blocking request API with a short example; the blocking calls and their worst-case wait (two timeouts); Text behavior per device: Orion XS always sends Text; BMV-class devices and MPPT firmware below 1.53 pause Text while HEX queries arrive, which is why the SmartShunt class sends nothing.
8. Orion XS control: on/off uses register 0x0200 only (1 on, 4 off), persistence unknown, call on change only; firmware version comes from `FWE` or register 0x0102, not `getFirmwareVersion()`; `setCharger()` and `setChargeCurrentLimit()` are MPPT methods and must not be used for dynamic control (0xEDF0 is stored in flash).
9. Temporary current limit: registers 0x200E = 0x05 and 0x2015; refresh every 15 s; 60 s expiry; effective limit is the lower of 0x2015 and 0xEDF0; the state values; the product-ID write gate; bit 3 of 0x200E is never set and why. A separate note with this meaning: the temporary limit is not a safety function; the supply is protected by the stored limit set in VictronConnect.
10. Orion XS HEX polling: off by default; `setPolling()` with the item groups; the poll table with register, unit, and accessor; values carry state and age; Get only; lowest priority; stops during limit release; the product-ID gate applies; it is not documented whether Get requests restart the 60 s limit timeout, so `LIMIT_LOST` means "not confirmed" and `POLL_LIMIT_CHECK` gives the charger's own view; the SmartShunt class has no polling and why.
11. UART and pins: `begin()` calls `serial.begin(baud)`; `attach(Stream&)` uses a port the sketch started; ESP32 example with `Serial1.begin(19200, SERIAL_8N1, rx, tx)`; note that arduino-esp32 2.0.17 and the core in PlatformIO `espressif32` 9.0.0 keep earlier pins on `begin(baud)` (source read) and other core versions are not verified, so `attach()` is the recommended path for custom pins; StampS3 board ID `m5stack-stamps3` and the `-DARDUINO_USB_CDC_ON_BOOT=1` flag for USB debug output.
12. Isolation: the library has no electrical role. Recommend one galvanic isolator per VE.Direct link when one controller connects to more than one Victron device, and state that this is a recommendation to confirm with the Victron manuals. Do not state grounding facts that are not in a Victron document.
13. Examples table and bench-project table: add the three examples and `bench/stamps3_dual`.
14. Testing: host tests cover the items in section 6 of this plan; all frames are synthetic; link to `docs/BENCH_CHECKLIST.md`. Update the CI sentence to four boards.

`docs/BENCH_CHECKLIST.md`: a table per section with columns Step, Action, Expected, Observed, Pass/Fail. Start with a results header (date, device firmware, library commit) and the note "Redact serial numbers before committing results". Required steps:

- SmartShunt: blocks arrive within 3 s; record which labels arrive in which block; unsynchronised shunt gives invalid SOC, CE, TTG; after synchronisation SOC, current sign, power, and consumed Ah match VictronConnect; time-to-go is infinite when not discharging; `T`, `VS`, `VM`, `DM` follow the aux setting; `H1`..`H18` match VictronConnect history; PID and FW; one-hour run with `invalidBlockCount()` and largest field age recorded; if `invalidBlockCount()` is not 0, capture one rejected block and name the label that caused it.
- Orion XS, read: Text labels present, including whether `MODE` is sent; PID 0xA3F0; `FWE` equals register 0x0102; raw reply to the App Version command (`:352`) recorded; raw reply to a bad-checksum frame recorded (nibble 2 expected); Text block count during 5 minutes of one HEX request per second.
- Orion XS, on/off: off gives `CS 0` and `OR` bit 0x4; on resumes; power-cycle while off and record whether it stays off; Get of 0x0202 recorded (unknown-id flag expected).
- Orion XS, limit: stored limit read equals VictronConnect; 10 A temporary limit holds measured output at or under 10 A and `CS` stays bulk or absorption; a temporary limit above the stored limit does not raise current; stop the refresh and time the return to the stored limit (about 60 s expected); 30-minute run at the default refresh with the state ACTIVE throughout; after release, 0x200E reads 0, 0xEDE8 reads 0, 0xEDF0 is unchanged, and error 67 is absent.
- Orion XS, polling: `POLL_ALL` at 1 s for 30 minutes with Text block count, `invalidBlockCount()`, and `pollFailureCount()` recorded; each polled value compared with VictronConnect or a meter; which registers answer with a flag; raw Get reply for 0x2015 when no limit is set; whether async (`:A`) frames start after HEX traffic and for which registers; with a limit active, stop the refresh but keep polling and time the return to the stored limit (this shows whether Get requests keep the limit alive).
- StampS3 and StamPLC: RX/TX orientation on G4/G5 and G1/G2; whether Port A pins have I2C pull-ups or shared devices; three UARTs plus USB debug together; both devices for 24 hours.

Other files:

- `keywords.txt`: add the new class names (KEYWORD1), public method names (KEYWORD2), and enum constants (LITERAL1). Tab-separated, as the existing lines.
- `library.properties`: update `sentence` and `paragraph` to name MPPT, SmartShunt, and Orion XS without a validation claim for the new devices; set `includes=VeDirectArduino.h,VeDirectSmartShunt.h,VeDirectOrionXS.h`. Do not change `version`.
- `CLAUDE.md`: in "Project commands", add `m5stack-stamps3` to the compile-check board list and replace the source-to-test mapping line with the mapping table from section 3 of this plan, written as one line.
- `VeDirect_Arduino_Spec.md`: add one note under the title: the spec describes the v0.1 MPPT design; multi-device behavior is documented in `README.md`. In section 3.2, after the sentence that says any other value invalidates the frame, add: the value `---` is the exception; it marks that one field unavailable and the frame is kept. No other change.

Acceptance:

- `grep -c "not a safety function" README.md` prints 1 or more.
- `grep -n "hardware-validated" README.md` shows the SmartShunt and Orion XS status text.
- `grep -nE "m5stack-stamps3" README.md CLAUDE.md` prints matches in both files.
- `grep -c "|" docs/BENCH_CHECKLIST.md` prints 40 or more.
- `grep -n "^version=0.1.0" library.properties` prints one line.
- For each method name added to `keywords.txt`: `grep -rn "<name>" src/` finds it.
- `grep -nE "HQ[0-9]{4}" README.md docs/BENCH_CHECKLIST.md` prints nothing.

Out of scope: `src/`, tests, examples, CI, version bump, changelog, tag, release.

## 5. Integration notes

| Touchpoint | Slices | Integrator check |
|---|---|---|
| `VeDirectTextParser::parse(b, nowMs)` and `fields()` | S1, S4 | The link passes a `millis()` sample; field ages seen through `VeDirectArduino::field()` rise with the mock clock |
| Mock `Stream` base | S2, S4, S5, S6 | `attach()` compiles against `Stream&`; existing `test_hex_protocol` file is unmodified and passes |
| `VeDirectDeviceRegisters.h` | S2, S4, S6 | Included once from `VeDirectArduino.h`; S6 uses the named constants, not literals; values match the S2 table |
| Response nibbles 2 and 3 | S2, S4 | Blocking and non-blocking paths both end at once on these replies |
| HEX request API | S4, S6 | Names and status values in S6 match the header from S4 |
| Orion scheduler | S6, S7 | Polling is the last source; `test_orion_xs` passes unmodified after S7; no Get is sent during RELEASING |
| CI marker `VEDIRECT-CI-BOARDS:` | S3, S8 | `DualStampS3.ino` line 1 carries the marker; the CI loop skips it for the three other boards |
| Public names in documentation | S4, S5, S6, S7, S9 | Every method named in `README.md` and `keywords.txt` exists in `src/` |
| `CLAUDE.md` mapping | S9 | Mapping line matches the test directories that exist |
| Repository hygiene | all | `git grep -nE "HQ[0-9]{4}"` prints nothing; no new e-mail address or name; no "validated" claim for the new devices |

Final integration, in order:

1. Apply Deferred items from `PROGRESS.md`.
2. `FULL_SUITE_OK=1 pio test -e native 2>&1 | tail -n 40`. Expected test directories: `test_fields`, `test_text_parser`, `test_hex_protocol`, `test_link`, `test_smartshunt`, `test_orion_xs`, `test_orion_poll`.
3. Compile checks: all seven examples for `m5stack-stamps3` with the CDC flag; `BasicTelemetry`, `SmartShunt`, and `OrionXS` for `blues_swan_r5` and `esp32dev`.
4. Push and read the CI result for the pushed commit (`gh api repos/osh-labs/VE.Direct_mppt_arduino/commits/<sha>/check-runs`). CI covers the full 4-board matrix.
5. Do not open a PR, tag, or release. Report to the user.

## 6. Acceptance criteria trace

| Criterion from the task | Covered by |
|---|---|
| Existing API, examples, and tests still work | C4, C7; S1, S2, S4 acceptance; final compile checks |
| SmartShunt exposes no write convenience methods | S5 rule 1, compile-time check, grep |
| Host test: multi-block merge | S1, S4, S5 |
| Host test: `---` | S1, S5 |
| Host test: negative values, TTG -1 | S1, S5 |
| Host test: bad checksum in one block | S1, S5 |
| Host test: HEX interleaved with Text | S1, S4, S6, S7 |
| Host test: Orion frames | S1, S6 |
| Host test: limit refresh and expiry | S6; S7 (refresh keeps priority over polling) |
| Orion XS HEX polling (added by the user, 2026-12-25) | S7; shown in S8; documented in S9 |
| Examples: SmartShunt, Orion XS, both on one ESP32-S3 | S8 |
| CI compiles for an ESP32-S3 board | S3 (`m5stack-stamps3`) |
| README: devices, units, validity, isolation, limit behavior | S9 |
| Synthetic frames labeled; no hardware-validation claim; bench checklist | C5, C6; S9 |

## 7. Open items for the user

1. Decisions D1 to D14 were approved on 2026-12-25. D2 was amended afterwards (revision 3) to follow the malformed-value rule on `main`. Tell the orchestrator if the earlier wording is wanted instead; it would need changes to tests merged on `main`.
2. D6: off value 4. The Orion document allows 0 or 4. Say if 0 is preferred.
3. D9: the write gate needs the Orion to send `PID` in Text. The documents say it does. If the bench shows otherwise, `requireProductMatch(false)` is the workaround.
4. Orion XS HEX polling is now in the plan (S7). Still not in this plan: SmartShunt HEX reads (they can pause its Text output) and string registers (serial number, model name). Ask if either is wanted.
5. Version number and changelog are left for the release step.
