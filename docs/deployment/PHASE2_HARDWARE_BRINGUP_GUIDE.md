# Phase 2 — Production Hardware Bring-Up & Validation Guide

Target hardware: **2x Smart Pod (left/right), 2x EMG Band (left/right)**.
This guide walks the complete implementation under test, stage by stage,
from firmware flash through the Flutter application. Every stage states
what "success" looks like, what you should see in logs, what the packet/
data flow is, what commonly goes wrong, and how to debug and recover.

No architecture is redesigned by this guide. Everything below drives
**existing** code. The one exception is `scripts/run_production_pipeline.py`,
a brand-new operational entry point added this phase — the full 4-device
production pipeline previously existed only as tested code (fake BLE
transports in `tests/etl/test_production_end_to_end.py`); nothing wired it
to real hardware and a real running backend until now. It is pure
composition of already-existing, already-tested functions
(`create_production_pipeline`, `ProductionIngestionClient`,
`IngestionTaskTracker`) — no new pipeline logic.

**Read this before starting** — two structural facts about firmware that
predate this phase and are not fixed here (see `firmware/vikzar-pod-firmware/README.md`
and `firmware/vikzar-emg-firmware/README.md`, "What has actually been
verified" / "Building" sections, for the primary sources):

1. **`idf.py build` has never been run against either firmware project in
   this environment** (no ESP-IDF toolchain has been available here). Only
   the pure-C99 core logic (VDPP codec, drivers' `*_core.c` files, state
   machine) has been compiled and tested, via `tools/host_tests/run.sh` —
   not the ESP-IDF/FreeRTOS/NimBLE glue (`vikzar_config`, `vikzar_ble`,
   `vikzar_tasks`, `main`, and every driver's `*_spi.c`/`*_i2c.c`/`*_adc.c`
   file). Budget real time in Stage 1 for first-build errors — API-surface
   corrections against real ESP-IDF v5.x headers should be expected, not
   treated as a sign anything is fundamentally wrong.
2. **The Smart Pod firmware cannot link without Bosch's official BMI270
   configuration blob.** `components/bmi270/include/bmi270_config_file.h`
   declares `bmi270_config_file` as `extern` — no `.c` file providing it
   exists anywhere in this repo (deliberately: it's Bosch's proprietary
   ~8 KB data, not something to fabricate). Obtain it from Bosch's
   `BMI270-Sensor-API` repository or your BMI270 vendor package and add
   `components/bmi270/bmi270_config_file.c` **before** Stage 1, or the
   Smart Pod build will fail at link time. The EMG Band firmware does not
   use BMI270 and is unaffected.

---

## Stage 1 — Flashing firmware onto Smart Pods and EMG Bands

**What you're doing:** Building and flashing `vikzar-pod-firmware` (ESP32-S3,
one build per laterality) and `vikzar-emg-firmware` (ESP32-C3, one build per
laterality) via `idf.py`.

```bash
# Smart Pod (repeat once per physical unit, set laterality via menuconfig)
cd firmware/vikzar-pod-firmware
idf.py set-target esp32s3
idf.py menuconfig   # Vikzar Firmware Configuration -> device role/laterality/mount
idf.py build
idf.py -p <PORT> flash monitor

# EMG Band (repeat once per physical unit)
cd firmware/vikzar-emg-firmware
idf.py set-target esp32c3
idf.py menuconfig   # Vikzar Firmware Configuration -> laterality
idf.py build
idf.py -p <PORT> flash monitor
```

**Success criteria:** `idf.py build` completes with no errors; `idf.py flash`
reports a successful write and the target resets.

**Common failure modes & debugging:**
- *Link error: undefined reference to `bmi270_config_file`* — the Bosch blob
  (see prerequisite above) is missing. Add it and rebuild.
- *Compile errors in `vikzar_ble`/`vikzar_tasks`/`main`* — expected on the
  very first real build (see prerequisite above); these files were written
  against ESP-IDF v5.x NimBLE APIs by inspection, never compiled. Fix
  API-surface mismatches as they surface; none of this is a redesign, it's
  closing the gap between "written to match" and "confirmed compiling."
- *`idf.py set-target` fails / wrong chip detected* — confirm the physical
  board matches (`esp32s3` for Smart Pod, `esp32c3` for EMG Band); a
  target mismatch here is a hardware identification error, not a firmware
  bug.
- *Flash fails / port not found* — check `idf.py -p <PORT>` matches the
  actual serial device (`ls /dev/tty.*` on macOS), check the board is in
  bootloader mode if your board requires a manual BOOT-button hold.

**Recovery:** Firmware flashing is fully reversible — re-flash as many
times as needed. If a board becomes unresponsive, most ESP32 boards
recover via a manual BOOT+RESET button sequence into bootloader mode.

---

## Stage 2 — UART boot verification

**What you're doing:** Confirming each flashed device boots cleanly, using
`idf.py monitor` (or any serial terminal at the board's configured baud
rate, typically 115200).

**Expected logs (via `vikzar_log`):** A boot banner, then log lines from
`vikzar_state_machine` showing the initial state transition (e.g.
`STATE_INIT -> STATE_IDLE` or the "Vikzar Firmware Configuration" role/
laterality/mount printed at startup), then `vikzar_tasks`' five FreeRTOS
tasks starting (sensor sampling, packet encoding, BLE service, telemetry/
power, command processor).

**Success criteria:** No crash/reboot loop; state machine reaches its
idle/ready state; task-start log lines for all five tasks appear exactly
once (a repeating boot loop means a crash during init).

**Common failure modes & debugging:**
- *Boot loop / guru meditation error* — capture the panic backtrace from
  the monitor output; decode with `idf.py monitor`'s built-in
  `addr2line` decoding. Cross-reference the faulting file — driver
  init order matters (e.g. ADXL372 tolerates BMI270 or a fresh
  `spi_bus_initialize()` call running first, but not neither).
- *No log output at all* — wrong baud rate, wrong UART pins, or the board
  isn't actually running (check power/USB).
- *Battery telemetry reads a fixed stub value* — expected and disclosed
  (`firmware/vikzar-pod-firmware/README.md`, "Known gaps"); do not treat
  this as a bug during bring-up.

**Recovery:** Re-flash after fixing the root cause; UART verification is
non-destructive.

---

## Stage 3 — BLE advertisement verification

**What you're doing:** Confirming each device advertises with the correct
name prefix and service UUID, using any BLE scanner (a phone app such as
nRF Connect, or `bleak`'s own scan via a short Python snippet).

**Expected advertisement (per `app/etl/receiver/vikzar_ble_uuids.py`,
mirroring firmware's `vikzar_ble_gap.c`):**
- Local name: `VKZ-POD-L-XXXX` / `VKZ-POD-R-XXXX` (Smart Pods),
  `VKZ-EMG-L-XXXX` / `VKZ-EMG-R-XXXX` (EMG Bands) — `XXXX` derived from
  the device's own BLE MAC, not predictable in advance.
- Advertised service UUID: `7b9e0001-6f34-4b2b-a1a8-8f0e4d2c0000` (VSDS)
  present in every advertisement.

**Success criteria:** All 4 devices visible in a scan within ~10s, each
with the correct laterality-specific name prefix and the VSDS UUID
present.

**Common failure modes & debugging:**
- *Device not advertising at all* — check Stage 2 passed (a crashed device
  won't reach the BLE service task); check `vikzar_ble` component init
  logs for a NimBLE stack init failure.
- *Wrong/missing laterality in the name* — check the `idf.py menuconfig`
  laterality setting from Stage 1 was actually saved and re-flash if not.
- *VSDS UUID missing from advertisement* — check GATT service
  registration order in `vikzar_ble`'s init; a service registered after
  advertising starts won't appear in the advertisement payload.

**Recovery:** Non-destructive; re-check menuconfig and re-flash as needed.

---

## Stage 4 — Discovering and connecting 2 Smart Pods + 2 EMG Bands simultaneously

**What you're doing:** Running `discover_all_wearables()` (via
`scripts/run_production_pipeline.py`, Stage 9 below) against all 4 powered,
advertising devices at once.

**Expected packet flow:** One BLE scan window (`scan_timeout_seconds`,
default 10s) observing all 4 advertisements, classified by
laterality-specific name prefix into the 4 canonical `device_id`s
(`left_smart_pod`, `right_smart_pod`, `left_emg_band`, `right_emg_band`),
then one `VikzarWearableTransport` connecting to each discovered address
and subscribing to its Stream (`7b9e0002-...`) and Heartbeat
(`7b9e0011-...`) characteristics.

**Expected logs (Python side, INFO level):** One
`production_pipeline.streaming` log line listing `connected_device_ids` —
this is the single log line that tells you which of the 4 production
topologies is actually active this session.

**Success criteria:** `connected_device_ids` contains all 4 device_ids.

**Common failure modes & debugging:**
- *Fewer than 4 devices discovered* — this is not necessarily an error:
  `discover_all_wearables()` returns whatever it saw within the scan
  window, and `create_production_pipeline` runs gracefully with fewer
  (see "graceful degradation" in Part 3's checklist). If you expect 4 and
  see fewer, first re-check Stage 3 passed for the missing device(s)
  independently, then check physical BLE range/interference.
  discovery.py explicitly scans the *full* window (not "stop at first
  match") specifically so every device gets an equal chance to be seen.
- *`discovery.duplicate_device_id` warning* — two devices advertised the
  same laterality+role (e.g. two boards both configured as "left Smart
  Pod"); fix the menuconfig laterality on one and re-flash.
  `discover_all_wearables()` keeps the first-seen address and drops the
  duplicate rather than guessing.
- *Connection succeeds then immediately drops* — check BLE range/power;
  `VikzarWearableTransport`/`BLEReceiver` will log a connection error per
  device (`BLEConnectionError`) after exhausting configured retries.
- *`BLEDeviceNotFoundError`* raised entirely — neither a left nor right
  Smart Pod was found at all; `create_production_pipeline` requires at
  least one Smart Pod (an EMG-only topology has no viable synchronization
  group — see `build_production_group_configs`).

**Recovery:** Re-run discovery (it's idempotent — a fresh scan each time);
power-cycle a non-advertising device; move devices closer together to
rule out range.

---

## Stage 5 — Device provisioning verification

**What you're checking:** That each connected device's role/laterality
(set at flash time via menuconfig) is what you intended, before trusting
any data from it.

**How to verify:** Cross-reference Stage 3's advertised name against
Stage 4's `connected_device_ids` mapping — `VKZ-POD-L-XXXX` must map to
`left_smart_pod`, etc. There is no separate provisioning/pairing step in
this architecture (see `discovery.py`'s docstring: name prefix + VSDS
UUID is the entire identification mechanism) — provisioning is a firmware
build-time decision (menuconfig), not a runtime handshake.

**Common failure modes:** A device physically labeled "left" but
menuconfig-provisioned as "right" (or vice versa) — this will not
produce any error anywhere in the pipeline; it will silently produce a
RawFeatureVector with swapped left/right biomarkers. This is the single
highest-value manual check in the whole procedure — verify it by physical
inspection (which unit is on which limb) against the advertised name,
not by trusting labels alone.

**Recovery:** Re-flash with corrected menuconfig laterality.

---

## Stage 6 — Time synchronization verification

**What's actually true about this architecture (read before assuming a
sync step exists):** There is no explicit device-to-device or
device-to-host clock sync step. Each device timestamps its own samples
with `device_timestamp_ms` (firmware's own free-running clock since
boot); the Python `ReferenceTimestampResolver` anchors each
synchronization group's *first* frame to the receiving host's own
wall-clock `received_at` and derives every subsequent frame's
`reference_timestamp` from the device's own relative
`device_timestamp_ms` deltas from there. This is why left and right
groups' `window_start`/`window_end` differ by a small, real amount (see
this phase's Part 1 fix) — each group anchors independently, and that is
by design, not a missing sync step.

**What to verify:** That `reference_timestamp` progresses monotonically
and at a realistic rate (roughly matching wall-clock elapsed time,
allowing for real BLE/notification latency) for each connected device —
not that left and right agree exactly (they will not, and the pipeline
no longer requires them to for risk assessment, per this phase's fix).

**Common failure modes & debugging:**
- *`reference_timestamp` jumps backward or repeats* — a `device_timestamp_ms`
  rollover/reset (e.g. device rebooted mid-session) or a decoder wiring
  bug; check for an unexpected UART reboot log around the same time.
- *Left/right skew far larger than ~1ms (seconds, not milliseconds)* — BLE
  notification queueing/backpressure, not clock drift; check for BLE
  connection quality issues (RSSI, interference) rather than assuming a
  synchronization defect.

**Recovery:** Restart the affected device's connection (Stage 4);
`reference_timestamp` state is per-connection, not persisted.

---

## Stage 7 — VDPP packet verification

**What you're checking:** That real firmware bytes decode correctly —
`app/etl/validation/vdpp.py`'s `VDPPv1Decoder`, already fully unit- and
integration-tested against synthetic streams (`tests/etl/validation/`,
`tests/etl/test_production_end_to_end.py`) — now exercised against real
bytes for the first time.

**Expected packet flow / structure:**
- Header: 22 bytes (`protocol_version=0x01`, `packet_type`, sequence
  number, `device_timestamp_ms`, `payload_length`, plus device identity
  fields).
- CRC: trailing 2 bytes, CRC-16/CCITT-FALSE (poly `0x1021`, init
  `0xFFFF`, no reflection/XOR-out) over header+payload.
- `packet_type`: `0x01` = `SENSOR_DATA`, `0x02` = `HEARTBEAT` (both
  decoded); `0x03` = `DEVICE_INFO` exists in firmware but is not
  consumed by this decoder.
- Smart Pod `SENSOR_DATA` payload: 18 bytes (v1.0: BMI270 accel/gyro x6
  int16 + FSR x3 uint16) or 24 bytes (v1.1: adds ADXL372 x/y/z int16) —
  the decoder dispatches on `payload_length`, both shapes supported.
- EMG Band `SENSOR_DATA` payload: 6 bytes (quadriceps/hamstring/reference
  raw ADC, 3x uint16), arriving batched — 5 packets per BLE NOTIFY (see
  `vdpp_packet_splitter.py`), split back into individual packets before
  decoding.

**Success criteria:** Sustained stream of successfully decoded
`ValidatedPacket`s from all 4 devices, sequence numbers incrementing
without large gaps, zero (or very rare, isolated) CRC rejections.

**Expected logs:** No `PacketValidator` rejection log lines under normal
operation; occasional isolated CRC/framing rejections under BLE
interference are expected and logged, not fatal — `PacketValidator`'s
"log and continue" design means one bad packet never stops the stream.

**Common failure modes & debugging:**
- *Every packet from one device fails CRC* — almost always a framing
  issue (wrong header size assumption, endianness) rather than random
  corruption; compare the raw bytes against the struct layout above
  byte-by-byte for the first packet.
- *`UNRECOGNIZED_PROTOCOL_VERSION` rejection* — firmware and Python
  decoder disagree on `protocol_version`; confirm both sides agree it's
  `0x01` (note the module docstring's own warning: this value
  intentionally collides with an unrelated, older `VDPPv01Decoder`'s
  constant — don't cross-wire the two decoders).
- *Frequent, non-isolated CRC failures* — BLE signal quality, not a
  protocol bug; check RSSI/range/interference before suspecting the
  decoder.
- *Sequence number gaps* — dropped BLE notifications (normal in small,
  isolated amounts under real radio conditions); large or growing gaps
  indicate a connection quality problem, not a decoder bug.

**Recovery:** Non-destructive; reduce BLE distance/interference and
re-observe; a single device's bad stream doesn't require restarting the
others (per-device transports).

---

## Stage 8 — ETL validation

**What you're checking:** Real decoded packets flowing through
Synchronization -> Calibration -> Filtering -> Windowing -> Feature
Extraction -> Feature Validation -> Feature Set Aggregation — all
pre-existing, unmodified ETL stages, reused as-is (`create_production_pipeline`).

**Expected data transformation, in order:**
1. **Synchronizer** routes each `ValidatedPacket` into its
   `SynchronizationGroupConfig` (left/right) based on discovered device
   roles.
2. **Calibrator** applies per-channel calibration functions (currently
   identity-transform defaults — see firmware README's FSR calibration
   note; do not expect calibrated physical units yet).
3. **Filterer** applies signal filtering per channel.
4. **Windower** buffers filtered samples into fixed-duration,
   fixed-stride windows per group, independently anchored per group (see
   Stage 6).
5. **Extractor** computes biomarkers per window (motion domain always;
   muscle domain only if that group's EMG Band is connected — Match Mode
   shape otherwise).
6. **FeatureValidator** applies validation rules, flagging/rejecting
   biologically implausible values.
7. **FeatureSetAggregator** pairs each group's next `ValidatedFeatureSet`
   by arrival order into one `AggregatedFeatureCycle` once every
   configured group has one queued.

**Success criteria:** A steady cadence of `AggregatedFeatureCycle`s
(roughly one per window stride, ~100ms in current defaults) with no
sustained growth in any group's internal queue (a sign one side's data
is arriving much slower than the other's — see FeatureSetAggregator's
documented "no timeout" limitation: it waits forever for a stalled
group).

**Expected logs:** `calibrator.unconfigured_channel` warnings are
expected and benign for any channel with no calibration function
configured (identity default). No `feature_set_aggregator.unconfigured_group`
warnings should appear (that would mean a packet was routed to a group
id that was never configured — a provisioning error, see Stage 5).

**Common failure modes & debugging:**
- *No `AggregatedFeatureCycle`s ever emitted* — one connected group is
  never producing `ValidatedFeatureSet`s (dead queue); check that
  group's device is still connected and streaming (Stage 7) — this is
  FeatureSetAggregator's documented no-timeout limitation surfacing, not
  a bug.
- *Growing memory/latency over time* — same root cause, building up in
  one group's queue.
- *Feature values obviously implausible (e.g. always zero, always
  identical)* — check the raw VDPP payload values from Stage 7 first;
  ETL faithfully propagates whatever the sensor sent.

**Recovery:** Reconnect the stalled device (Stage 4); ETL state does not
need to be restarted independently — it resumes once its input resumes.

---

## Stage 9 — Publisher validation

**What you're checking:** `Publisher` converting each complete
`AggregatedFeatureCycle` into one `RawFeatureVector` with a fresh
`feature_vector_id` (uuid4), and `scripts/run_production_pipeline.py`
(new this phase) actually running this against real hardware and
printing each one.

```bash
# terminal 1: start the real backend first (see Stage 11)
# terminal 2:
python scripts/run_production_pipeline.py \
    --player-id p1 --age 22 --sex M --dominant-leg right \
    --position forward --session-id s1 \
    --backend-url http://localhost:8000 --scan-timeout 10
```

**Expected console output:** One line per published vector —
`[<feature_vector_id>] published_at=<iso8601>` followed by one line per
group showing `window=<start>-<end>ms domains={...}` with real biomarker
values.

**Success criteria:** Both `left_lower_limb` and `right_lower_limb` groups
present in every published vector (2 Pods+2 EMGs topology); `muscle`
domain present in each group's `domains` dict (both EMG Bands connected);
`window` values for left and right differing only by a small (sub-few-ms)
amount — confirms Stage 6's expected skew, not a defect.

**Common failure modes:** See Stage 8 — Publisher only emits once
Aggregation does; a Publisher problem almost always traces back there.

**Recovery:** Same as Stage 8.

---

## Stage 10 — AI inference validation

**Read this before running — only what the current architecture
genuinely supports is described here; nothing below is a workaround.**

There is a real, pre-existing, unresolved incompatibility (documented in
this project's prior integration phase, unchanged by this phase's fix):
the only trained model artifact in this repo expects feature names from
a placeholder Phase 3 dataset schema (e.g.
`feature__motion__mean_angular_velocity`) that real ETL Feature
Extraction does not produce (it computes `peak_angular_velocity`, a
related but different statistic, among other mismatches). Feeding a
**real** RawFeatureVector from Stage 9 into the real, approved
`InferenceEngine` **will** fail with `"Required model feature is
missing: feature__motion__mean_angular_velocity."` (HTTP 422,
`PIPELINE_INPUT_REJECTED`) — this is expected, not a regression, and is
not fixed by this phase (retraining against real ETL-shaped data is the
correct fix, explicitly out of scope — see Part 4).

**What this stage can genuinely validate today:**
1. **Model-loading/registration plumbing**, independent of real ETL, using
   `tests/api/helpers.py::make_raw_feature_vector()` (a schema-compatible
   fixture) — `pytest tests/inference/ tests/api/test_pipeline.py -v`.
   This proves the trained-model-loading and prediction machinery itself
   works; it does not prove the model's predictions are clinically
   meaningful (a separate, also-documented finding: this specific
   undertrained model sometimes produces physically-implausible negative
   muscle-activity values, correctly rejected by the Risk Engine's own
   plausibility check).
2. **The full route/orchestrator/risk-engine/Firebase chain against real
   ETL output**, with `ContractInferenceGateway` substituted for the real
   model (the same substitution `tests/api/test_pipeline.py` already
   establishes as legitimate) —
   `pytest tests/etl/test_production_end_to_end.py -v` — this is what
   proves this phase's Part 1 fix (real bilateral window skew still forms
   one valid cohort) against real, ETL-produced data.

**What cannot be validated tomorrow:** A real trained model's predictions
against real ETL output, end-to-end. This requires retraining against
real (or at least schema-matching) session data — not a bring-up task.

**Recovery / workaround for tomorrow's live demo, if a full pipeline demo
is wanted despite the above:** none that doesn't fabricate results. Do
not substitute `ContractInferenceGateway` in a live/production run and
present its fixed, made-up prediction values as real inference — only
use it in tests, as already established.

---

## Stage 11 — Backend ingestion validation

**What you're doing:** Confirming the real FastAPI backend
(`app.api.server`) is running and correctly processes real vectors.

```bash
uvicorn "app.api.server:create_app_from_environment" --factory \
    --host 0.0.0.0 --port 8000
```

Required environment variables (`APISettings.from_environment`, see
`app/api/configuration.py`): at minimum decide `VIKZAR_AUTH_REQUIRED`
(set `false` for a controlled bring-up session, matching this repo's
test configuration, or provide real credentials), `VIKZAR_FIREBASE_ENABLED`
(`true` to actually sync to Firestore — Stage 12 — plus the
`VIKZAR_FIREBASE_*` credential variables `FirebaseCallableTransportConfig.from_environment`
expects), and `VIKZAR_ARTIFACT_ROOT` /`VIKZAR_MODEL_REFERENCES_FILE` /
`VIKZAR_RISK_POLICY_FILE` / `VIKZAR_BASELINES_FILE` if you intend Stage 10's
real-model path to even attempt to start (it will still 422 per Stage 10,
but the server needs a loadable model reference to start at all if
`firebase_enabled` inference is wired to the real engine rather than a
gateway substitute — check `build_dependencies_from_settings` in
`app/api/server.py` for the exact startup requirements before assuming a
missing file is fatal).

**Expected packet flow:** `POST /api/v1/sessions/start` once per session
(before any vectors), then `POST /api/v1/sessions/{id}/feature-vectors`
once per published `RawFeatureVector` (from Stage 9's script).

**Success criteria (with a real model, per Stage 10's documented gap):**
HTTP 422, `PIPELINE_INPUT_REJECTED`, `"Required model feature is
missing..."` — this is the *expected* success criteria today, not a
failure, given Stage 10's finding. **Success criteria (with
`ContractInferenceGateway`, i.e. running the test suite rather than the
live script against a real model):** HTTP 200 with a real risk assessment
in the response body.

**Common failure modes & debugging:**
- *Connection refused* — backend not started, or wrong `--backend-url`.
- *401/403* — `VIKZAR_AUTH_REQUIRED=true` but no/invalid credentials
  supplied; set `false` for bring-up or supply real auth.
- *422 `"Every risk-history window must contain..."`* — should **not**
  happen anymore after this phase's fix; if it does, that's a genuine
  regression, not expected — stop and investigate `app/risk_engine/validation.py`
  rather than assuming it's the known Stage 10 gap.
- *5xx* — a real backend defect; check server logs directly, this is not
  an expected/documented state.

**Recovery:** Restart the backend process; `ProductionIngestionClient`
already treats a single failed ingestion as non-fatal to the ETL stream
(logs and continues) — you do not need to restart Stage 9's script if the
backend briefly restarts, though in-flight requests during the restart
window will be logged as failures.

---

## Stage 12 — Firestore validation

**Prerequisite:** `VIKZAR_FIREBASE_ENABLED=true` and real
`VIKZAR_FIREBASE_*` credentials (Stage 11) — otherwise nothing reaches
Firestore at all, by design (not a bug to debug).

**What you're checking:** `IngestLiveTickPayload.to_wire()`'s camelCase
output landing in the documented Firestore locations
(`BACKEND_SPECIFICATION.md` §1.9/§21.4 `sessions/{sessionId}/live/current`,
and via `fanOutLiveMonitoring` (Cloud Functions, `vikzar-app/functions/`)
§1.4's `teams/{teamId}/liveMonitoring/{playerId}`).

**Expected document shape:** `sessionId`, `playerId`, `teamId`,
`sequenceNumber`, `tickTimestamp` (ISO 8601), `connectionStatus`
(`connected`/`degraded`/`reconnecting`), a nested `metrics` map
(`currentLoad`, `cumulativeImpacts`, `riskScore`, `riskLevel`, plus
optional fields), `deviceBattery`, `deviceRssi`, `capturePhase`.

**Success criteria:** Documents appear in both collections within a few
seconds of a successful (HTTP 200) ingestion; field set matches exactly
(no extra, no missing keys) — this exact assertion is what
`tests/etl/test_production_end_to_end.py::test_real_firmware_bytes_reach_the_exact_documented_firestore_live_tick_shape`
already verifies against real ETL output (with `ContractInferenceGateway`
substituted per Stage 10's documented gap).

**Common failure modes & debugging:**
- *No documents at all* — check `VIKZAR_FIREBASE_ENABLED`/credentials
  first (Stage 11); check Cloud Functions logs (`firebase functions:log`
  or the Firebase console) for `ingestLiveTick`/`fanOutLiveMonitoring`
  errors second.
- *`teams/{teamId}/liveMonitoring/{playerId}` missing while
  `sessions/{sessionId}/live/current` is present* — `fanOutLiveMonitoring`
  trigger-specific failure; check its logs independently — it's a
  downstream Firestore trigger, not part of the ingestion request path
  itself.

**Recovery:** Non-destructive reads; re-run Stage 9's script to generate
fresh writes; check Firebase project/credentials match the intended
environment (do not point a bring-up session at a production Firebase
project by credential mistake).

---

## Stage 13 — Flutter UI validation

**Read this before attempting — scope this stage honestly.** As of the
current `vikzar-app` state, `lib/features/live_monitoring/` exists only
as directory scaffolding (`.gitkeep` placeholders in every layer,
per its own README: "Not implemented in Phase 4"). **There is no live
Flutter screen that reads and renders `sessions/{sessionId}/live/current`
or `teams/{teamId}/liveMonitoring/{playerId}` yet.** This is not a
bring-up defect to debug — it is unbuilt UI, out of this phase's and
tomorrow's scope (Part 4's constraints explicitly say not to modify
Flutter unless required by the sync fix, which it wasn't).

**What can genuinely be validated tomorrow:** That the Firestore
documents Stage 12 produced are structurally exactly what
`BACKEND_SPECIFICATION.md` §1.4/§1.9/§21.4 already specifies for this
not-yet-built screen to eventually consume — i.e., Stage 12's own
success criteria **is** the Flutter-readiness check available today.
Inspect the documents directly via the Firebase console or
`firebase firestore:get`, not via the app.

**What cannot be validated tomorrow:** Any actual on-device rendering,
because there is nothing to render yet.
