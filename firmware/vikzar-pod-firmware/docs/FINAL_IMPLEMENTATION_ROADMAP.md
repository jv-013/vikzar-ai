# Final Sampling Decision and Firmware Implementation Roadmap

**Status:** Final — this is the decision the project will build against.
Not revisited absent a genuinely new fact (e.g. a BOM change to the IMU
or the addition of a dedicated impact sensor).
**Scope:** New documentation inside `vikzar-ai/firmware/vikzar-pod-firmware/`
only. Nothing in `vikzar-ai` or `vikzar-app` was modified. No firmware or
Python code is written in this document — it is a decision record and a
roadmap, per the brief.

**Relationship to the other three documents:** this document makes one
specific decision that [`SAMPLING_ARCHITECTURE.md`](SAMPLING_ARCHITECTURE.md)
left as a recommendation and finalizes it into the smallest change that
actually delivers it — superseding that document's more general
split-packet-type/variable-batch sketch with a smaller, fixed-ratio
design (§2). Everything in [`PRODUCTION_ARCHITECTURE.md`](PRODUCTION_ARCHITECTURE.md)
and [`MANUFACTURING_CONFIGURATION.md`](MANUFACTURING_CONFIGURATION.md) is
carried forward unchanged — §3 confirms exactly that, area by area.

---

## 1. The decision

### 1.1 Verdict

**Adopt VDPP v1.1: IMU 200 Hz, FSR 100 Hz, EMG 500 Hz — implemented as
the smallest possible wire-format change, with the wire `version` byte
staying `0x01`.** Decide this now, before any driver code exists, per
§1.4.

### 1.2 The case for staying on v1.0 (100 Hz uniform) — argued honestly, not as a strawman

Before restating why v1.1 wins, the genuine counter-case, because a
"final, not revisited" decision deserves one:

- **Zero added firmware complexity.** v1.0's one-tick-one-sample model is
  about as simple as sampling firmware gets. Every rate/bundling change
  adds a state machine where none existed.
- **Theoretical Nyquist arguments aren't validated data.** Nothing in
  this project has recorded a single real session yet. There's a
  legitimate argument for shipping the simplest possible thing, collecting
  real data, and letting *that* tell you whether 100 Hz IMU/EMG is
  actually inadequate — rather than paying a complexity cost now against
  a signal-processing argument that hasn't been empirically confronted
  with this specific hardware yet.
- **The IMU-rate argument is partly compensating for an unresolved BOM
  gap, not a resolved one.** Raising general-purpose IMU rate to 200 Hz
  is, in part, a software response to the *absence* of a dedicated high-g
  impact sensor (`PRODUCTION_ARCHITECTURE.md` §10.3, still unresolved).
  If that BOM gap is later closed by adding a dedicated impact sensor
  instead, the IMU-rate argument weakens — arguably the "right" fix is
  hardware, not a rate bump on a shared-duty sensor.
- **The EMG fatigue-index concern could instead be resolved by
  descoping the feature**, not by paying for 5× EMG bandwidth
  fleet-wide. If frequency-domain fatigue analysis is judged not worth
  its cost, RMS-envelope-only features at 100 Hz are internally
  consistent and require no protocol change at all.

These are real arguments, not filler. They are outweighed below, not
dismissed.

### 1.3 Why v1.1 wins anyway

1. **The complexity cost, at the minimal design in §2, is small — not the
   cost §1.2 is implicitly arguing against.** `SAMPLING_ARCHITECTURE.md`'s
   original sketch (independent packet types, independently-timed
   streams, a variable-count batching header) *would* have been a
   meaningful complexity jump. The design in §2 isn't that: same packet
   type, same 100 Hz packet cadence, same GATT characteristics, same
   connection parameters — only the payload's byte count and internal
   field count grow, and the added firmware logic is a small, bounded
   "sample twice/five-times per packet interval, then package" loop, not
   a redesign of the sampling architecture.
2. **Optionality is asymmetric, and that's the deciding factor.** Shipping
   v1.1's bandwidth now doesn't force building frequency-domain fatigue
   analysis or high-resolution impact features immediately — the AI team
   can simply not build `fatigue_index` yet, exactly as §1.2 suggests,
   while still collecting the higher-resolution data underneath it for
   whenever that decision is revisited on its own timeline. **Shipping
   v1.0 now forecloses that option**: if higher-rate EMG or IMU data
   later proves necessary, the wire protocol has to change *after*
   drivers, ETL decoders, and training pipelines already exist against
   the old shape — the exact rewrite-instead-of-write-once cost
   `PRODUCTION_ARCHITECTURE.md` §12 already flagged as the reason to
   decide before manufacturing, restated here as the reason to decide
   before driver code specifically.
3. **The BOM gap (dedicated impact sensor) and the IMU rate decision are
   not mutually exclusive.** Raising IMU rate is a pure firmware/protocol
   lever, available today, with no dependency on a BOM decision that has
   its own unresolved lead time. If a dedicated impact sensor is added
   later, 200 Hz IMU doesn't become wasted effort — it remains a
   reasonable rate for continuous gait/motion context regardless of
   whether a separate sensor also exists for the sharpest transients.
4. **No hardware has been manufactured and no drivers exist.** This is
   still, as of this exact moment, the cheapest point in the entire
   project lifecycle to make this call — a specification decision, not a
   rewrite. That fact was already true in the prior phase and remains
   the tie-breaker now that the design itself has gotten smaller (§2).

### 1.4 "Not revisited" — what would actually justify revisiting it

Stated explicitly so this doesn't quietly get re-litigated later: this
decision should only be reopened if (a) a dedicated high-g impact sensor
is added to the BOM *and* real field data shows 200 Hz general IMU adds
no measurable value once that sensor exists, or (b) real EMG data
collected at 500 Hz shows no meaningful feature-quality improvement over
what 100 Hz would have produced, making the bandwidth cost unjustified in
hindsight. Absent either of those concrete findings, this stands.

---

## 2. VDPP v1.1 — the minimal evolution

### 2.1 Design principle: fixed-ratio sample bundling, not generic batching

The key simplification versus `SAMPLING_ARCHITECTURE.md`'s earlier
sketch: **200 Hz is exactly 2× FSR's 100 Hz, and 500 Hz is exactly 5×
FSR's 100 Hz.** Because both ratios are small, fixed integers, there is
no need for a generic "N samples + a runtime interval field" batching
envelope. Instead: **keep the packet cadence at exactly 100 Hz for both
device types (completely unchanged from v1.0), and grow the payload to
carry a fixed, protocol-known number of samples per packet** — 2 IMU
samples + 1 FSR sample for the Smart Pod, 5 EMG samples for the EMG
Band. The per-sample time offset within a packet is a fixed constant
(5 ms for IMU, 2 ms for EMG) derived from the known ratio — not a
value carried on the wire at all.

This is smaller than the earlier sketch in every dimension that matters
for "smallest possible change": no new `packet_type` values, no change to
GATT characteristics/connection parameters/advertising, no new fields
for sample count or interval, and — per §2.3 — the new payloads are
byte-compatible *extensions* of the existing v1.0 payloads, not a
different layout.

### 2.2 Byte layout

**Smart Pod `SENSOR_DATA` (`packet_type = 0x01`), payload length 18 → 30 bytes:**

```
Offset  Size  Field                                        v1.0 equivalent?
------  ----  -------------------------------------------  -----------------
0-11    12 B  imu_sample_0 (accel x/y/z, gyro x/y/z, int16) Byte-identical to
                                                             v1.0's only IMU
                                                             sample
12-17   6 B   fsr (fsr_1, fsr_2, fsr_3, uint16)             Byte-identical to
                                                             v1.0's only FSR
                                                             sample
18-29   12 B  imu_sample_1 (accel x/y/z, gyro x/y/z, int16) NEW — appended
```

- `imu_sample_0` timestamp = `header.device_timestamp_ms` (the packet's
  own timestamp, unchanged meaning from v1.0).
- `fsr` timestamp = `header.device_timestamp_ms` (co-sampled with
  `imu_sample_0`, unchanged from v1.0).
- `imu_sample_1` timestamp = `header.device_timestamp_ms + 5000` (µs) —
  a fixed offset, not carried on the wire.

**EMG Band `SENSOR_DATA` (`packet_type = 0x01`), payload length 6 → 30 bytes:**

```
Offset  Size  Field                                    v1.0 equivalent?
------  ----  ---------------------------------------  -----------------
0-5     6 B   emg_sample_0 (quad, ham, ref, uint16)     Byte-identical to
                                                         v1.0's only sample
6-11    6 B   emg_sample_1                              NEW
12-17   6 B   emg_sample_2                              NEW
18-23   6 B   emg_sample_3                              NEW
24-29   6 B   emg_sample_4                              NEW
```

- `emg_sample_i` timestamp = `header.device_timestamp_ms + i × 2000` (µs),
  `i` in `[0, 4]` — again a fixed offset, not wire-carried.

Both new payloads happen to land at exactly 30 bytes — a coincidence of
the chosen ratios, not a design requirement. Decoders still dispatch on
`device_identifier` first (exactly as the existing v0.1 decoder pattern
in `vikzar-ai` already does), so the shared length doesn't create any
ambiguity.

**Everything else in the envelope is unchanged**: 22-byte header, 2-byte
CRC-16/CCITT-FALSE trailer computed the same way, `HEARTBEAT` (packet
type `0x02`) and `DEVICE_INFO` (`0x03`) payloads untouched (battery/
firmware-info telemetry has no sampling-rate dimension to change),
`COMMAND_REQ`/`COMMAND_ACK` (`0x04`/`0x05`) untouched.

### 2.3 The wire `version` byte stays `0x01` — and why that's correct, not a shortcut

`VDPP_v1.0.md` §7 already states the compatibility rule this situation
was written for: *"Future 1.x revisions may append fields to existing
payloads by increasing `payload_length`. Decoders must verify
`payload_length >= expected_min_length` to remain backward-compatible."*
The layout in §2.2 was deliberately chosen so that **the first 18 bytes
of the Smart Pod payload and the first 6 bytes of the EMG Band payload
are byte-identical to their v1.0 counterparts** — a decoder implementing
that already-specified `>=` rule correctly extracts one valid, correctly-
shaped legacy sample per packet and silently ignores the appended bytes,
with no crash, no misparse, and no protocol-version negotiation needed.
This is what "remain backward-compatible where practical" means here in
concrete terms, not just an assertion: a v1.0-only decoder degrades
gracefully to v1.0 rates rather than breaking.

**This is why the header's `version` field does not bump to `0x02`**:
nothing about the header, the trailer, the framing, or the packet-type
enum changed — only two payload shapes grew, in the exact way v1.0's own
spec already anticipated for a "1.x revision." Calling this "VDPP v1.1"
is a documentation label for humans, not a wire-protocol version change.

**One concrete gap this surfaces**: this repo's own existing
`components/vdpp` codec currently checks payload length with **exact
equality**, not `>=` (see `vdpp_unpack_smart_pod_sensor_data` /
`vdpp_unpack_emg_band_sensor_data` in `vdpp_payloads.c`). Implementing
the forward-compatible `>=` rule the spec already promises is itself a
small, identifiable fix needed as part of adopting this design — called
out precisely in §3.1, not left implicit.

### 2.4 Efficiency, as a side effect rather than the goal

Not the reason for this design (§2.1's minimalism is), but worth noting
since `SAMPLING_ARCHITECTURE.md` §6.2 raised it: envelope overhead
(24 fixed bytes of header+trailer) drops from 57% of the Smart Pod
packet to 44%, and from a poor 80% of the EMG Band packet to 44% — a
meaningful efficiency improvement that falls directly out of carrying
more samples per fixed-overhead envelope, without any dedicated batching
mechanism being built to achieve it.

### 2.5 v1.0 vs. v1.1 summary table

| | v1.0 (current locked spec) | v1.1 (this decision) |
|---|---|---|
| IMU rate | 100 Hz | **200 Hz** |
| FSR rate | 100 Hz | 100 Hz (unchanged) |
| EMG rate | 100 Hz | **500 Hz** |
| Packet cadence (both device types) | 100 Hz | **100 Hz (unchanged)** |
| `packet_type` values | 0x01–0x05 | 0x01–0x05 (unchanged) |
| Header size | 22 B | 22 B (unchanged) |
| Wire `version` byte | 0x01 | **0x01 (unchanged)** |
| Smart Pod payload length | 18 B | **30 B** |
| EMG Band payload length | 6 B | **30 B** |
| New GATT characteristics/services | — | **None** |
| New connection parameters | — | **None** |

---

## 3. What changes, and what explicitly does not

### 3.1 ESP32 firmware (sampling/task-timing layer)

- `components/vikzar_tasks/src/task_sensor_sample.c` (Smart Pod): the
  sampling tick moves from a single 100 Hz cadence to a 200 Hz IMU tick
  with FSR read on every 2nd tick; the two buffered IMU samples plus the
  FSR reading are packaged into one `RawSample` and handed to the queue
  once per FSR cycle (i.e. still once per 10 ms, at the same 100 Hz rate
  the queue and downstream tasks already run at).
- The equivalent EMG Band sampling task: tick moves to 500 Hz, buffering
  5 samples before packaging one `RawSample` every 5th tick (again, once
  per 10 ms).
- `components/vikzar_tasks/include/raw_sample.h`: the `vikzar_raw_sample_t`
  union-of-one-sample-each shape needs to become a shape that holds 2 IMU
  samples + 1 FSR sample (Smart Pod) or 5 EMG samples (EMG Band) —
  matching §2.2's payload layout.
- **What does not change**: task priorities, core pinning, stack sizes,
  queue depths (`components/vikzar_config`'s existing constants),
  `Task_BLEService`, `Task_CommandProcessor`, `Task_TelemetryPower` (none
  of these depend on sensor sampling rate at all).

### 3.2 BLE packet encoder (the VDPP payload-building layer specifically)

- `components/vdpp/include/vdpp_payloads.h` + `.c`: add new pack/unpack
  functions for the 30-byte Smart Pod and 30-byte EMG Band shapes (§2.2).
  Existing v1.0 single-sample pack/unpack functions are **kept, not
  deleted** — they remain correct, useful for testing, and are literally
  a byte-prefix of the new functions' output, consistent with §2.3's
  compatibility design.
- `components/vdpp/include/vdpp.h`: implement the `>=` forward-compatible
  length check (§2.3's flagged gap) in `vdpp_parse_packet` / the payload
  unpack functions, replacing the current exact-match checks.
- `components/vikzar_tasks/src/task_packet_encoder.c`: builds the payload
  from the new `RawSample` shape (§3.1) instead of the old single-sample
  one. The call to `vdpp_build_packet` itself — header construction, CRC,
  `vdpp_status_t` handling — is **unchanged**.
- **What does not change**: `HEARTBEAT`/`DEVICE_INFO`/`COMMAND_REQ`/
  `COMMAND_ACK` pack/unpack functions, the CRC-16 implementation, the
  header encode/decode functions, `VDPP_HEADER_SIZE`/`VDPP_TRAILER_SIZE`.

### 3.3 Python ETL decoder (vikzar-ai — not implemented in this repo)

Important framing fact: **no VDPP v1.0 decoder exists in `vikzar-ai`
today** (only the older, unrelated VDPP v0.1 decoder,
`app/etl/validation/vdpp_v01.py`, per the prior architecture-review
phase). This means implementing a v1.1 decoder is greenfield work either
way — it is not a modification racing against an already-fielded v1.0
decoder that would otherwise need separate migration.

What the eventual decoder needs, once that work begins (in `vikzar-ai`,
not this repo):
- A schema dispatch on `device_identifier` (mirroring the existing v0.1
  decoder's `_DEVICE_IDENTIFIER_TO_SCHEMA` pattern) resolving to the
  30-byte Smart Pod or 30-byte EMG Band struct format from §2.2.
- Expansion logic: one decoded 30-byte payload becomes 3 individually-
  timestamped raw samples (Smart Pod: 2 IMU + 1 FSR) or 5 (EMG Band),
  using the **fixed, protocol-known offsets** from §2.2 — no runtime
  interval field to read, which is simpler than the generic-batching
  design this supersedes would have required.
- The `>=` length-check rule from §2.3, so a future protocol revision
  that appends further fields doesn't require another decoder rewrite.
- **What does not change, and this is the important structural
  finding**: everything downstream of that expansion — the sliding-
  window/feature-extraction logic already reviewed as domain-separated
  (`imu.py`/`fsr.py`/`emg.py`-style per-domain computation, and the
  current `RawFeatureVector.groups: dict[str, GroupFeatureSet]` contract)
  — needs **no structural change**. It already consumes "however many
  timestamped raw samples fall in this window," regardless of source
  rate, exactly as `SAMPLING_ARCHITECTURE.md` §7.1 concluded. This
  conclusion is unchanged by moving to the more minimal design in §2 —
  if anything it's cleaner, since there's no generic batching envelope
  for the decoder to unwrap.

### 3.4 AI pipeline (vikzar-ai — not implemented in this repo)

- No structural change to the `RawFeatureVector`/`GroupFeatureSet`
  contract or the production model's declared feature names
  (`feature__motion__...`, `feature__pressure__...`), per
  `SAMPLING_ARCHITECTURE.md` §7.2 — unchanged by this document.
- **Retraining is still required** on data collected at the new rates,
  for the same reason already established: sampling-rate changes shift
  the statistical properties of derived features (e.g. `peak_acceleration`
  computed from 200 Hz data systematically differs from 100 Hz data).
  Training data from the two rates should not be silently mixed.

### 3.5 Explicitly unchanged — the full list

Per the brief's objective 2 (architecture areas already approved) and
objective 3 (specific systems this phase must not touch), confirmed
individually rather than asserted as a block:

| Area | Status |
|---|---|
| BLE GATT services/characteristics/UUIDs | **Unchanged** — same VSDS/VDTS/DIS/BAS, same UUIDs, only `SENSOR_DATA` payload *contents* differ |
| BLE connection parameters, advertising, naming | **Unchanged** — same 7.5–15 ms interval, same `VKZ-*-XXXX` naming, same MTU target |
| Device identity (GDID scheme) | **Unchanged** — `MANUFACTURING_CONFIGURATION.md` §1 |
| Manufacturing/provisioning workflow | **Unchanged** — §1.4 of that document, unaffected by sampling rate |
| NVS layout (`vkz_prov` schema) | **Unchanged** — no sampling-rate-related key exists or is needed there |
| OTA/partition table | **Unchanged** — §5 of that document, unaffected |
| Multi-device synchronization design | **Unchanged and confirmed compatible**: each packet's `device_timestamp_ms` still receives the same per-device Δt correction (`PRODUCTION_ARCHITECTURE.md` §4.1) exactly as before; the new sub-sample offsets (+5 ms, +2 ms, etc.) are purely local, fixed constants applied *after* that correction, not a new synchronization mechanism |
| Cloud architecture (AWS S3/DynamoDB/RDS, Firebase boundary) | **Unchanged** |
| Firebase / Cloud Functions | **Unchanged** — per `SAMPLING_ARCHITECTURE.md` §7.2, Cloud Functions only ever see final session/prediction/risk outputs, never raw sampling internals |
| Flutter app | **Unchanged** — never touches raw sensor data by existing design (ADR-030) |
| Firestore schema | **Unchanged** — nothing about `devices/{deviceId}`, `sessions/{sessionId}`, or any other collection reviewed in the prior phases has a sampling-rate dimension |
| BLE security model (§3 of `MANUFACTURING_CONFIGURATION.md`) | **Unchanged** — pairing/bonding/encryption policy has no dependency on payload contents |

---

## 4. Implementation roadmap

### 4.0 Prerequisite (before Phase 1)

Not one of the ten requested phases, but honest about what has to be
true first:

- **This document approved** — the VDPP v1.1 byte layout (§2) is the
  contract every later phase codes against.
- **IMU part number chosen.** Still an open item
  (`PRODUCTION_ARCHITECTURE.md` §10.4) — Phase 1 cannot fully start
  without it, since driver code is register-map-specific to a chosen
  part. This is a real, external, non-engineering dependency (a BOM
  decision), stated plainly rather than assumed away.
- **Recommended, not required**: apply `MANUFACTURING_CONFIGURATION.md`
  §5's partition table to any dev boards used from Phase 1 onward, simply
  because it's free to do now and avoids re-flashing test units with a
  different table later. Not a hard blocker for any phase below — see
  each phase's "what must already be finished" for what's actually load-
  bearing.

### 4.1 Phase-by-phase roadmap

---

**Phase 1 — IMU driver**

- **Objective**: SPI-DMA driver reading raw accelerometer/gyroscope
  counts from the chosen IMU part at 200 Hz, exposed as a plain register-
  level read function independent of any packaging/timing logic above it.
- **Dependencies**: IMU part number finalized (§4.0); real Smart Pod PCB
  with IMU wired per the existing pinout (`12_ESP32_FIRMWARE_ARCHITECTURE.md`
  §4: SPI SCK/MOSI/MISO/CS/INT1).
- **Expected output**: a driver module producing `(accel_x, accel_y,
  accel_z, gyro_x, gyro_y, gyro_z)` as raw int16 counts on demand, plus a
  self-test (WHOAMI register read) usable at Station 4 of the
  manufacturing workflow (`MANUFACTURING_CONFIGURATION.md` §1.4).
- **Complexity**: **High** — first real hardware bring-up in this whole
  project, register-map/datasheet-dependent, SPI/DMA debugging, highest
  iteration cost of any phase so far.
- **Parallel with**: Phase 2 (FSR), Phase 3 (EMG Band — separate
  hardware/firmware image entirely), Phase 4 (Battery monitor). None of
  these share hardware, registers, or code paths.
- **Must already be finished**: nothing from Phases 2–10. This is a
  true starting point once the IMU part is chosen.

---

**Phase 2 — FSR driver**

- **Objective**: ADC1 driver reading the three FSR zones.
- **Dependencies**: real PCB with FSR zones wired to ADC1 (GPIO0–2 per
  the existing pinout).
- **Expected output**: a driver module producing `(fsr_1, fsr_2, fsr_3)`
  as raw 12-bit ADC counts on demand.
- **Complexity**: **Low** — a plain ADC read behind RC filtering, no
  register-based sensor IC, no datasheet-driven configuration comparable
  to Phase 1. Genuinely simpler than IMU work.
- **Parallel with**: Phase 1, Phase 3, Phase 4.
- **Must already be finished**: nothing.

---

**Phase 3 — EMG driver**

- **Objective**: ADC1 driver reading the two EMG channels + reference
  electrode at 500 Hz, on the EMG Band's own separate firmware image.
- **Dependencies**: real EMG Band PCB with electrodes/analog front-end
  wired to ADC1.
- **Expected output**: a driver module producing `(quadriceps, hamstring,
  raw_emg_ref)` as raw 12-bit ADC counts on demand.
- **Complexity**: **Medium** — ADC-based like FSR (no complex register
  interface), but the analog front-end (gain/filtering for biopotential
  signals) and 500 Hz timing budget make it a step up from Phase 2.
- **Parallel with**: Phase 1, Phase 2, Phase 4 — **entirely independent
  hardware and firmware image**, the cleanest parallel track in the whole
  roadmap.
- **Must already be finished**: nothing.

---

**Phase 4 — Battery monitor**

- **Objective**: replace `vikzar_stub_read_battery()`
  (`task_telemetry_power.c`) with a real ADC voltage-divider + charge-
  detect GPIO read.
- **Dependencies**: real PCB power circuit finalized.
- **Expected output**: real `(battery_percentage, battery_millivolts,
  board_temperature_c, charging)` readings feeding the already-
  implemented `HEARTBEAT` build/notify logic and low-battery shutdown
  path — both of which are **unaffected by the VDPP v1.1 decision**
  (§2.2 confirms `HEARTBEAT`'s payload is untouched).
- **Complexity**: **Low-Medium** — simpler than sensor drivers (no
  chip-specific register interface), but calibrating a voltage divider
  against actual battery discharge behavior takes real bench time.
- **Parallel with**: Phases 1, 2, 3 — no shared code or hardware.
- **Must already be finished**: nothing.

---

**Phase 5 — VDPP packet encoder**

- **Objective**: implement §2.2's actual 30-byte payload packing,
  replacing the existing skeleton's stub single-sample packing
  (`task_sensor_sample.c`'s bundling logic from §3.1, `vdpp_payloads.c`'s
  new pack functions from §3.2), wired to real driver output for the
  first time.
- **Dependencies**: **Smart Pod path** needs Phase 1 AND Phase 2 both
  complete (the dual-rate bundling logic can't be finalized with only one
  of the two sensors real). **EMG Band path** needs only Phase 3 —
  independent of Smart Pod's status, since it's a separate firmware
  image with no bundling-across-sensor-types complexity (just 5 same-
  type samples).
- **Expected output**: real, driver-fed VDPP v1.1 packets, byte-verified
  against §2.2's layout — this is where a host-side test analogous to
  `tools/host_tests/test_vdpp.c` (already proven useful in this repo)
  should be extended to cover the new 30-byte shapes before moving to
  Phase 6.
- **Complexity**: **Medium** — mostly integration work (wiring real
  driver output into already-designed packing functions), not new
  algorithmic complexity; the hard part (bundling timing logic) was
  already worked out in §2 and §3.1.
- **Parallel with**: the Smart Pod half and EMG Band half of this phase
  are themselves parallel tracks, per the dependency split above.
- **Must already be finished**: Phase 1 + Phase 2 (Smart Pod half) /
  Phase 3 (EMG Band half).

---

**Phase 6 — BLE streaming**

- **Objective**: verify the existing `components/vikzar_ble` component —
  written but never compiled against a real ESP-IDF toolchain in this
  project so far — actually streams real Phase 5 packets correctly over
  the air. **This is the first point in the entire project where
  `idf.py build` gets run against real ESP-IDF at all.**
- **Dependencies**: Phase 5 (real packets to stream); a working ESP-IDF
  v5.x toolchain (not available in the environment this firmware was
  originally written in, per this repo's own README disclosure).
- **Expected output**: a Smart Pod and an EMG Band unit each correctly
  advertising, connecting, and streaming real 30-byte-payload packets,
  receivable and CRC-valid on a generic BLE central for manual
  verification before Phase 7's real ETL-side decoder exists.
- **Complexity**: **High** — first real compile of `vikzar_ble`'s
  NimBLE code (written from documented API knowledge, explicitly
  disclosed as unverified — some API-surface correction here would not
  be surprising), plus first real over-the-air debugging.
- **Parallel with**: applying `MANUFACTURING_CONFIGURATION.md` §3's BLE
  security config (encryption flags, bonding policy) is a natural
  addition to do *during* this phase, since `vikzar_ble` is already being
  touched and recompiled — not a hard requirement to finish Phase 6, but
  cheaper to bundle than to do as a separate later pass.
- **Must already be finished**: Phase 5.

---

**Phase 7 — Laptop BLE integration (Bleak)**

- **Objective**: a Python VDPP v1.1 decoder (§3.3) in `vikzar-ai`, plus
  resolving `BleakBLETransport`'s previously-flagged "hardware-specific
  unknowns" (real device BLE addresses, real GATT characteristic UUIDs —
  the UUIDs are already fixed by the locked spec, but per-unit MAC
  addresses only become knowable once real hardware exists).
- **Dependencies**: for **hardware integration validation**, Phase 6
  (need a real advertising, streaming device to connect to). For **decoder
  code and unit tests**, only this document's §2.2 byte layout — meaning
  the decoder itself can be written and tested against synthetic packet
  bytes starting immediately, in parallel with Phases 1–6, exactly as
  this repo's own `tools/host_tests` did for the C-side codec. This is
  worth calling out explicitly: **the Python decoder does not need to
  wait for real hardware to exist as code — only to be validated
  end-to-end.**
- **Expected output**: a working `bleak`-based receiver decoding real
  streamed packets from a real device into individually-timestamped raw
  samples (§3.3's expansion logic).
- **Complexity**: **Medium-High** — decoder logic itself is
  straightforward once §2.2 is fixed; the BLE-central-side integration
  (connection management, MTU negotiation, reconnection handling per
  `PRODUCTION_ARCHITECTURE.md` §6/§8) is the harder, less-precedented
  part.
- **Parallel with**: decoder development can run alongside Phases 1–6
  (see dependency note above). Hardware-integration validation cannot.
- **Must already be finished**: Phase 6, for the hardware-validated part
  only.

---

**Phase 8 — ETL integration**

- **Objective**: wire Phase 7's decoder output into the rest of the ETL
  pipeline's existing sliding-window/feature-extraction stages.
- **Dependencies**: Phase 7. **Open input needed at the start of this
  phase**: confirm how complete the existing ETL sliding-window/feature-
  extraction code actually is today — the prior architecture-review
  phases established the *contract shape* (`RawFeatureVector`/
  `GroupFeatureSet`, domain-separated) but this document does not have
  direct confirmation of how fully that pipeline is implemented and
  tested end-to-end versus scaffolded. Stated as an honest gap rather
  than assumed either way.
- **Expected output**: real `FeatureVector`s produced from real,
  hardware-sourced sessions.
- **Complexity**: **Medium**, *if* the downstream windowing/feature code
  is as complete as the schema review suggested — per §3.3, no
  structural change should be needed there, only feeding it from the new
  decoder. Could be **higher** if that assumption doesn't hold; resolve
  the open input above before committing to a complexity estimate here.
- **Parallel with**: Phase 9's model/infrastructure work that doesn't
  depend on real data (see Phase 9).
- **Must already be finished**: Phase 7.

---

**Phase 9 — AI integration**

- **Objective**: retrain the production model on real, hardware-collected
  Phase 8 data at the new sampling rates (§3.4 — required, not optional,
  per the earlier statistical-properties argument).
- **Dependencies**: Phase 8 producing real `FeatureVector`s. **A
  different kind of dependency than the engineering phases above**: this
  also requires actual data-collection sessions (athletes, facilities,
  consent, the ground-truth protocol already reviewed in the prior
  architecture phase) — real-world lead time, not just engineering time,
  worth distinguishing explicitly from every phase before it.
- **Expected output**: a model retrained and validated against v1.1-rate
  data, with the same benchmark comparisons already established
  (`docs/ai/06_BENCHMARK_MODELS.md`'s pattern, per the prior review) run
  again on the new data.
- **Complexity**: **High** — not primarily engineering complexity, but
  process/data-collection complexity and the inherent uncertainty of
  whether the new rates measurably improve model quality (the thing §1.4
  said would justify revisiting this decision, now actually measurable
  for the first time).
- **Parallel with**: any inference-engine/API-layer work that doesn't
  require a *trained* model yet (contract wiring, serving-path
  integration) can proceed alongside data collection.
- **Must already be finished**: Phase 8, plus real data-collection
  sessions completed.

---

**Phase 10 — End-to-end validation**

- **Objective**: validate the complete path — ESP32 → Python ETL → AI →
  Firebase → Vikzar App — with real hardware, real data, and the real
  (unmodified per §3.5) Cloud Functions/Firestore/Flutter integration.
- **Dependencies**: every phase above.
- **Expected output**: a documented, reproducible end-to-end session:
  a player wearing all four provisioned devices (per
  `MANUFACTURING_CONFIGURATION.md`'s workflow), a full recording session,
  correct FeatureVectors, a real model prediction and risk assessment,
  correct Firestore writes via the existing Cloud Functions, and correct
  display on the coach dashboard.
- **Complexity**: **High** — not because any single piece is new at this
  point, but because this is the first time every layer, built and
  validated somewhat independently across Phases 1–9, has to actually
  agree with every other layer simultaneously. Integration issues that
  don't show up in any single phase's isolated testing are exactly what
  this phase exists to surface.
- **Parallel with**: nothing meaningfully — by design, this is the
  convergence point, not a parallel track.
- **Must already be finished**: everything.

### 4.2 Roadmap dependency summary

```
Phase 1 (IMU)  ─┐
Phase 2 (FSR)  ─┼─→ Phase 5 (Smart Pod half) ─┐
Phase 4 (Batt) ─┘   [independent of below]    │
                                               ├─→ Phase 6 ─→ Phase 7 ─→ Phase 8 ─→ Phase 9 ─→ Phase 10
Phase 3 (EMG)  ─────→ Phase 5 (EMG half)      ─┘
                        (decoder code in Phase 7 can start anytime, in parallel with 1-6)
```

Two genuinely independent tracks run through most of the roadmap: the
**Smart Pod track** (Phases 1+2 → Phase 5's Smart Pod half) and the
**EMG Band track** (Phase 3 → Phase 5's EMG half) — both converge only at
Phase 6, since that's the first point where both device types' streaming
behavior needs to be simultaneously correct for end-to-end testing.
Phase 4 (battery) and the Python decoder half of Phase 7 are free-floating
parallel work with no coupling to either track until their respective
convergence points.

---

## 5. Sign-off

This document is the final sampling-rate decision (§1), the exact minimal
wire-format change it requires (§2), a complete accounting of what does
and does not change across every layer and every previously-approved
architecture area (§3), and the phase-by-phase roadmap from today's
skeleton to production hardware (§4). No firmware or Python code was
written in this phase, per the brief — Phase 1 (IMU driver) is the first
implementation work, gated only on the IMU part number (§4.0), which
remains this roadmap's one open external dependency.
