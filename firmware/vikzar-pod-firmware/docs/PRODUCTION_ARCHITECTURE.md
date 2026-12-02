# Production Hardware System Architecture

**Status:** Proposed — pending sign-off before sensor driver implementation begins.
**Scope:** This document lives entirely inside `vikzar-ai/firmware/vikzar-pod-firmware/`.
Nothing in `vikzar-ai/docs`, `vikzar-ai/app`, or `vikzar-app` was read as
mutable input to this design and nothing there was modified. Where this
document proposes something that would eventually require a change to
those locked/existing artifacts (a new Cloud Function, a VDPP protocol
revision, a Firestore field addition), that is called out explicitly as a
**proposed change**, not treated as already-decided.

**Companion document:** [`SAMPLING_ARCHITECTURE.md`](SAMPLING_ARCHITECTURE.md)
covers the per-sensor sampling rate evaluation and ETL synchronization
design in depth; this document assumes its conclusions (IMU 200 Hz / FSR
100 Hz / EMG 500 Hz, batched packets) as context in a few places but does
not re-derive them.

---

## 0. Unit of design: "one production player"

Everything below is designed around the stated unit:

> One production player = Left Smart Pod + Right Smart Pod + Left EMG
> Band + Right EMG Band.

Two hardware SKUs (Smart Pod, EMG Band), each built in two logical
identities (Left, Right) — **not** four different physical designs.
Whether "Left" and "Right" should be a firmware build-time choice or a
manufacturing-time runtime choice is one of the load-bearing decisions in
this document (§1.4) — the current firmware skeleton gets this wrong for
production purposes, and that's flagged explicitly rather than glossed
over.

---

## 1. Device identity and manufacturing provisioning

### 1.1 Three identity layers

A single physical unit needs three distinct, independently-necessary
identifiers. Conflating them (which is easy to do informally) causes real
problems at fleet scale:

| Layer | What it answers | Where it lives today | Mutable? |
|---|---|---|---|
| **BLE MAC address** | "Which radio am I talking to right now?" | Factory-programmed into the ESP32 radio | No (barring a MAC-randomization feature, which this design does not use) |
| **VDPP `device_identifier`** (1 byte) | "What *class* of device is this?" (`SMART_POD_LEFT` / `_RIGHT`, `EMG_BAND_LEFT` / `_RIGHT`) | VDPP v1.0 header, every packet | Fixed by firmware build/config; **not unique** — every Left Smart Pod in the fleet sends the same value |
| **Global Device ID (GDID)** | "Which *specific physical unit*, across the entire fleet, ever manufactured?" | **Does not exist in the current locked spec.** Proposed here. | No, once provisioned |

**This is the central finding of this section:** VDPP's `device_identifier`
byte is a *role tag*, not a fleet-unique identifier. At one-player scale
this is invisible — there's only one Left Smart Pod in range, so "the
device that said `SMART_POD_LEFT`" and "the specific physical unit
assigned to this player" happen to be the same thing. At fleet scale (§9)
they are not: many players each have a "Smart Pod Left" sending the
identical `device_identifier` byte. The only things that disambiguate them
are the BLE MAC address (via the connection itself) and the GDID/serial
number (readable via `DEVICE_INFO`, not present on every streaming
packet). **Every part of this architecture that talks about "the device"
must resolve identity via MAC + GDID, never via `device_identifier` alone.**

Proposal (not a VDPP wire-format change — a laptop/backend-side
convention layered on top of the existing, locked `DEVICE_INFO` fields):

```
GDID format: "SP-" + 8 hex chars   (Smart Pod)   — matches the format
             "EB-" + 8 hex chars   (EMG Band)     already used by
                                                   vikzar-app's Firestore
                                                   devices/{deviceId}
                                                   convention, so no new
                                                   naming scheme is
                                                   introduced.
```

The GDID is written into `DEVICE_INFO.serial_number` (already a 16-byte
ASCII field in the locked VDPP v1.0 spec — no protocol change needed to
carry it) at factory-provisioning time (§1.5).

### 1.2 Serial numbers

`DEVICE_INFO.serial_number` = the GDID above, left-padded/NUL-padded to
16 bytes. One serial number per physical unit, assigned once, never
reused even if a unit is later retired/scrapped (reuse would corrupt
historical data provenance — a retired unit's serial number showing up
again would look like the same unit, not a different one that happens to
share a number).

### 1.3 Hardware revisions

`DEVICE_INFO.hardware_revision` (`uint16`, e.g. `0x0100` = v1.0) is
already defined by VDPP v1.0. Production process requirement: this value
must be set from the **PCB assembly record**, not assumed constant — a
mid-production board respin (component substitution, layout fix) gets a
new revision code, and firmware/ETL must never assume "all Smart Pods have
`hardware_revision == 0x0100`." This is exactly what
`HardwareProvenance.hardware_revision` on the vikzar-ai side already
exists to carry (per the earlier architecture review) — this section just
confirms the firmware-side source of truth for that value is the
provisioning step below, not a compile-time constant.

### 1.4 Firmware revisions — and the Kconfig problem

`DEVICE_INFO.fw_major/minor/patch/build` are already defined. The problem
is upstream of that field: **the current firmware skeleton
(`main/Kconfig.projbuild`) selects device *role* (Pod vs. EMG Band) *and*
*laterality* (Left vs. Right) at compile time.**

- **Role as compile-time** is correct and should stay that way — Pod and
  EMG Band run genuinely different sensor drivers (once written) and are
  reasonably shipped as two firmware binaries.
- **Laterality as compile-time is a manufacturing and OTA liability.**
  Left and Right Smart Pods are the *identical* PCB, identical firmware
  logic, mounted mirror-image — laterality is pure identity metadata, not
  a behavioral difference. Compile-time laterality means:
  - Four firmware binaries to build, sign, and track instead of two
    (Pod, EMG Band), doubling release/QA surface for zero functional
    benefit.
  - A factory flashing error (right binary logic, wrong laterality
    variant) ships a mislabeled unit that is only discoverable once it's
    connected and its advertised name is checked — expensive to catch,
    easy to prevent.
  - Fixing a mislabeled unit in the field requires a full reflash instead
    of a provisioning-data correction.

**Recommendation:** move laterality (and `mount_location`, which has the
same problem) out of `Kconfig` and into the NVS-based provisioning record
described in §1.5, read at boot. Role (Pod vs. EMG Band) stays
`Kconfig`/build-time. This is flagged again as a must-fix-before-
manufacturing item in §10.

### 1.5 Factory provisioning workflow (proposed)

```
 1. PCB assembly + electrical self-test (continuity, power rails)
 2. Flash base firmware image for the SKU (Pod or EMG Band — 2 images
    total, not 4, per §1.4)
 3. Provisioning station writes, over UART/JTOG or a dedicated
    provisioning BLE characteristic:
      - GDID (serial_number)
      - hardware_revision  (from the assembly record, not a constant)
      - laterality (Left/Right)
      - default mount_location
    into a protected NVS namespace, then marks it read-only/locked.
 4. Functional test:
      - Device advertises with the expected VKZ-<ROLE>-<LAT>-XXXX name
      - GATT services enumerate correctly (VSDS, VDTS, DIS, BAS)
      - DEVICE_INFO readback matches what was just provisioned
      - (Once drivers exist) sensor self-test: ADC/SPI reads land in a
        plausible range, IMU WHOAMI register responds, etc.
 5. Register the unit in the fleet inventory — proposed as a new,
    factory-triggered Cloud Function call (or an offline batch import)
    that creates the vikzar-app-side devices/{deviceId} Firestore
    document *before* the unit ever ships, rather than the current
    implicit assumption that a device document is created at first
    field-onboarding. This is a genuine gap: nothing in the currently
    reviewed vikzar-app Cloud Functions creates a devices/{deviceId} doc
    from a factory/inventory event — flagged in §10.
 6. Apply a physical label (QR/barcode encoding the GDID) for warehouse
    and coach-side scanning during assignment (§3).
```

Steps 1–4 are firmware/hardware-side and belong in this repo's eventual
scope. Step 5 is a **proposed vikzar-app/Cloud Function change**, not
something this document or repo implements.

---

## 2. BLE advertisement strategy

### 2.1 Naming convention (already locked, no change proposed)

`VKZ-POD-L-XXXX` / `VKZ-POD-R-XXXX` / `VKZ-EMG-L-XXXX` / `VKZ-EMG-R-XXXX`,
where `XXXX` is the last 4 hex characters of the BLE MAC — already
implemented in `components/vikzar_ble/src/vikzar_ble_gap.c`. Because MAC
addresses are unique per unit, the advertised name is unique across the
entire fleet without any additional coordination. This scales for free —
no change needed regardless of player count.

### 2.2 Discovery and filtering

The laptop-side scanner (bleak, on the Python ETL side — out of scope for
this repo, but the filtering contract matters to firmware/BLE design) must
filter on three independent signals, in this priority order:

1. **Service UUID filter**: only consider advertisements carrying the
   VSDS UUID (`7B9E0001-...`). This alone rejects the overwhelming
   majority of ambient BLE traffic (phones, other wearables, unrelated
   BT devices) in a busy gym/stadium RF environment.
2. **Name-prefix filter**: `VKZ-POD-` / `VKZ-EMG-` as a secondary sanity
   check.
3. **Expected-identity allowlist** — **this is the one that actually
   matters for correctness, not just noise reduction.** BLE has no
   geofencing: a facility running multiple concurrent sessions (multiple
   laptops, each with its own player group) will have every laptop's
   scanner *see* every other session's devices too, if they're all
   advertising in range. The scanner must never "connect to the nearest
   4 devices matching the name pattern" — it must connect only to the
   specific MAC addresses (or GDIDs, resolved to MAC at connect time)
   that the current session's roster resolution (§3.3) says belong to
   *this* session's players. Getting this wrong silently attaches another
   team's player data to the wrong session — a correctness bug, not just
   an inconvenience. This is called out again in §11 as a scalability
   risk.

### 2.3 Pairing / security

The current locked GATT spec configures no bonding, no LE Secure
Connections, and no BLE allowlist. Any BLE-capable device in range can
connect, read `DEVICE_INFO`, and — more seriously — write `COMMAND_REQ`
packets (including `STOP_CAPTURE` and `ENTER_DEEP_SLEEP`) to a Pod or EMG
Band, with no authentication. At a single-player pilot in a controlled
room this is a non-issue. At fleet/stadium scale, with dozens of BLE
peripherals broadcasting a public, predictable name pattern, it becomes a
real (if low-probability) disruption vector: anyone with a BLE-capable
device and the (published, since it's in this very document) command
format could stop or sleep another team's device mid-session.

This is **explicitly not resolved here** — flagged in §10 as an
unresolved decision requiring a product/security call: either (a) accept
the risk for the current deployment scale with it documented as an
accepted risk, or (b) add BLE bonding or a static MAC allowlist
(`ble_gap_wl_set` on the peripheral side) as a near-term hardening pass.

### 2.4 Reconnection

Per-device reconnection is already correctly designed as fully
independent per unit: the peripheral resumes advertising within ~50 ms of
disconnect (`vikzar_ble_gap_start_advertising()`, already implemented),
and the laptop-side transport retries with exponential backoff
(1 s/2 s/4 s, already documented in the locked BLE spec). Section 6
covers what "independent" needs to mean at the *pipeline* level, not just
the *radio* level.

---

## 3. Player-to-device association

### 3.1 The data model question

"How do four devices become one player?" is already representable in the
existing (unmodified) vikzar-app Firestore schema without a structural
change: `devices/{deviceId}` already carries an `ownerId` field, so "this
player's 4 devices" is the query `devices where ownerId == playerId`,
naturally returning at most 4 documents (one per role). **No Firestore
schema change is required for the basic association itself.**

What's missing is everything *around* that basic pointer:

### 3.2 Assignment integrity

A single mutable `ownerId` field per device is enough to answer "who owns
this device right now," but not enough to guarantee **a player has
exactly one of each of the four roles** before a session is allowed to
start, or to preserve **historical provenance** once a device is
reassigned. Proposed additions (Cloud-Function-level, not a rules/schema
rewrite):

- A `validateDeviceSet(playerId)` Cloud Function (or an inline check
  inside session-start) that confirms exactly one
  `SMART_POD_LEFT`/`_RIGHT`/`EMG_BAND_LEFT`/`_RIGHT` is currently owned by
  the player before allowing `startSession` to proceed for that player.
- An **assignment history** record (e.g.
  `devices/{deviceId}/assignmentHistory/{entryId}` with `playerId`,
  `assignedAt`, `unassignedAt`) rather than relying solely on the mutable
  `ownerId` pointer. Reason: a season's worth of sessions must remain
  traceable to "which physical unit produced this data" even after that
  unit is later reassigned to a different player — a single mutable
  pointer loses this the moment reassignment happens.

### 3.3 How coaches assign devices

Proposed workflow: coach scans (or manually enters) each device's
GDID/QR code against a player in the roster UI. Assignment is rejected if
the device is already owned by another active player, or if the device's
last-known battery/connectivity health is stale beyond a threshold. This
is an app/Cloud-Function-side workflow — nothing in this repo implements
it, but the firmware/BLE side must support the read the workflow depends
on: `DEVICE_INFO`'s serial number must be reliably readable on-demand
(already true, already implemented) so a coach's scan-to-confirm step can
verify "the device I just scanned is actually the device that's
physically in my hand," not just trust the printed label.

### 3.4 The laptop-side roster gap

This is a **real, currently-unaddressed integration gap**, worth stating
plainly: the laptop pipeline (`vikzar-ai`) has no direct Firestore read
access (by design — it authenticates as a scoped "ingestion principal"
and only calls a fixed set of Cloud Functions, per the existing,
unmodified `vikzar-app` architecture). None of the currently-documented
Cloud Functions (`startSession`, `ingestLiveTick`, `completeSession`,
`submitAlert`, `submitReport`) return a *roster* — "these 4 MAC addresses
belong to player X." Before a laptop can enforce the allowlist-based
connection strategy in §2.2, it needs this mapping from somewhere.

**Proposed:** a new read-oriented Callable Cloud Function, e.g.
`getSessionRoster(teamId)`, returning `{playerId -> {smartPodLeft:
{gdid, mac}, smartPodRight: {...}, emgBandLeft: {...}, emgBandRight:
{...}}}` for the players about to be recorded, callable by the same
ingestion-principal identity the laptop already authenticates as. This
keeps the existing "Cloud Functions are the only Firebase touchpoint"
boundary intact — it's an additive function, not a change to the trust
model. Flagged again in §10 as a proposed backend change this document
does not implement.

### 3.5 Replacements

A broken/dead device is unassigned (`ownerId` cleared, device status set
to `faulty`/`retired`, an assignment-history entry closed), and a
replacement unit is assigned via the same workflow as a first-time
assignment (§3.3). Because historical sessions reference the *device*
(via GDID, captured in `HardwareProvenance`) and not just "the player's
current Left Pod," replacing a broken unit mid-season does not corrupt or
retroactively re-attribute earlier sessions — provided the assignment
history in §3.2 exists. Without it, this guarantee doesn't actually hold,
which is why §3.2 is a prerequisite, not a nice-to-have.

### 3.6 Transfers between players

Same mechanism as a replacement, but both sides of the transfer must
happen atomically — there must be no window where the device is unowned
by either player (a session could start against it) or owned by both.
Proposed as a single `transferDevice(deviceId, fromPlayerId, toPlayerId)`
Cloud Function performing the un-assign and re-assign as one transaction,
rather than composing two separate calls client-side.

---

## 4. Multi-device synchronization

Four independent BLE peripherals, four independent free-running clocks
(`device_timestamp_ms` is ESP32 uptime, no shared oscillator), streaming
asynchronously into one laptop central. This is the section with the most
consequential *behavioral* (not structural) gaps in the currently locked
spec.

### 4.1 Per-device clock offset — already specified, but under-specified in cadence

VDPP v1.0's `TIME_SYNC_REQUEST`/`TIME_SYNC_RESPONSE` handshake (already
locked) computes round-trip time and clock offset Δt per device. The gap:
**nothing mandates how often this runs.** Read literally, it happens once,
at connect. ESP32's onboard clock source is accurate to roughly
±20–50 ppm untrimmed, which is 70–180 ms of drift *per device, per hour*
if resync only happens once. With four independently-drifting clocks, a
multi-hour training session recorded against a single connect-time offset
could have the four streams' effective time bases diverge by several
hundred milliseconds by the end of the session — large enough to matter
for anything computing cross-limb symmetry or H:Q timing relationships
that depend on the *relative* alignment between, say, the Left Pod and the
Right EMG Band.

**Recommendation:** re-run the `TIME_SYNC` handshake **per device,
independently, every 30–60 seconds** for the duration of a session, not
just once at connect. This is a laptop-orchestration + firmware command-
handling behavior, not a wire-format change — the command already exists
(`COMMAND_ID 0x01`/`0x02`, already implemented in
`task_command_processor.c`). It only needs to be *called on a timer* by
whatever owns the laptop-side session lifecycle.

**Further recommendation:** don't treat each resync as a fresh, unrelated
offset — maintain a small rolling regression of `(Δt, RTT)` samples per
device to estimate a **drift rate** (ppm), not just a point offset. This
lets the laptop *extrapolate* between resyncs rather than treating Δt as a
step function that jumps at each resync boundary (which would otherwise
show up as a visible discontinuity in any merged, cross-device timeline).

### 4.2 Sequence numbers are per-device, not global — a formal rule

Each device's `sequence_number` is independently monotonic and resets to
0 on `START_CAPTURE` (already specified). **Device A's `seq=100` has no
defined relationship to Device B's `seq=100`.** This must never be used
as a merge key across devices. The only valid cross-device ordering key is
each sample's *laptop-master-time* timestamp, computed as
`device_timestamp_ms + Δt` using that device's current (resync-corrected,
per §4.1) offset. Sequence numbers remain useful, but only *within* a
single device's stream, for gap detection (§4.3).

### 4.3 Missing packet handling

The Stream Characteristic is NOTIFY, not INDICATE — there is no ATT-layer
acknowledgment or retry, so a dropped BLE notification is silently lost
by design (this is deliberate, per the original hardware summary's own
rationale: "preventing data bottlenecks"). Production architecture must
treat per-device gaps as an **expected, routine condition**, not an error
state:

- Detect gaps via `sequence_number` discontinuity, independently per
  device.
- Never let one device's gap or slow stream block, delay, or backpressure
  the other three devices' pipelines — this is already an invariant in
  the current firmware design (bounded queues, drop-on-full, never
  block — see `task_sensor_sample.c`/`task_packet_encoder.c`) and should
  be treated as a hard system-wide rule, restated here for the laptop
  side of the pipeline too.
- At the ETL layer, a window/`FeatureVector` group built from a device-
  stream with more than some tolerance of missing samples should be
  flagged at reduced quality (or rejected), following the same pattern
  already established for EMG-domain quality gating in the ground-truth
  QC docs — generalized here to apply per-domain, not just to EMG.

### 4.4 Packet ordering across devices — a formal rule

BLE notification order is preserved *within* one characteristic/one
connection, but there is no defined ordering relationship between
notifications arriving from four *different* peripheral connections at
the OS BLE stack layer. **Application-layer merging must always sort by
converted (laptop-master-time) timestamp, never by arrival order at the
central.** This should be treated as a hard invariant of the merge layer,
not an implementation detail left to whoever writes it.

---

## 5. Battery monitoring

### 5.1 Four independent states, one player-level summary

Each device emits its own `HEARTBEAT` (already specified, 5 s cadence).
The laptop must track four independent `DeviceHealthState` records per
player (`battery_pct`, `millivolts`, `temperature_c`, `charging`,
`low_battery` flag, `last_heartbeat_at`, `connectivity_status`), and
derive one **player-level summary** for dashboard consumption — proposed
as `min(battery across the 4 devices)` as the headline "at risk" number
(a session is only as reliable as its weakest device), with the
per-device breakdown available for detail views.

### 5.2 Two-tier warning, not one

Firmware's existing hard cutoff (`< 3.3 V`, ≈5% SOC, already implemented
in `task_telemetry_power.c`) is a *shutdown* threshold, not a *warning*
one — by the time it fires, the device is seconds from going dark
mid-session. **Recommendation:** add a laptop-side soft warning tier
(e.g. 20% SOC) that surfaces to the coach dashboard well before the
firmware's hard cutoff, giving a coach time to swap the device between
drills rather than losing data mid-session. This is a laptop-orchestration
threshold, not a firmware change — firmware's job is only to report the
number accurately.

### 5.3 Coach dashboard reporting — a proposed contract extension

The existing (unmodified) `teams/{teamId}/liveMonitoring/{playerId}`
document already has a `deviceBattery` field, per the earlier
architecture review, but the currently-documented `ingestLiveTick`
payload shape doesn't clearly account for **four independent battery
readings per player**. Proposed: the laptop's periodic live-tick payload
should carry either the derived min-battery summary (§5.1) plus a
per-device battery array, or at minimum the four raw readings, so the
dashboard field can be populated meaningfully rather than collapsing to a
single ambiguous number. This is the same class of gap already documented
elsewhere in the existing (unmodified) `vikzar-app` ADR log for other
fields (e.g. `cumulativeImpacts` being a placeholder `0`) — flagged here
as a proposed payload-shape addition, not implemented.

### 5.4 ETL implications

A device battery dying mid-session produces a partial record for that
device/domain only. This should be tagged via `HardwareProvenance`-level
provenance (a `battery_dropout` style flag) rather than silently producing
zero/garbage feature values. Encouragingly, this requires **no structural
change** to the current `RawFeatureVector`/`GroupFeatureSet` schema — the
`motion`/`pressure`/`muscle` fields of `GroupFeatureSet` are already
`Optional[DomainBiomarkers]` per the earlier architecture review, meaning
"this domain has no data for this window" is already representable. A
battery-dropout is just one more reason a domain can legitimately be
absent, which the schema already tolerates.

---

## 6. Connection recovery

### 6.1 System invariant

**No single device's connection state may block, pause, or degrade
another device's pipeline.** This is already true at the firmware level
(independent per-device tasks/queues) and must remain true at every layer
above it — one device disconnecting is a per-device event, not a
session-level one.

### 6.2 One device disconnects

Already handled correctly by the existing design: the peripheral resumes
advertising, the laptop transport retries with backoff, and (per this
repo's state machine) the device's local state drops from `RECORDING` to
`ADVERTISING` until it reconnects. The other three devices are
unaffected.

### 6.3 Multiple / all devices disconnect

A distinct condition from a single dropout, and one the current design
doesn't explicitly name: if all four of a player's devices drop
(BLE-adapter-level fault, player leaves range entirely), the session
should transition to a **"player offline"** state distinct from "still
recording" — the ETL/AI pipeline should pause cleanly for that player
rather than emitting zero-valued or stale `FeatureVector`s, and the coach
dashboard should reflect "offline," not silently show the last-known
values as if they were current. If the *adapter itself* is the failure
(shared BLE hardware fault affecting multiple players at once on the same
laptop node), that's a system-level alert distinct from any individual
player's connectivity — proposed as a separate "BLE Adapter Health" alert
class.

### 6.4 Rejoin workflow and data continuity

This is the least-specified area in the currently locked documents, and
needed a judgment call to give concrete guidance:

**Question:** what happens if a device disconnects *mid-recording* and
reconnects later in the same logical session? `START_CAPTURE` resets
`sequence_number` to 0 — if the laptop naively re-sends `START_CAPTURE`
on reconnect, does that mean a *new* logical session, or a *resumed* one?

**Proposed resolution:** on a mid-session reconnect, the laptop re-sends
`START_CAPTURE` with the **same `session_id_hash`** the original capture
used. The ETL/ground-truth layer should treat a `sequence_number` reset
to 0 mid-`CaptureSession` as a formal **segment boundary**, not an error
or a new session — i.e. one `CaptureSession` may be composed of multiple
contiguous `DeviceStreamSegment`s per device, each with its own
`sequence_number` range and laptop-time bounds, all attributed to the same
overall session. This requires no change to the *unit of truth* the
existing ground-truth architecture already uses (windows/segments with
their own sync evidence, per the earlier architecture review's read of
`SynchronizationAudit`/`AlignedTrainingWindow`) — it's an extension of a
pattern that already exists, not a new one. **This proposal needs explicit
sign-off from whoever owns the ETL/ground-truth pipeline** before being
treated as settled — it's a judgment call made here to give the firmware
and laptop-orchestration layers something concrete to build against, not
a unilateral redefinition of someone else's data contract.

---

## 7. Firmware version management

### 7.1 Compatibility checking

`DEVICE_INFO` already exposes `fw_major/minor/patch/build` and
`hardware_revision`. Proposed: the laptop pipeline maintains a
`MIN_SUPPORTED_FIRMWARE` constant (analogous to the existing
`etl_config.py` device-ID constants) and validates it against a device's
`DEVICE_INFO` readback at connection time — rejecting or loudly warning
about devices running firmware older than what the current ETL decoder
understands. This protects against, e.g., a laptop's ETL trying to decode
VDPP v1.0 packets from a device still on the v0.1 development protocol.

### 7.2 Version negotiation

Two logically separate version concepts already coexist cleanly in the
locked spec and should stay separate:

- **Wire protocol version** (`VDPP header.version`, currently fixed
  `0x01`) — a *hard* compatibility gate. A mismatch here means the byte
  layout itself may differ; the existing decoder already rejects unknown
  versions outright, which is correct and needs no change.
- **Firmware semver** (`DEVICE_INFO.fw_major/minor/patch/build`) — a
  *soft* gate. A firmware bump might be wire-compatible but carry
  behavioral changes (bug fixes, new default config) worth warning about
  without hard-rejecting the connection.

### 7.3 OTA readiness

**There is no OTA mechanism today** — this firmware skeleton has no
OTA-capable partition table, and none of the locked architecture
documents specify one. This is fine for a handful of hand-flashed
prototype units; it does not scale past roughly the MVP tier (§9) without
becoming a serious operational burden, and — critically — **a partition
table decision made now is very expensive to change later**: retrofitting
a dual-OTA-bank partition scheme onto units that shipped with a
single-partition layout is not something that can be fixed by pushing an
update; it requires physical reflashing of every already-fielded unit.

**Recommendation:** reserve an OTA-capable partition table
(`ota_0`/`ota_1` + `otadata`) starting from the *very first* manufactured
batch, even though OTA itself is not implemented yet. The transport is a
natural fit for BLE (these devices have no Wi-Fi radio in the current
design) — a future **Firmware Update Service**, a new GATT service beyond
the currently-locked VSDS/VDTS, with the laptop acting as the BLE-to-file
relay. This is scoped as future work, not implemented here, but the
partition-table decision cannot wait — flagged again in §10 as a
must-decide-before-manufacturing item.

---

## 8. Laptop BLE architecture

### 8.1 Roles, precisely

To avoid a common confusion: the **laptop's BLE role is Central**, running
over the host OS's native Bluetooth stack via `bleak` (already the case
in the existing, unmodified `vikzar-ai` ETL receiver,
`app/etl/receiver/bleak_transport.py`) — **not** NimBLE. NimBLE is only
ever the *peripheral*-side stack, i.e. this firmware. The two BLE stacks
never need to agree on anything beyond the GATT/GAP wire behavior the
locked spec already defines.

### 8.2 Connecting to four devices simultaneously

One modern Bluetooth 5.x adapter comfortably supports far more than four
simultaneous connections at the controller level — this is not the
limiting factor for a single player. The design already handles this
correctly per-device (independent async connections, independent bounded
queues on both the firmware and, by extension, the laptop side) — no
architectural change is needed for the 1-player case.

### 8.3 Throughput, concretely

At the *current* locked 100 Hz uniform rate: Smart Pod payload 18 B →
42 B/packet × 100/s ≈ 4.2 KB/s; EMG Band payload 6 B → 30 B/packet ×
100/s ≈ 3 KB/s. One player's four devices ≈ **~14.4 KB/s** combined
application payload. This is trivial for any BLE 5.x link — the real
constraint is not raw bytes/sec, it's **connection-interval scheduling**:
each device wants a 7.5–15 ms interval (already specified), and a single
BLE controller must time-slice radio access across every simultaneous
connection plus any active scan window. Four connections scheduling at
7.5–15 ms each is comfortably within reach of essentially any controller.
This stops being true well before 50 simultaneous connections on one
adapter — quantified further in §9.

### 8.4 Multiple adapters / multiple laptops

Not needed at 1-player or MVP (5-player) scale. Becomes the primary
architectural lever at 20+ player scale — covered in §9, not repeated
here.

### 8.5 Resource management

Firmware-side, each ESP32 only ever manages its own sensors — there is no
cross-device coupling on the peripheral side regardless of fleet size,
which is a genuinely good property of the current design worth stating
plainly (it's why §9 concludes firmware needs zero changes to scale).
Laptop-side, the natural pattern (matching `bleak`'s async model) is one
task per BLE connection feeding a shared, per-device-bounded ingestion
queue, with the same drop-never-block backpressure policy already used in
this firmware's own queues.

### 8.6 Failure recovery

Per-device reconnection is already covered (§6.2). A distinct failure
mode not currently addressed anywhere: the **adapter itself** failing
(driver crash, USB BT dongle reset). This needs a supervisory check —
"zero devices connected or discoverable for longer than expected given
known-present hardware" — that triggers an adapter-level recovery attempt
or operator alert, distinct from and layered above normal per-device
reconnect logic. Proposed as an addition to the laptop-side BLE receiver
layer; not implemented here.

---

## 9. Multi-player scaling

### 9.1 The headline finding

**The firmware requires zero changes to support any of these scales.**
Every ESP32 in the fleet is, from its own point of view, always "one
device talking to whichever central is currently connected to it" — it
has no concept of fleet size, player count, or how many other devices
exist. The entire scaling story lives in the laptop/orchestration/cloud
layers. This is worth stating explicitly because it's a genuinely
favorable property of the current design, not something that had to be
added — it falls out of the fact that nothing in the firmware or VDPP
protocol references anything beyond "my own four sensor channels and my
own BLE connection."

### 9.2 1 player

4 devices, 1 laptop. Trivial case — the architecture as designed today
(this repo's firmware, the currently-locked BLE/VDPP specs, a single
`bleak`-based laptop central) handles it natively with no additional
design work.

### 9.3 5 players (MVP)

20 devices, 1 laptop. Per the throughput math in §8.3, aggregate
application payload ≈ 72 KB/s, ≈2,000 packets/s — comfortably within a
single modern laptop's processing capacity (CRC-16 + small struct decode
per packet is microseconds of work; even generously budgeting for
per-packet Python overhead, 2,000 pkt/s is not a demanding rate for a
single process). **This is the scale at which connection-interval
scheduling contention across 20 simultaneous connections first becomes
worth empirically validating** rather than trusting the math — flagged in
§11 as the first required load-test checkpoint. Architecturally: still one
laptop, one `bleak` central, one ETL process — no design change from the
1-player case, just 5× the device-instance count of the same per-device
pattern.

### 9.4 20 players

80 devices. **This is very likely beyond a single adapter/laptop's
reliable capacity.** Most BLE central stacks begin struggling to maintain
low-latency connection scheduling well before 80 simultaneous
connections, and even where a controller nominally *permits* that many
connections, radio time-division degrades effective connection intervals
under contention — precisely when reliability matters most (missed
samples during exactly the high-load moments the system exists to
capture).

**Architectural change required:** a **multi-node** architecture. Each
node (one laptop or equivalent edge-compute device) handles roughly the
same player count already validated at MVP scale (§9.3) — i.e. 20 players
→ approximately 4 nodes at 5 players/node, pending the load-test results
from §9.3 refining that ratio. This requires:

- A **session-orchestration layer** to assign player groups to specific
  nodes (does not exist today).
- Each node continues to run its own independent ETL+AI pipeline — this
  is not a new idea, it's the *same* "laptop is a sole compute node"
  design already used for one player, just instantiated N times.
- Each node syncs to the **same shared Firebase project** through the
  **same Cloud-Functions-only contract** already designed — no change
  needed there, since each node is simply another instance of the same
  "ingestion principal" identity pattern.
- The coach dashboard side of this already scales for free: Firestore
  reads by `teamId` don't care which laptop node wrote a given session —
  this is a validating finding, not a gap.

### 9.5 50 players

~200 devices, roughly 10 nodes at a 5-players/node ratio (fewer if
load-testing at 20-player scale reveals a safely higher per-node
capacity). New considerations beyond the 20-player case:

- **Node orchestration becomes a real operational problem**, not just an
  assignment table: which node is assigned which players, node health
  monitoring, automatic failover if a node crashes mid-session for its 5
  players. Proposed as a lightweight "node registry" — this is genuinely
  new infrastructure, not an extension of anything in the currently
  reviewed architecture, and should be scoped as its own project phase
  rather than retrofitted ad hoc when the need becomes urgent.
- **RF/spectrum planning becomes a real constraint.** ~200 BLE devices
  plus ~10 laptops' worth of BLE radios, all operating in the shared
  2.4 GHz band (also shared with Wi-Fi) at a single facility, is a
  legitimate RF engineering concern, not a software one. A site RF survey
  and channel-planning exercise should be a formal pre-deployment step at
  this scale — flagged here as out of this document's competence to
  resolve, not silently ignored.
- **Manufacturing/provisioning throughput** (§1.5) needs to be efficient
  and barcode-driven, not manual data entry, to provision ~200 units in a
  reasonable timeframe.

### 9.6 Scaling summary table

| Scale | Devices | Laptop nodes | Firmware changes | New infrastructure needed |
|---|---|---|---|---|
| 1 player | 4 | 1 | None | None |
| 5 players (MVP) | 20 | 1 | None | Empirical load test (§11) |
| 20 players | 80 | ~4 | None | Session-orchestration layer, multi-node deployment |
| 50 players | ~200 | ~10 | None | Node registry/fleet management, RF site survey, provisioning throughput tooling |

---

## 10. Remaining unresolved hardware/system decisions

Consolidated from every section above, in priority order:

1. **[Must decide before manufacturing]** Move laterality and
   `mount_location` from `Kconfig` (compile-time) to NVS-based
   provisioning (runtime, factory-written) — §1.4. Cheap now, expensive
   (reflash-only) after units ship.
2. **[Must decide before manufacturing]** Reserve an OTA-capable
   partition table (`ota_0`/`ota_1`/`otadata`) even though OTA itself
   isn't implemented yet — §7.3. Same asymmetry: free now, very expensive
   later.
3. **Dedicated high-g impact sensor (ADXL372 or equivalent).** Present in
   the original prototype hardware summary, absent from the current
   locked production docs with no stated reason (flagged as a
   documentation contradiction in the prior architecture-review phase).
   The sampling-rate analysis in `SAMPLING_ARCHITECTURE.md` raises the
   stakes on this: without a dedicated high-bandwidth impact sensor, the
   *main* IMU is the only source of sharp-impact data, which is part of
   why this document's companion recommends raising IMU sampling to
   200 Hz rather than leaving it at 100 Hz. Still an open BOM decision.
4. **IMU part number.** Still unnamed in the production docs (the earlier
   architecture-review phase's finding stands unchanged).
5. **Battery telemetry approach** (dedicated fuel-gauge IC vs. ADC
   voltage-divider) — unresolved, carried over from the prior phase.
6. **BLE security posture** (§2.3) — accept current no-bonding design as
   a documented risk, or add bonding/allowlisting before fleet-scale
   deployment.
7. **Deep-sleep wake source** (RTC timer vs. GPIO) — carried over from
   this repo's own prior-phase `TODO(hardware)` markers in
   `task_command_processor.c`/`task_telemetry_power.c`.
8. **VDPP v1.1 protocol evolution** (per-domain packet types + batching,
   detailed in `SAMPLING_ARCHITECTURE.md`) — needs a formal spec update
   and sign-off from whoever owns `VDPP_v1.0.md`, not a unilateral change
   from this repo.
9. **Multi-node orchestration architecture** (§9.4–9.5) — needs its own
   design phase before attempting 20+ player deployments; not solvable as
   a side effect of anything in this document.
10. **Two-devices-per-role provisioning** (i.e. the existing `vikzar-ai`
    `SMART_POD_DEVICE_ID` singular-constant gap identified in the
    prior-phase review) is subsumed by, and should be resolved alongside,
    the GDID scheme in §1.1 — noted here so it isn't lost.

---

## 11. Final architecture audit

A dedicated pass looking specifically for hidden assumptions, risks, and
anything that gets harder — not easier — after manufacturing locks
hardware in place.

**Hidden assumptions**
- That `device_identifier` uniquely identifies a physical unit (§1.1) —
  false at fleet scale; every part of the system must resolve identity
  via MAC + GDID.
- That a device's `sequence_number` means anything across devices (§4.2)
  — it doesn't; only converted timestamps are a valid cross-device key.
- That "connect to the 4 devices matching the expected name pattern" is a
  safe discovery strategy (§2.2) — it isn't once more than one session
  can be in BLE range of more than one laptop simultaneously.

**Synchronization risks**
- No mandated periodic time-resync cadence (§4.1) — multi-hour sessions
  can silently accumulate hundreds of ms of cross-device drift.
- Undefined mid-session reconnect semantics (§6.4) — resolved here with a
  concrete proposal, but needs explicit ETL/ground-truth sign-off before
  being load-bearing.

**Packet / BLE bottlenecks**
- One-sample-per-packet framing wastes a large fraction of airtime on
  envelope overhead for the smaller payload types (up to ~66% overhead
  for a lone IMU sample) — quantified and addressed via batching in
  `SAMPLING_ARCHITECTURE.md`.
- No BLE allowlisting/bonding (§2.3) is simultaneously a security gap and
  a correctness risk (cross-session device attachment) at multi-laptop
  scale.

**Battery concerns**
- Single hard cutoff with no upstream soft-warning tier (§5.2) — a coach
  currently gets no advance notice before a mid-session device loss.
- EMG Band's recommended sampling-rate increase (see companion doc)
  changes its battery-life profile relative to the Pods in a way that
  hasn't been empirically measured on real hardware yet.

**Timestamp risks**
- `device_timestamp_ms` is uptime-based, not wall-clock — never
  meaningful without also knowing that device's current Δt. Easy to
  misuse in future debugging/monitoring tooling if this isn't documented
  where whoever builds that tooling will actually see it (noted here,
  should also be noted in any future ops/runbook documentation, which is
  out of this repo's scope to write).
- If batching (companion doc) is adopted, per-sample timestamps become
  *inferred* (`t0 + i × interval`) rather than measured — silently wrong
  if the sampling ISR ever jitters, with no on-wire signal that it
  happened. Recommend a future diagnostic jitter counter, not a blocker.

**Scalability risks**
- The 5-players-per-node capacity figure is back-of-envelope math, not
  measured (§9.3/§11 both flag this) — a hard prerequisite before
  committing to a specific production ratio.
- No node-orchestration layer exists for 20+ player scale (§9.4) — a new
  subsystem, not an extension.

**Firmware maintainability / OTA readiness**
- Four firmware binary variants today (Pod/EMG × Left/Right) instead of
  two — both a manufacturing risk (§1.4) and an OTA-fleet-management
  complication (more binary variants to track and push updates to).
- No OTA partition table reserved (§7.3) — the single highest-cost item
  to fix late rather than early on this entire list, since it is the one
  genuinely irreversible-without-physical-reflash decision.

**What would become painful specifically *after* manufacturing** — the
two items that are cheap today and expensive-to-impossible later, called
out once more because they're the ones that actually need a decision
before any units are built, not just before driver code is written:
1. OTA partition table reservation (§7.3, §10.2).
2. Laterality/mount-location as NVS-provisioned data instead of
   `Kconfig` (§1.4, §10.1).

---

## 12. Final recommendation

See `SAMPLING_ARCHITECTURE.md` §7 for the sampling-rate-specific version
of this call. At the system level:

**The current locked VDPP v1.0 / BLE GATT / firmware architecture is
sufficient to begin sensor driver implementation exactly as specified**
(100 Hz uniform rate, single combined Smart Pod payload) — there is no
technical blocker to starting IMU/FSR/EMG drivers today against that
design, and this repo's existing skeleton is compatible with it.

However, this document and its companion recommend a **per-sensor
sampling-rate change with batched packet framing** that is technically
stronger for the stated goal (ACL injury detection fidelity) and would
require a **VDPP v1.1 protocol revision** to implement cleanly. Building
drivers against the current v1.0 combined-payload model first, and then
changing the wire format afterward, means rewriting the drivers rather
than writing them once. Given that **no hardware has been manufactured
and no drivers exist yet**, this is the cheapest point in the entire
project lifecycle to make that call — the cost today is a specification
update; the cost after driver implementation begins is a rewrite.

**Recommendation:** before starting sensor driver implementation, obtain
explicit sign-off on three things, in this order:
1. The per-sensor sampling rate and batching design
   (`SAMPLING_ARCHITECTURE.md`).
2. The two must-decide-before-manufacturing items (§10.1, §10.2 /
   §11's closing pair).
3. A position on the BLE security posture (§2.3) — even if the position
   is "accepted risk for now," it should be a decision, not a default.

Once those three are settled, this architecture is ready for sensor
driver implementation to begin.
