# vikzar-pod-firmware

ESP-IDF / FreeRTOS / NimBLE firmware skeleton for the Vikzar Universal Pod
and EMG Band, implementing the three documents in `vikzar-ai/docs` that
were designated authoritative for this phase:

- `docs/development/VDPP_v1.0.md`
- `docs/architecture/11_PRODUCTION_BLE_GATT_SPECIFICATION.md`
- `docs/architecture/12_ESP32_FIRMWARE_ARCHITECTURE.md`

This is a new, isolated project. Nothing in `vikzar-ai` or `vikzar-app`
was modified to build it — both are treated as read-only.

## Hardware source of truth

As of this phase, the production PCB schematic (`PCB.sch`) is the source
of truth for MCU and pinout, superseding
`12_ESP32_FIRMWARE_ARCHITECTURE.md`'s ESP32-C3 assumption wherever they
differ. Confirmed final on-schematic:

- **MCU: ESP32-S3-MINI-1-N8** (8 MB flash), not ESP32-C3.
- **BMI270 + ADXL372**, both present, sharing one SPI bus with
  independent chip-selects — the dedicated high-g impact sensor
  previously flagged as an unresolved BOM gap
  (`PRODUCTION_ARCHITECTURE.md` §10.3) is real hardware on this board.
- **MAX17048** battery fuel gauge over I2C — not the ADC-voltage-divider
  approach `12_ESP32_FIRMWARE_ARCHITECTURE.md` assumed.
- **TP4056 + DW01A + FS8205A** charge/protection front-end.

This resolves the IMU-part-selection blocker from
`HARDWARE_READINESS_REVIEW.md` §1.1 (BMI270 — matches what was already
recommended there) and the flash-size open item from
`MANUFACTURING_CONFIGURATION.md` §5.3. It does **not** change the VDPP
wire protocol, BLE GATT structure, or anything else in
`FINAL_IMPLEMENTATION_ROADMAP.md` §2 — MCU family and IMU part choice
don't affect protocol design, only which low-level peripheral driver code
talks to which pins. `sdkconfig.defaults` and
`components/vikzar_config/include/vikzar_config.h` have been updated to
match (target, flash size, SPI/BMI270 GPIO assignments); the four
existing architecture documents are unchanged, since they remain correct
at the level they describe.

## Phase 1 status: BMI270 driver

`components/bmi270/` implements initialization, register configuration
(+-16g / +-2000 deg/s, matching VDPP_v1.0.md exactly), and raw accel+gyro
reading, per `docs/FINAL_IMPLEMENTATION_ROADMAP.md`'s Phase 1. Split the
same way `vdpp` and `vikzar_state_machine` are: `bmi270_core.c` is pure
C99 against a `bmi270_bus_if_t` function-pointer abstraction (mirroring
Bosch's own `bmi2_dev` pattern) and is host-tested today (9/9 tests,
`tools/host_tests/run.sh`); `bmi270_spi.c` is the ESP-IDF `spi_master`
glue, unverified against a real toolchain like the rest of this repo's
ESP-IDF-facing code.

**One real external dependency remains**: BMI270 requires Bosch's own
~8 KB configuration-file blob to be uploaded during init, and that blob
is Bosch's data, not reproduced in this repo
(`components/bmi270/include/bmi270_config_file.h` declares it as an
`extern` the build will fail to link without — deliberately, rather than
shipping a fabricated substitute that would compile but not work). Add
`bmi270_config_file.c` with the real bytes before first hardware
bring-up. Not implemented yet: BLE streaming integration (out of scope
for this phase), FSR/EMG drivers (Phases 2-3), and BMI270's INT1/INT2
pins are wired but unconfigured (this driver polls on a timer, matching
`vikzar_tasks`' existing design, rather than using interrupt-driven
reads).

## Phase 4 status: MAX17048 driver

`components/max17048/` implements initialization, and reading battery
voltage/state-of-charge/charge-rate with retry-wrapped error handling,
per `docs/FINAL_IMPLEMENTATION_ROADMAP.md`'s Phase 4 — same split as
BMI270: `max17048_core.c` is pure C99 against a `max17048_bus_if_t`
abstraction (host-tested, 13/13 tests, `tools/host_tests/run.sh`,
including retry-then-succeed and retry-exhaustion cases specifically);
`max17048_i2c.c` is the ESP-IDF `driver/i2c.h` glue, unverified against a
real toolchain.

Unlike BMI270, MAX17048 needs no external vendor blob — it's self-
configuring at power-on, so this driver has no equivalent open
dependency. Two board-wiring facts couldn't be confirmed from the
schematic text the way BMI270's pins could (see
`components/vikzar_config/include/vikzar_config.h`): MAX17048's ALERT
pin's GPIO, and its QSTRT pin's wiring. Rather than guess either, this
driver reads alert state over I2C (CONFIG register) instead of the
physical ALERT pin, and triggers quick-start (an explicit opt-in call,
not automatic — see `max17048_quick_start()`'s doc comment for why) via
the I2C MODE-register command instead of the physical QSTRT pin — both
documented in code as deliberate workarounds, not silent assumptions.
Also out of scope by design: MAX17048's STATUS register alert-*cause*
decoding (only the single ALRT "an alert fired" flag is used, see
`max17048_regs.h`), and TP4056's separate CHRG/STDBY charge-controller
pins (a different chip's status signals, not part of this driver).

## PCB revision update

Per the PCB designer, after the original schematic: external SDA/SCL
pull-ups added (`max17048_i2c.c` updated — internal pull-ups disabled,
was previously a "no schematic evidence either way" fallback), a
physical ON/OFF slide switch added (assumed mechanical/no GPIO — see
`vikzar_config.h` if that assumption turns out wrong), TP4056's charge
current resistor adjusted for a 500-800 mAh cell (analog-only, no
firmware implication), and NTC battery-temperature sensing planned via
an ESP32 ADC input (2-wire connector preserved) — **not implemented
anywhere in this repo yet**, since no GPIO/net evidence for it has been
confirmed from any schematic reviewed so far. No constant was invented
for it.

## Phase 2 status: FSR driver

`components/fsr/` implements all three FSR channels, ESP32-S3 ADC1
configuration, 16x oversample-and-average noise reduction, an identity-
default calibration hook, and clamping to VDPP's exact 0-4095 contract,
per `docs/FINAL_IMPLEMENTATION_ROADMAP.md`'s Phase 2 — same split as
BMI270/MAX17048: `fsr_core.c` is pure C99 against an `fsr_bus_if_t`
abstraction (host-tested, 14/14 tests, `tools/host_tests/run.sh`,
covering averaging math, calibration scale/offset, clamping at both
bounds, out-of-range rejection, and the same retry-then-succeed/retry-
exhaustion cases as the other drivers); `fsr_adc.c` is the ESP-IDF
`esp_adc/adc_oneshot.h` glue (the newer recommended ADC API, unlike the
legacy `driver/i2c.h` chosen for MAX17048 — see `fsr_adc.h` for why the
two drivers made different API-generation choices), unverified against a
real toolchain.

`fsr_reading_t`'s field names/types/range are deliberately identical to
`vdpp_smart_pod_sensor_data_t`'s `fsr_1/2/3` fields — this driver's
output is meant to be assignable into a VDPP payload with zero
conversion, satisfying this phase's "VDPP encoder can consume it without
changes" requirement structurally, not just by intent. No calibration
constants were invented: `fsr_calibration_t` defaults to the identity
transform (scale=1.0, offset=0.0) per channel, matching the same
"real calibration doesn't exist yet" state already true of vikzar-ai's
own ETL calibration stage.

## ADXL372 driver status

`components/adxl372/` implements device identification (DEVID_AD/
DEVID_MST/PARTID, all three), standby-mode configuration (1600 Hz ODR —
this driver's own choice, reasoned in `adxl372_core.c` — plus DATA_RDY
mapped to INT1), raw X/Y/Z reading, and a self-test bit-toggle mechanism
— same core/glue split as every other driver here, sharing the SPI bus
already set up for BMI270 rather than reinitializing it (`adxl372_spi.c`
tolerates either driver's `spi_bus_initialize()` call running first).
Host-tested, 13/13 tests including one that specifically verifies
init's *ordering* (standby entered first, every config register written
before the final measurement-mode write), not just final register
values.

**This driver carries meaningfully lower confidence than BMI270's**,
disclosed explicitly rather than presented uniformly — ADXL372 is a far
less commonly cross-referenced part. The single highest-risk assumption
is the SPI command-byte framing (`adxl372_spi.c`/`adxl372_regs.h`):
believed to be Analog Devices' `[7-bit addr][R/W in bit 0]` convention,
distinct from BMI270's Bosch-style `[R/W in bit 7][7-bit addr]` — if
wrong, nothing on this chip will communicate at all (a loud failure, not
a silent one). The `SELF_TEST` register address/bit is the next-lowest
confidence item; the mechanism is implemented (`adxl372_set_self_test()`
toggles the bit) but no pass/fail threshold is asserted, since no
confident expected-delta value exists to check against — same "don't
invent a calibration-like constant" principle as `fsr`'s calibration
hook. FIFO is left disabled by design (no consumer task exists yet this
phase to size a watermark against); its register address is documented
for later. `adxl372_raw_sample_t`'s fields are raw 12-bit-sign-extended
counts, deliberately not scaled to g, matching this project's "raw
counts on the wire" convention.

**One finding worth flagging directly**: VDPP_v1.0.md's Smart Pod
payload has exactly one `accel_x/y/z` field set (BMI270's, ±16g) and no
field at all for ADXL372's ±200g data. This driver doesn't work around
that gap (e.g. by repurposing BMI270's existing fields) — it produces a
clean, independent output type ready for whenever VDPP is extended to
carry it. That extension is now implemented — see below.

## VDPP v1.1: closing the ADXL372 payload gap

`components/vdpp` now implements the smallest possible evolution to
carry ADXL372 data: the Smart Pod `SENSOR_DATA` payload grows from 18 to
**24 bytes** by appending `adxl372_x/y/z` (int16 LE) after the existing
9 fields — same mechanism, same reasoning, and same wire `version` byte
(`0x01`, unchanged) as the sampling-rate VDPP v1.1 already designed in
`docs/FINAL_IMPLEMENTATION_ROADMAP.md` §2 (that design remains a
separate, still-undecided proposal — this is a narrower, independent
evolution addressing only the ADXL372 gap, decoupled from it; both are
additive/appending, so adopting one doesn't preclude the other later).
Packet cadence, header, CRC, framing, `packet_type`, and the EMG Band
payload are all completely unchanged. New: `vdpp_smart_pod_sensor_data_v1_1_t`,
`vdpp_pack_smart_pod_sensor_data_v1_1()`, `vdpp_unpack_smart_pod_sensor_data_v1_1()`
— the pack/unpack functions literally call the existing v1.0 functions
for the first 18 bytes rather than reimplementing them, so the
byte-identical-prefix backward-compatibility property is mechanically
guaranteed, not just documented. 5 new host tests (71/71 passing
repo-wide now), including one that packs the same 9 fields through both
the v1.0 and v1.1 functions and asserts the first 18 bytes match
byte-for-byte, and one that decodes a v1.1 packet using only the old
v1.0 unpack function to prove an old decoder degrades gracefully rather
than breaking.

**What this requires elsewhere, and what it doesn't:**

- **Firmware packet encoder** (`task_packet_encoder.c`, not touched this
  phase): once wired up (a later phase), switches from calling
  `vdpp_pack_smart_pod_sensor_data()` to
  `vdpp_pack_smart_pod_sensor_data_v1_1()` for Smart Pod devices, feeding
  it a merged struct from `bmi270_raw_sample_t` + `fsr_reading_t` (already
  wired) + the new `adxl372_raw_sample_t` (not wired yet either). No
  change to header construction, sequence numbering, or CRC.
- **Future Python VDPP decoder** (doesn't exist yet in `vikzar-ai` —
  confirmed in earlier review, only the older, different VDPP v0.1
  decoder exists): needs to dispatch on `payload_length` for
  `SMART_POD_LEFT/RIGHT` packets — `18` → v1.0 shape (no ADXL372 data
  available that packet), `24` → v1.1 shape (decode the extra 6 bytes
  too). This dispatch-by-declared-length is the practical form the
  spec's own "future 1.x revisions may append fields... decoders must
  verify `payload_length >= expected_min_length`" rule takes here — not
  a change to any fixed-shape decoder function itself.
- **ETL pipeline** (`vikzar-ai`, not modified — this phase stayed inside
  the isolated firmware project only): needs a new domain/feature group
  for the appended ADXL372 samples once a decoder exists to feed it —
  the same "each sensor domain is independently windowed" architecture
  already established (`RawFeatureVector.groups: dict[str,
  GroupFeatureSet]`, per the earlier architecture review) needs no
  structural change to accommodate this, since it already tolerates a
  domain being present or absent per window. This is a new domain to add
  to that dict, not a redesign of it.
- **Cloud Functions, Firebase, Firestore, AI models, Flutter app: no
  changes required**, confirmed for the same reasons already established
  in `docs/SAMPLING_ARCHITECTURE.md` §7.2 and `FINAL_IMPLEMENTATION_ROADMAP.md`
  §3.5 — none of these layers see raw sensor/payload internals; Cloud
  Functions and Firestore only ever handle session-level summaries, and
  the Flutter app never touches sensor data at all by existing design
  (ADR-030). Adding a sensor domain upstream doesn't reach any of them
  differently than it already doesn't today.

## VDPP packet encoder

`components/vdpp_encoder/` combines all four Smart Pod drivers' outputs
(BMI270, FSR, ADXL372, MAX17048) with `components/vdpp` into complete,
ready-to-transmit VDPP packet byte buffers — SENSOR_DATA (v1.1, 24-byte
payload), HEARTBEAT, and DEVICE_INFO. Pure ISO C99, zero ESP-IDF
dependency, fully host-tested (12/12 tests, 83/83 repo-wide now) — this
component only reads struct fields from the four drivers' public headers,
never calls into their SPI/I2C/ADC glue, so nothing here needed a mock
bus the way the driver tests did. No BLE/transport/task dependency
either, by design: every `vdpp_encoder_build_*()` function's job ends at
a finished buffer.

This supersedes the "not touched this phase" framing in the VDPP v1.1
section above — `vdpp_encoder_build_smart_pod_sensor_data()` is now that
described integration (BMI270 + FSR + ADXL372 → v1.1 payload), just
implemented as its own standalone, transport-agnostic component rather
than inline in `task_packet_encoder.c`. Wiring `vikzar_tasks` to actually
call this encoder (replacing its current stub packing) remains separate,
not-yet-done work, along with EMG Band SENSOR_DATA (no EMG driver exists
in this repo yet to combine).

Three explicit judgment calls, documented in `vdpp_encoder.h` rather than
silently assumed:
- **One sequence counter shared across all three packet types**, not a
  separate counter per type — VDPP_v1.0.md doesn't say which, this reads
  it as the simpler option and a test proves the sharing behavior
  explicitly.
- **`device_timestamp_ms` and the state-machine/command-processor-derived
  status flag bits (RECORDING_ACTIVE, TIME_SYNCHRONIZED, SENSOR_FAULT)
  are caller-supplied, not computed here** — this encoder has no
  legitimate way to know either on its own, and guessing would be
  exactly the "invented behavior" this phase was told to avoid instead of
  documenting.
- **HEARTBEAT's `board_temperature_c` is a required explicit parameter,
  not derived from MAX17048** — MAX17048 doesn't report temperature, and
  the NTC sensor mentioned in the latest PCB revision has no driver or
  confirmed GPIO in this repo. Until one exists, callers must consciously
  choose a value; this encoder doesn't invent one on their behalf.

What IS computed automatically: `vdpp_encoder_compute_status_flags()`
derives `LOW_BATTERY` from MAX17048's SOC against the wire spec's own
15% threshold (`VDPP_LOW_BATTERY_SOC_THRESHOLD_PERCENT`, added to
`vdpp.h` — deliberately distinct from `vikzar_config.h`'s separate 3.3V
hard-shutdown threshold, a different concern) and `CHARGING` from
MAX17048's charge-state classification — both are genuinely derivable
from data this encoder already receives, unlike the three items above.

## BLE transport layer

**Important context this section exists to make explicit**: the NimBLE
GATT server, GAP/advertising/connection lifecycle, MTU negotiation, and
reconnect handling (`components/vikzar_ble/`) were **already fully
implemented in this repo's very first phase**, before any of the driver
work above — not built new this phase. Reviewed again here against the
still-unchanged `11_PRODUCTION_BLE_GATT_SPECIFICATION.md` and confirmed:
all 4 required characteristics present with correct UUIDs/properties
(VSDS Stream `7B9E0002` NOTIFY, VSDS Command & Sync `7B9E0003`
WRITE/INDICATE, VDTS Heartbeat `7B9E0011` READ/NOTIFY, VDTS Device
Metadata `7B9E0012` READ) plus standard DIS/BAS; connection parameters
(7.5-15ms interval, 2000ms supervision timeout), peripheral-initiated
247-byte MTU exchange, and disconnect-triggered re-advertising all
already match spec. Nothing in any of it is ESP32-C3-specific — NimBLE's
host-layer APIs are chip-agnostic — so the PCB revision to
ESP32-S3-MINI-1-N8 required no changes here at all, only the
already-applied `sdkconfig.defaults`/`vikzar_config.h` target correction
from an earlier phase.

**What's genuinely new this phase**: the actual integration between
`vdpp_encoder` and this transport, which didn't exist before —
`vikzar_ble_send_vdpp_packet()`, a single entry point that takes any
complete VDPP packet buffer and routes it to the correct
characteristic/mechanism automatically based on its own `packet_type`
(decoded via `vdpp_parse_packet`, so a corrupted packet is rejected, not
guessed at). The routing *decision* is deliberately extracted into pure
ISO C99 (`vikzar_ble_transport_routing.c`) so it's genuinely
host-testable, unlike the rest of `vikzar_ble` (deeply coupled to
NimBLE's callback API, not meaningfully mockable without fabricating
NimBLE's own behavior — which this phase was told not to do). 7 new host
tests (90/90 repo-wide now) using real `vdpp_encoder`-built packets as
fixtures, covering all 4 routing targets, the COMMAND_REQ-is-inbound-only
rejection, and CRC-corruption rejection.

Connection state management specifically was **already wired end-to-end
before this phase**, worth confirming rather than re-building:
`vikzar_ble`'s connection handler callback already feeds
`VIKZAR_EVENT_BLE_CONNECTED`/`_DISCONNECTED` into `vikzar_state_machine`
via `vikzar_tasks_init.c`'s `on_ble_connection_changed()`. "Reconnect
handling" from this firmware's side (the BLE peripheral) is passive
re-advertising after disconnect, already implemented — the *active*
retry-with-backoff (1s/2s/4s) that `vikzar_config.h`'s
`VIKZAR_BLE_RECONNECT_*` constants describe belongs to the future laptop-
side `BleakBLETransport` (the BLE *central*), not this firmware, per the
earlier architecture review — noted so the constant's presence here isn't
mistaken for firmware-side retry logic that doesn't exist.

## What remains before a real Smart Pod streams live packets to the Python laptop receiver

Every layer of the *logic* is now written and, where testable without
real hardware, verified: VDPP protocol (v1.0 + v1.1) → four sensor
drivers → `vdpp_encoder` → `vikzar_ble` transport routing, 90/90 host
tests passing. What's left is almost entirely about *connecting these
pieces to real execution* rather than writing more logic:

1. **`idf.py build` has never been run.** No file in this repo that
   touches ESP-IDF/NimBLE/FreeRTOS APIs — which is most of them — has
   been compiled against a real toolchain in this environment. This is
   the single largest remaining unknown; some API-surface correction on
   first build would not be surprising, exactly as disclosed throughout.
2. **`vikzar_tasks` is not wired to any of this phase's new components.**
   `task_sensor_sample.c` still calls a stub that returns zeroed data;
   `task_packet_encoder.c` still calls the old single-sample v1.0 pack
   functions directly, not `vdpp_encoder`; nothing calls
   `vikzar_ble_send_vdpp_packet()` yet. The real driver→encoder→transport
   data path has been proven piece-by-piece with synthetic test data, not
   connected end-to-end in running code.
3. **BMI270's configuration file blob is still missing** — Bosch's own
   proprietary ~8KB data, not reproducible here; the driver will fail to
   *link*, loudly, until it's supplied.
4. **No real PCB has been flashed or tested.** Every wire-level
   assumption this phase depends on — SPI/I2C framing, pin assignments,
   ADXL372's command-byte convention (this repo's single lowest-
   confidence assumption) — remains unverified against actual silicon.
5. **Provisioning, NVS migration, BLE security config, and the OTA
   partition table** remain specified but not applied to the actual
   project files, per every prior phase's disclosure.
6. **The Python laptop receiver does not exist at all.** No VDPP decoder,
   no `BleakBLETransport` wiring to real device addresses, no roster
   resolution — entirely unbuilt, explicitly out of scope for every
   phase so far including this one.
7. **Calibration is still the identity transform** for FSR (and
   equivalently absent for BMI270/ADXL372) — no real per-unit/per-mount
   calibration data exists yet anywhere in this project.

None of this is a surprise relative to what's been disclosed along the
way — it's the same short list, now easier to see clearly because the
logic layer it depends on is finally complete.

## Production architecture (read before starting sensor drivers)

Before any IMU/FSR/EMG driver work begins, see:

- [`docs/PRODUCTION_ARCHITECTURE.md`](docs/PRODUCTION_ARCHITECTURE.md) —
  device identity/provisioning, BLE advertisement, player-to-device
  association, multi-device sync, battery monitoring, connection
  recovery, firmware version management, laptop BLE architecture, and
  multi-player scaling (1/5/20/50 players), plus a final audit and
  readiness recommendation.
- [`docs/SAMPLING_ARCHITECTURE.md`](docs/SAMPLING_ARCHITECTURE.md) — a
  from-first-principles per-sensor sampling rate evaluation (IMU 200 Hz /
  FSR 100 Hz / EMG 500 Hz, not a uniform rate), batched packet framing,
  and how the ETL/AI pipeline absorbs mixed rates without a structural
  redesign.
- [`docs/MANUFACTURING_CONFIGURATION.md`](docs/MANUFACTURING_CONFIGURATION.md) —
  final GDID format and factory provisioning workflow, NVS-based
  laterality replacing `Kconfig`, the production BLE security model
  (Just Works + mandatory Secure Connections, single-bond policy,
  link-wide encryption, explicitly justified MITM posture, debug-vs-
  production build behavior), the full `vkz_prov` NVS key schema, and a
  worked flash partition table with OTA (`ota_0`/`ota_1` + rollback)
  reserved from the first manufactured unit.
- [`docs/FINAL_IMPLEMENTATION_ROADMAP.md`](docs/FINAL_IMPLEMENTATION_ROADMAP.md) —
  **the final, not-revisited decision**: VDPP v1.1 is adopted, implemented
  as the smallest possible wire change (fixed 2-sample IMU + 5-sample EMG
  bundling per packet, packet cadence and wire `version` byte unchanged
  from v1.0 — superseding `SAMPLING_ARCHITECTURE.md`'s earlier, larger
  split-packet-type sketch). Includes the exact byte layout, a full
  change/no-change matrix across every layer, and the 10-phase
  implementation roadmap (IMU driver → FSR driver → EMG driver → battery
  monitor → VDPP encoder → BLE streaming → laptop Bleak integration → ETL
  → AI → end-to-end validation) with dependencies and parallelization for
  each phase.

- [`docs/HARDWARE_READINESS_REVIEW.md`](docs/HARDWARE_READINESS_REVIEW.md) —
  **read this one last, immediately before Phase 1.** A review (not a
  new design) enumerating every remaining hardware decision across all
  four documents above and this repo's own `TODO(hardware)` markers,
  split into what must be decided before writing code (IMU part —
  recommended: BMI270, exact scale-factor match to the already-locked
  VDPP spec — ADC attenuation, battery divider constants, charge-IC
  polarity) versus what can safely wait, plus a concrete checklist gating
  each of Phases 1–4.

**Read `FINAL_IMPLEMENTATION_ROADMAP.md` first, then
`HARDWARE_READINESS_REVIEW.md` last** — the roadmap is the authoritative
sequencing document, the readiness review is the final go/no-go gate
before Phase 1 actually starts. The other three remain the architectural
record both were derived from. Per the readiness review, the one true
blocker before Phase 1 (IMU driver) can fully start is the IMU part
number, still unresolved per `PRODUCTION_ARCHITECTURE.md` §10.4 (a
recommendation — BMI270 — is offered but not decided here). None of this
has been applied to the actual project files yet — see
`MANUFACTURING_CONFIGURATION.md` §7 and `FINAL_IMPLEMENTATION_ROADMAP.md`
§3 for the precise, file-by-file list of what changes when implementation
begins.

## Scope of this phase

Built: ESP-IDF project skeleton, FreeRTOS task topology, NimBLE GATT
server, VDPP packet encoder/decoder, CRC-16, the system state machine,
configuration, logging, and unit tests.

**Not built** (explicitly out of scope for this phase): IMU, EMG, and FSR
drivers. Every sensor/battery read in `components/vikzar_tasks` is a
clearly marked `TODO(hardware)` stub returning fixed or zeroed values —
the queues, task timing, protocol framing, and BLE transport around those
stubs are real and ready for a driver to be dropped in.

## The one resolved ambiguity: VDPP header is 22 bytes, not 20

`VDPP_v1.0.md` prose and diagram titles say "20-byte Header," but its own
field offset table places `payload_length` at offset 20–21 (i.e. the
header runs offset 0–21 = 22 bytes), and both the trailer-position formula
in section 3 (`22+L..23+L`) and the CRC-coverage description in section 6
("up to the final payload byte, Byte `21+L`") are only arithmetically
consistent with a 22-byte header. All three independent, offset-based
statements agree with each other and disagree only with the two bare
prose labels — so 22 bytes is what's implemented everywhere in this repo
(`components/vdpp/include/vdpp.h`'s `VDPP_HEADER_SIZE`).

Resulting total packet sizes: Smart Pod `SENSOR_DATA` = 42 bytes, EMG Band
`SENSOR_DATA` = 30 bytes, `HEARTBEAT` = 28 bytes, `DEVICE_INFO` = 56 bytes
(the largest, hence `VDPP_MAX_PACKET_SIZE`).

The existing `vikzar-ai` decoder (`app/etl/validation/vdpp_v01.py`)
implements the *older* VDPP v0.1 protocol (19-byte header, no
`mount_location`/`status_flags`/`reserved` fields) — there is no VDPP v1.0
decoder anywhere in `vikzar-ai` yet. This firmware does not need to match
v0.1; it implements v1.0 as locked.

## Other implementation-level judgment calls

A couple of places in the source spec are underspecified enough that
writing *any* code required picking an interpretation. Both are called
out at their point of use, not re-litigated here at length:

- **RECORDING → DEEP_SLEEP vs. → CONNECTED.** Section 5's state diagram
  draws one arrow out of RECORDING labeled "STOP_CAPTURE / Sleep Command,"
  which would make STOP_CAPTURE indistinguishable from ENTER_DEEP_SLEEP if
  taken literally. Implemented as two separate transitions matching VDPP's
  two separate command IDs instead. See
  `components/vikzar_state_machine/include/vikzar_state_machine.h`.
- **Where `command_id` lives on the wire.** Section 5.4's payload-length
  table for each command (e.g. "TIME_SYNC_REQUEST — Payload (L=8B)")
  doesn't leave room for a `command_id` byte, but one has to exist for the
  receiver to tell the five commands apart. Implemented as payload byte 0,
  with every `VDPP_PAYLOAD_LEN_*` command constant describing the bytes
  *after* it. See `components/vikzar_tasks/src/task_command_processor.c`.

Neither of these — nor any other pre-existing documentation drift across
the rest of `vikzar-ai`/`vikzar-app` — was reconciled or rewritten, per
this phase's instructions. They're only resolved here to the minimum
extent needed to make this new firmware compile and behave coherently.

## Structure

```
vikzar-pod-firmware/
  CMakeLists.txt, sdkconfig.defaults    top-level ESP-IDF project
  main/                                 app_main: boot sequence
  components/
    vdpp/            VDPP v1.0 codec (pure C99, host-testable) + CRC-16
    vikzar_config/   architecture constants + Kconfig-backed device identity
    vikzar_log/      esp_log wrapper with centralized per-module tags
    vikzar_state_machine/  POWER_ON..DEEP_SLEEP(+ERROR) FSM (pure C99)
    vikzar_ble/      NimBLE GATT server: VSDS/VDTS/DIS/BAS, GAP/advertising
    vikzar_tasks/    the 5 FreeRTOS tasks from section 3's task table
  tools/host_tests/  native (non-ESP-IDF) test runner, see below
```

## Building

Requires ESP-IDF v5.x (`idf.py`) — **not installed in the environment this
was written in**, so `idf.py build` has not actually been run against this
tree. The code was written to match ESP-IDF v5.x NimBLE APIs as closely as
possible (the standard "bleprph" peripheral example's structure), but
should be treated as a first `idf.py build` away from confirmed-compiling,
not already confirmed.

```bash
idf.py set-target esp32c3
idf.py menuconfig   # optional: Vikzar Firmware Configuration -> device role/laterality/mount
idf.py build
idf.py -p <PORT> flash monitor
```

Component test apps (Unity, on-target):

```bash
cd components/vdpp/test_apps/vdpp_test && idf.py set-target esp32c3 && idf.py -p <PORT> flash monitor
cd components/vikzar_state_machine/test_apps/state_machine_test && idf.py set-target esp32c3 && idf.py -p <PORT> flash monitor
```

## What has actually been verified

`components/vdpp` and `components/vikzar_state_machine` are pure ISO C99
with zero ESP-IDF/FreeRTOS dependency, specifically so they could be
compiled and run natively today, without ESP-IDF. That's what
`tools/host_tests` does:

```bash
tools/host_tests/run.sh
```

17/17 assertions pass, including a CRC-16/CCITT-FALSE standard
known-answer vector (`CRC("123456789") == 0x29B1`), a byte-exact check
that `payload_length` lands at offset 20–21 (confirming the 22-byte header
decision), full packet round-trips for both Smart Pod (42 bytes) and EMG
Band (30 bytes) `SENSOR_DATA`, CRC-tamper rejection, length-mismatch
rejection, every payload pack/unpack pair, and the state machine's full
happy path plus illegal-transition rejection.

Everything that depends on ESP-IDF/NimBLE/FreeRTOS headers
(`vikzar_config`, `vikzar_log`, `vikzar_ble`, `vikzar_tasks`, `main`) is
**not** compiled or verified in this environment. Running `idf.py build`
against real ESP-IDF v5.x is the necessary next step before trusting it
further — some amount of small API-surface correction there would not be
surprising.

## Known gaps going into the next phase

- No IMU/FSR/EMG drivers (by design, this phase).
- `ENTER_DEEP_SLEEP` updates the software state machine but does not call
  `esp_deep_sleep_start()` — no wake source (RTC timer vs. GPIO) is a
  settled product decision yet; see the `TODO(hardware)` in
  `task_command_processor.c` and `task_telemetry_power.c`.
- DIS Firmware Revision string (`"1.0.0+0"` in
  `vikzar_ble_gatt_svc.c`) is a placeholder pending a real
  version-stamping build step.
- Battery telemetry is a fixed stub reading — the low-battery shutdown
  *logic* is real and will engage correctly once a real ADC/charge-detect
  reading replaces it.
- No BLE bonding/pairing/security is configured — the spec doesn't call
  for any, so none was added.
