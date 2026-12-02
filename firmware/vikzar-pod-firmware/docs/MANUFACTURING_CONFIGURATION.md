# Manufacturing Configuration Specification

**Status:** Proposed specification — **not yet applied to this repo's
actual project files** (`Kconfig.projbuild`, `sdkconfig.defaults`,
`vikzar_config`/`vikzar_ble`, no `partitions.csv` exists yet). This
document is the design; §7 lists exactly what would need to change in the
existing skeleton to implement it, and §8 answers directly whether
sensor driver work can start before that happens.

**Scope:** New documentation inside
`vikzar-ai/firmware/vikzar-pod-firmware/` only. Nothing in `vikzar-ai` or
`vikzar-app` was read as mutable input or modified.

**Relationship to the other two docs:** builds directly on
[`PRODUCTION_ARCHITECTURE.md`](PRODUCTION_ARCHITECTURE.md) §1 (device
identity/provisioning) and §10 (the two must-decide-before-manufacturing
items: NVS-based laterality, OTA partition reservation). This document
makes both of those concrete and final. It does not revisit sampling
rates — see [`SAMPLING_ARCHITECTURE.md`](SAMPLING_ARCHITECTURE.md) for
that.

---

## 1. GDID format and factory provisioning workflow

### 1.1 Format

```
<ROLE>-<8 hex chars>
  ROLE: "SP" (Smart Pod) | "EB" (EMG Band)
  e.g.  SP-00A1F23C
        EB-00A1F23D
```

Matches the existing, unmodified `vikzar-app` device-ID convention
exactly (`"SP-" + 8 hex`, `"EB-" + 8 hex`, per
`PRODUCTION_ARCHITECTURE.md` §1.1) — no new naming scheme is introduced
at the fleet-identity level.

### 1.2 Design principle: the GDID is opaque

The 8 hex characters are a **centrally-allocated sequential counter, per
role, per-SKU** — not a hash, not a MAC derivative, and deliberately not
encoding laterality, hardware revision, or manufacture date. This is a
deliberate identifier-design choice, not an oversight:

- **Sequential, not random or MAC-derived**, because manufacturing lot
  tracing and RMA workflows benefit from being able to infer
  approximate production order from the ID, and because a MAC-derived ID
  would re-introduce the exact "identity == radio" conflation problem
  `PRODUCTION_ARCHITECTURE.md` §1.1 identified as the core flaw in
  relying on `device_identifier` alone.
- **Opaque otherwise**, because laterality, hardware revision, and
  manufacture date are all things this document places in NVS (§4),
  looked up *by* the GDID — never decoded *from* it. An identifier that
  encodes mutable-adjacent facts about a unit becomes wrong the moment
  one of those facts needs correcting (e.g. a mislabeled laterality found
  during functional test, §1.4) without the identifier itself needing to
  change. Keeping the GDID pure avoids that class of problem entirely.

### 1.3 Allocation mechanism

A minimal **Factory Allocation Service** (proposed — a new, small Cloud
Function or equivalent ledger, not implemented in this repo) issues the
next sequential counter value on request, scoped independently per role
(`SP` and `EB` counters never collide, never share a sequence). Two
requirements on it:

- **Atomicity**: two simultaneous requests from two provisioning stations
  (multiple production lines) must never receive the same value —
  ordinary transactional counter-increment semantics, not a novel
  requirement.
- **Offline tolerance**: a provisioning station should not be unable to
  provision units purely because it lost network connectivity mid-shift.
  Proposed mitigation: a station can pre-request a **block** of N GDIDs
  (e.g. 100) during a connectivity window and consume them locally
  against a local counter, reporting usage back to the central service
  once reconnected. This bounds the "how many units can this station
  provision before it absolutely must reconnect" question to a
  configurable, known block size instead of an unbounded outage risk.

### 1.4 Provisioning workflow (final)

```
Station 1 — PCB Assembly + Electrical Self-Test
    Continuity, power-rail checks. Fail => scrapped/reworked, never
    reaches Station 2.

Station 2 — Firmware Flash
    Flash the base firmware image for the unit's SKU (Pod or EMG Band —
    2 images total; see §2 for why laterality is NOT baked in here).
    Initial image is written directly into the ota_0 slot (§5) with
    otadata initialized to point at ota_0 as active — the standard
    ESP-IDF pattern for a factory-flashed image on an OTA-capable
    partition table with no separate factory partition.

Station 3 — Provisioning
    - Request one GDID from the Factory Allocation Service (§1.3).
    - Write the full NVS provisioning record (§4) over UART/JTAG via a
      dedicated factory fixture: gdid, role (cross-check against the
      firmware image's own compiled-in role, §2.3), laterality,
      default mount_location, hardware_revision (from the Station-1
      assembly record, not a constant), manufacturing_date,
      mfg_line_id, and a reserved/placeholder calibration blob (§4.5).
    - Compute and write the record checksum. Do NOT set `locked=1` yet
      — that only happens after Station 4 passes.

Station 4 — Functional / RF Test
    - Device boots, reads back its own provisioning record, confirms
      checksum validity.
    - BLE advertises with the expected VKZ-<ROLE>-<LAT>-XXXX name,
      derived from the just-provisioned laterality (not Kconfig — this
      is itself part of what Station 4 is verifying, §2).
    - GATT services enumerate correctly (VSDS, VDTS, DIS, BAS).
    - DEVICE_INFO readback matches exactly what was written in
      Station 3.
    - (Once drivers exist) sensor self-test: ADC/SPI reads land in a
      plausible range, IMU WHOAMI register responds as expected, etc.
    - Pass => write `locked=1` to the provisioning record (§4.6) and
      transition the unit out of Provisioning Mode into Operational
      Mode (§3.6). Fail => see §1.5.

Station 5 — Calibration
    Placeholder. The actual calibration methodology and per-mount
    calibration values do not exist yet — this was already flagged as
    an open item in the prior architecture-review phase
    ("app/etl/calibration/ remains at its current dev-placeholder
    (identity-transform) state"). §4.5 reserves NVS space for this;
    it does not resolve the methodology.

Station 6 — Fleet Registration
    Proposed Cloud Function call, authenticated as a factory-scoped
    principal, creates the vikzar-app-side devices/{deviceId} Firestore
    document (status = in_inventory) keyed by the GDID, before the unit
    ever ships. This is the same gap already flagged in
    PRODUCTION_ARCHITECTURE.md §1.5 step 5 — restated here as the final
    step of a now-fully-specified workflow, not implemented in this
    repo.

Station 7 — Label and Pack
    QR/barcode label encoding the GDID, for warehouse and coach-side
    scanning during assignment (PRODUCTION_ARCHITECTURE.md §3.3).
```

### 1.5 Failed-unit handling

A unit that fails Station 4 already has an **allocated, written, but
unlocked** GDID and provisioning record. Two options, and the recommended
one:

- **Scrap the GDID permanently** (mark it void in the allocation ledger,
  never reused, unit discarded or sent for rework under a fresh future
  GDID once actually fixed). Simple, but wasteful if the failure was
  something trivial and reworkable (e.g. a bad solder joint fixed and
  re-tested).
- **Recommended: allow re-provisioning, but only while `locked=0`.**
  Since Station 4 hasn't set the lock bit yet, Station 3 can simply be
  re-run — same GDID, corrected data if the original write was itself
  wrong, or same data if the fix was electrical/mechanical. The `locked`
  flag (§4.6) is exactly the boundary that makes this safe: **once a unit
  passes Station 4 and ships, `locked=1` makes this re-provisioning path
  unavailable over the normal factory fixture path** (§3.6/§6 covers the
  distinct, more restrictive field/RMA case).

---

## 2. Runtime NVS laterality (replacing compile-time Kconfig)

### 2.1 The boundary rule

Restated precisely, since it's the organizing principle for this whole
section: **compile-time (`Kconfig`) is for anything that changes what
code runs; NVS-provisioned runtime data is for identity/metadata that
never changes behavior, only what a unit reports about itself.**

- **Role (Smart Pod vs. EMG Band): stays `Kconfig`.** Different physical
  sensors, different drivers (once written), genuinely a different
  firmware image. Two binaries, not four.
- **Laterality (Left vs. Right): moves to NVS.** Identical PCB, identical
  firmware logic, mirror-image mounting only. No behavioral difference
  whatsoever — purely a fact the unit needs to *report* (in its
  advertised name, in its VDPP `device_identifier` byte, in
  `DEVICE_INFO`), not something that should require a distinct binary.
- **`mount_location`: also moves to NVS**, as a **factory-set default**
  only (see §2.5 for why this one is slightly different from laterality).

### 2.2 Boot-time behavior

A new component, `vikzar_provisioning` (design only — not implemented in
this repo yet, per §7), owns reading the `vkz_prov` NVS partition (§4) at
boot, before `vikzar_ble_init()` or `vikzar_tasks_init()` run:

```
vikzar_provisioning_init():
  1. Open the "vkz_prov" NVS partition/namespace read-only.
  2. Read the `magic` key. If missing or wrong value => UNPROVISIONED.
  3. Read all remaining keys (§4), compute the checksum over them, and
     compare against the stored `checksum` key. Mismatch => CORRUPT.
  4. Check `locked == 1`. If 0 => UNVERIFIED (provisioned but never
     passed Station 4 — should never leave a factory in this state, but
     must be handled, not assumed impossible).
  5. Cross-check the stored `role` value against the firmware's own
     compile-time Kconfig role (§2.3). Mismatch => ROLE_MISMATCH.
  6. All checks pass => PROVISIONED. Laterality, mount_location, GDID,
     hardware_revision become available via vikzar_provisioning_*()
     accessors, replacing the current Kconfig-backed
     vikzar_config_laterality() / vikzar_config_default_mount_location().
```

### 2.3 Why the role cross-check matters

This catches a real, concrete manufacturing failure mode: **the wrong
firmware binary flashed onto a board** (Station 2 error — an EMG Band
board flashed with Pod firmware, or vice versa). Without this check, such
a unit would boot, run the wrong sensor drivers against wrong hardware,
and produce silently garbage or nonsensical data rather than failing
loudly. With it, `vikzar_provisioning_init()` catches the mismatch at the
earliest possible point (before advertising even starts) and refuses
normal operation (§2.4).

### 2.4 Never silently default

**A unit in any state other than `PROVISIONED` must never fall back to a
default role/laterality/mount and advertise as if nothing were wrong.**
This is the single most important behavioral rule in this section — a
silent default (e.g. "assume Left if unprovisioned") would produce a unit
that looks completely normal on a BLE scan while actually reporting
fabricated identity, which is a far worse failure mode than an obviously
broken one. Instead:

- The system state machine (`components/vikzar_state_machine`) gains a
  distinct **`UNPROVISIONED`** condition, checked before
  `VIKZAR_EVENT_BOOT_COMPLETE` is even allowed to fire — a unit in this
  state never reaches `ADVERTISING` in its normal form.
- Instead, it advertises using an unmistakable, distinct local name —
  proposed: `VKZ-UNPROV-XXXX` — so a factory technician or field
  operator sees immediately, on any generic BLE scanner, that something
  is wrong, rather than a plausible-looking `VKZ-POD-L-XXXX` that happens
  to be lying.
- No GATT service beyond a minimal read-only status characteristic is
  exposed in this state (no VSDS/VDTS — there is no valid identity to
  stream data under).
- The only way out of `UNPROVISIONED` is a fresh Station 3 run (factory
  fixture, UART/JTOG) — not a BLE-writable recovery, consistent with
  §3.6's "provisioning data is never BLE-writable, in any build" rule.

### 2.5 `mount_location`: factory default, not permanently fixed

Laterality is permanent for the life of a unit — a Left Pod is always a
Left Pod. Mount location is conceptually softer: the same physical Smart
Pod could plausibly be remounted (shin guard vs. compression sleeve)
across different deployments without that being a manufacturing defect to
correct. Recommendation: NVS stores a **factory default**
`mount_location` (used as the VDPP header value unless overridden), with
a *session-time* override mechanism (e.g. carried in the existing
`START_CAPTURE` command payload, or a small new command) left as a
**minor open item** — not resolved here, since it's secondary to the
laterality question this phase was scoped around, but noted so it isn't
lost. Re-flashing NVS for a routine remounting choice would be
disproportionate; a lightweight runtime override is the right shape for
this, whenever it's designed.

---

## 3. Production BLE security model

### 3.1 Constraint that shapes every decision here

These are headless sensors: **no display, no keyboard, no button, no
out-of-band channel** (no NFC in the current BOM). Every security
decision below follows from that one hardware fact, and the honest
tradeoffs it forces are stated explicitly rather than glossed over.

### 3.2 Pairing strategy: Just Works

With no I/O capability on either side that could support Passkey Entry or
Numeric Comparison, and no OOB channel, **Just Works is the only pairing
method available** — this isn't a preference, it's the only option a
headless sensor with this BOM has. IO capability is configured as
`BLE_HS_IO_NO_INPUT_OUTPUT` on the peripheral (NimBLE `ble_hs_cfg.sm_io_cap`).

### 3.3 Secure Connections: mandatory, Legacy Pairing disabled

Two pairing protocol generations exist in BLE: **Legacy Pairing** (weaker
key derivation, vulnerable to passive eavesdropping by an attacker who
captures the pairing exchange) and **LE Secure Connections** (SC, uses
ECDH P-256, immune to that passive-eavesdropping attack even under Just
Works). There is no reason to support Legacy Pairing here: both ends of
every connection are under this project's control (this firmware, and the
laptop's own OS Bluetooth stack via `bleak`) — there is no legacy-device
interoperability requirement forcing a fallback. ESP32-C3 has ample
headroom for ECDH P-256.

**Decision: `ble_hs_cfg.sm_sc = 1` (mandatory Secure Connections), Legacy
Pairing rejected outright.** This removes the passive-eavesdropping risk
entirely; what remains is the Just-Works-specific active-MITM exposure
during the pairing handshake itself, addressed in §3.5.

### 3.4 Bonding: yes, single-bond, with an authenticated re-pair path

**Bonding is enabled** (`ble_hs_cfg.sm_bonding = 1`) — sessions repeat
with the same laptop/team combination regularly, and re-pairing on every
reconnect would both add latency exactly when fast mid-session recovery
matters most (`PRODUCTION_ARCHITECTURE.md` §6) and repeat the
Just-Works MITM exposure window on every single reconnect instead of
once.

Beyond "bonding on," the concrete production policy:

- **`CONFIG_BT_NIMBLE_MAX_BONDS = 1`** — a unit remembers exactly one
  bonded peer. This is a deliberate simplification: these are
  single-owner-at-a-time sensors (assigned to one player, connected to
  one laptop node at a time per `PRODUCTION_ARCHITECTURE.md`'s
  laptop-centric architecture), not multi-central devices.
- **Reject new pairing requests while a bond already exists.** Left
  unrestricted, any nearby device could complete a fresh Just-Works
  pairing and either overwrite the existing bond or (depending on config)
  add a second one — neither is acceptable for a fielded unit. With
  `MAX_BONDS = 1` and new-pairing rejection while bonded, an unbonded
  attacker can still form a GAP-level *connection* (BLE doesn't gate that)
  but gets nothing useful: every custom characteristic requires
  encryption (§3.5), and pairing itself is refused.
- **Legitimate transfer path**: a device moving between teams/laptops
  (`PRODUCTION_ARCHITECTURE.md` §3.6) needs its existing bond cleared
  before it can pair with a new owner. Proposed: an **authenticated
  "forget bond" command**, sent over the *existing, already-encrypted*
  bonded connection (i.e. the current legitimate owner must explicitly
  release it — a device can't be un-bonded by a third party who was never
  bonded to it in the first place). If the old owner is unreachable
  (lost/broken device, no way to issue that command), the fallback is the
  same physical-access factory/RMA path used for re-provisioning (§3.6) —
  not a BLE-exposed override under any circumstances.

### 3.5 Encryption: mandatory, link-wide, uniformly across all characteristics

Rather than picking and choosing which characteristics require encryption
(the BLE spec convention of leaving some Device Information Service
fields world-readable), **this design requires encryption for every
characteristic on the peripheral, including DIS and BAS** — a
deliberately stricter-than-default choice, stated explicitly as a
deviation rather than an oversight. Reasoning: DIS/BAS readability
without encryption would let an unauthenticated scanner enumerate a
device's model/manufacturer/battery level for free — low-severity on its
own, but there's no cost to closing it off given every other
characteristic already requires encryption, and uniform policy is easier
to reason about and audit than a per-characteristic exception list.
Implemented via `BLE_GATT_CHR_F_READ_ENC` / `_WRITE_ENC` flags on every
characteristic definition (an addition to the flags already set in
`components/vikzar_ble/src/vikzar_ble_gatt_svc.c` — see §7).

### 3.6 Debug vs. production behavior

Two build variants, gated by a new `Kconfig` choice (`VIKZAR_BUILD_TYPE`,
alongside the existing `VIKZAR_DEVICE_ROLE`/`VIKZAR_LATERALITY` — noting
laterality itself is being removed from `Kconfig` per §2, so this choice
takes its place there):

| | Debug build | Production build |
|---|---|---|
| Bonding/pairing | Relaxed — repeated re-pairing allowed, `MAX_BONDS` higher, useful for bench testing with generic tools (e.g. nRF Connect) | Strict single-bond, reject-while-bonded (§3.4) |
| Characteristic encryption | Relaxed/optional, for easy inspection with unauthenticated tools during bring-up | Mandatory on every characteristic (§3.5) |
| Logging | Verbose (`DEBUG`/`VERBOSE` levels enabled per-tag via `vikzar_log`) | `INFO` and above only |
| Debug-only commands (e.g. "erase provisioning", "dump NVS") | Present | **Not compiled in at all** — physically absent from the binary, not merely disabled at runtime |
| Provisioning writes over BLE | N/A — never exposed in either variant | Never exposed (§2.4, §6) |

The "compiled out, not runtime-gated" rule for debug-only commands in
production builds is the important part of this table: a runtime flag
that *disables* a debug backdoor is still a backdoor that could in
principle be re-enabled (bug, exploit, or operator error); a code path
that doesn't exist in the production binary at all cannot be re-enabled
by anything.

**Hardware-level complement (outside BLE, but "debug vs. production
behavior" as asked):** production units should have **JTAG disabled via
eFuse** before shipping, a standard ESP32 production-hardening step. This
prevents physical extraction of NVS provisioning data or bonding keys via
a debug port even by someone with the device in hand — the BLE-level
protections in this section assume the attacker doesn't also have
physical debug access; the eFuse step is what actually closes that gap.
Debug-build units used for bench/QA work are, by definition, never
eFuse-locked.

### 3.7 MITM protection: explicitly justified absence, with mitigation

**Stated plainly, not glossed over:** Just Works pairing, even under
Secure Connections, provides **no protection against an active
man-in-the-middle during the pairing handshake itself**. An attacker
capable of intercepting and relaying/modifying traffic during exactly
that initial exchange could position themselves between the two
legitimate parties. This is a standard, accepted limitation of headless
IoT sensors with no I/O capability — essentially every BLE wearable
without a screen/button/NFC accepts the same tradeoff, because the only
alternatives (adding a display, a button, an NFC tag, or a pre-shared
OOB secret at manufacturing) are hardware BOM changes outside this
document's scope.

**Why this is an acceptable production posture, not just an excuse:**

1. **The exposure window is small and rare.** Pairing happens once per
   bonding relationship (§3.4's single-bond policy), not on every
   reconnect — a fielded unit spends the overwhelming majority of its
   operational life reconnecting to an *already-bonded* peer using the
   established LTK, which SC's passive-eavesdropping immunity already
   protects (§3.3). The MITM-vulnerable window is specifically: factory
   Station 4 (controlled environment) and first field pairing (a team's
   initial device setup, typically also a controlled, supervised moment,
   not an adversarial public one).
2. **Mitigation via §3.4's policy, not cryptography:** the reject-
   while-bonded rule means an attacker who *did* MITM the very first
   pairing would need to do so at that single moment — after that, the
   device refuses all further pairing attempts (from the real owner or
   an attacker alike) until an authenticated unbond. This substantially
   narrows the practical attack surface even without solving the
   underlying cryptographic limitation.

**This is recorded as an accepted risk**, not a resolved one — consistent
with `PRODUCTION_ARCHITECTURE.md` §2.3/§10.6, which raised the same open
question. This document resolves *how* the system behaves given that
risk (§3.3–§3.6); it does not eliminate the risk itself, because doing so
would require hardware this BOM doesn't have.

---

## 4. NVS memory layout

### 4.1 Two partitions, two purposes — never mixed

| Partition | Purpose | Written when | Written by |
|---|---|---|---|
| `nvs` (standard, ESP-IDF default use) | BLE bonding keys (NimBLE's own store), any other dynamic runtime state | Continuously, during normal operation | Firmware itself, at runtime |
| `vkz_prov` (new, dedicated) | Factory-provisioned identity/manufacturing data | Once, at Station 3 (§1.4); re-provisioning only while unlocked (§1.5) or via the field/RMA path (§6) | The factory fixture only — **never over BLE, in any build** |

Keeping these separate matters: bonding data is legitimately mutable
(cleared/re-paired per §3.4's transfer path) while provisioning data must
not be casually mutable. Co-mingling them in one namespace would risk a
bond-clear operation accidentally touching provisioning data, or vice
versa, if not extremely carefully scoped.

### 4.2 `vkz_prov` key schema

NVS keys are limited to 15 characters (ESP-IDF constraint) — all keys
below respect that.

| Key | Type | Size | Description |
|---|---|---|---|
| `magic` | u32 | 4 B | Fixed constant confirming "this partition has been provisioned at all" (proposed: `0x564B5A50`, ASCII `"VKZP"`) |
| `schema_ver` | u8 | 1 B | NVS layout schema version, for future migrations |
| `gdid` | string | ≤16 B | Global Device ID, e.g. `"SP-00A1F23C"` (§1) |
| `role` | u8 (enum) | 1 B | `0=SMART_POD`, `1=EMG_BAND` — cross-checked against compile-time role at boot (§2.3) |
| `laterality` | u8 (enum) | 1 B | `0=LEFT`, `1=RIGHT` (§2) |
| `mount_loc` | u8 (enum) | 1 B | Factory default mount location, matches VDPP's `mount_location` enum values |
| `hw_rev` | u16 | 2 B | Hardware/PCB revision code, same representation as VDPP `DEVICE_INFO.hardware_revision` (e.g. `0x0100`) |
| `mfg_date` | u32 | 4 B | Manufacturing date, Unix timestamp (UTC) — chosen over a string for compactness and unambiguous ordering |
| `mfg_line` | u8 | 1 B | Production line/station identifier, for defect-lot tracing |
| `cal_ver` | u8 | 1 B | Calibration data format version (independent of `schema_ver` — calibration methodology can evolve on its own timeline) |
| `cal_blob` | blob | 64 B (reserved) | Calibration constants — **structure reserved, values/methodology not finalized** (§4.5) |
| `locked` | u8 (bool) | 1 B | `0` until Station 4 passes; firmware refuses normal operation while `0` (§2.2 step 4) |
| `checksum` | u32 | 4 B | CRC32 over every other key's contents, detected independently of NVS's own internal integrity mechanisms (defense in depth against partial/corrupted writes) |

Total payload ≈ 85 bytes of actual data (excluding the reserved
calibration blob's own internal structure, counted above), well within a
small dedicated partition (§5).

### 4.3 Why a checksum in addition to NVS's own integrity checks

NVS already has internal wear-leveling and corruption detection, but a
partition-level checksum computed and verified by the application adds a
second, independent layer: it catches a class of failure NVS's own
mechanisms aren't designed to catch (e.g. a provisioning write that
completed at the NVS layer but was logically incomplete — some keys
written, others not, due to a fixture fault mid-sequence) before that
half-written record is ever trusted as valid input to §2.2's boot
sequence.

### 4.4 Why `role` is stored redundantly with the compile-time Kconfig value

This is intentional duplication, not an oversight — see §2.3. The value
stored here exists specifically to be *compared against*, not to be the
sole source of truth for firmware behavior (that remains `Kconfig`,
consistent with §2.1's boundary rule).

### 4.5 Calibration blob — structure proposed, methodology explicitly open

64 bytes reserved, structured (proposed, not finalized) as:

```
struct {
    float32 imu_rotation_matrix[9];   // 36 B — per-mount IMU orientation
    float32 fsr_zero_offset[3];       // 12 B — per-zone FSR zero calibration
    uint8   reserved[16];             // 16 B — headroom for future fields
}
```

This gives concrete structure to design around, but the **actual
calibration values and the procedure that produces them remain an open
item carried forward from the prior architecture-review phase** ("a real
per-mount calibration profile requires calibration-rig data against real
hardware, which does not exist yet"). Reserving the space now (rather
than adding it to the schema later) avoids a schema-version migration
once real calibration data exists; it does not pretend the methodology
question is answered.

### 4.6 The `locked` flag as the safety boundary

Restated because it's load-bearing across §1.5, §2.4, and §6: `locked=0`
means "provisioned but not yet verified" and firmware must treat that as
untrusted (§2.2 step 4 — same handling as `UNPROVISIONED`, not a lesser
category). `locked=1` is set only by Station 4 after a full functional
pass, and from that point forward the factory fixture's normal
re-provisioning path (§1.5) is no longer available — only the more
restrictive field/RMA path in §6.

---

## 5. Flash partition table (OTA reserved from day one)

### 5.1 Design decision: dual-OTA (`ota_0`/`ota_1`) with rollback, no separate `factory` partition

Two layouts are common in ESP-IDF projects: `factory` + `ota_0` + `ota_1`
(a permanent golden/rescue image plus two updatable slots), or just
`ota_0` + `ota_1` (dual-bank only, relying on ESP-IDF's built-in
**app rollback**: a newly-OTA'd image must self-validate after boot within
a timeout, or the bootloader automatically reverts to the previous slot
on the next reset).

**This design uses `ota_0`/`ota_1` only, no `factory` partition** —
worked out from an actual flash budget, not chosen arbitrarily. On a 4 MB
flash part (the conservative baseline assumed here — see §5.3 for why
this is itself flagged as an open BOM question), three equal app
partitions would need roughly 1.3 MB each after fixed-overhead partitions
are accounted for; two app partitions comfortably fit at nearly 1.9 MB
each with margin to spare (§5.2's worked table). Given ESP-IDF's rollback
mechanism already provides the same practical safety net a `factory`
partition would (a bad OTA image reverts automatically), paying a third
app partition's worth of flash for a second layer of the same protection
isn't the strongest use of a constrained 4 MB budget. This is the more
space-efficient, still-safe choice — and is itself the currently
recommended modern ESP-IDF pattern for flash-constrained OTA devices, not
a corner cut for expedience.

### 5.2 Worked partition table (4 MB flash baseline)

```
# Name,      Type, SubType,  Offset,     Size,       Notes
nvs,         data, nvs,      0x9000,     0x6000,     Bonding + misc runtime NVS (24 KB)
otadata,     data, ota,      0xf000,     0x2000,     OTA slot selector (fixed 8 KB, ESP-IDF requirement)
phy_init,    data, phy,      0x11000,    0x1000,     RF calibration data (4 KB, ESP-IDF standard)
vkz_prov,    data, nvs,      0x12000,    0x3000,     Factory provisioning data, §4 (12 KB)
ota_0,       app,  ota_0,    0x20000,    0x1E0000,   OTA slot A (~1.875 MB)
ota_1,       app,  ota_1,    0x200000,   0x1E0000,   OTA slot B (~1.875 MB)
```

Verification:
- `ota_0` ends at `0x20000 + 0x1E0000 = 0x200000`, exactly where `ota_1`
  begins — no gap, no overlap.
- `ota_1` ends at `0x200000 + 0x1E0000 = 0x3E0000`, leaving `0x400000 -
  0x3E0000 = 0x20000` (128 KB) of spare margin within a 4 MB part.
- Both app partitions are aligned to `0x10000` (64 KB) — a hard ESP-IDF
  requirement for `type=app` partitions. `0x20000` and `0x200000` both
  satisfy this.
- All data partitions are aligned to `0x1000` (4 KB) sector boundaries —
  `0x9000`, `0xf000`, `0x11000`, `0x12000` all satisfy this.
- `otadata` is exactly `0x2000` (8 KB / 2 sectors) — a fixed ESP-IDF
  requirement, not a size choice.
- Each app slot (~1.875 MB) is generously sized relative to a typical
  NimBLE + FreeRTOS + application image (commonly 0.8–1.3 MB depending on
  enabled features) — headroom for IMU/FSR/EMG driver code and future
  feature growth without a partition-table change later, which (like the
  OTA-readiness decision itself) is far better decided generously now
  than resized after units have shipped.

### 5.3 Open dependency: flash chip size

This table assumes a 4 MB flash part — the common default on ESP32-C3
dev boards, but **actual production flash size is a hardware BOM
decision this document cannot make unilaterally.** It's added here as a
new entry to `PRODUCTION_ARCHITECTURE.md` §10's open-decisions list: if
production hardware ships with a larger part (8 MB / 16 MB are common
alternatives), every offset/size above scales up proportionally with more
comfortable margins — the *structure* (nvs, otadata, phy_init, vkz_prov,
dual-OTA) stays identical regardless of chip size; only the numbers
change. This table should be treated as a template to re-run through the
same arithmetic once flash size is confirmed, not as fixed on 4 MB
permanently.

### 5.4 What this requires in `sdkconfig` (described, not applied — §7)

- `CONFIG_PARTITION_TABLE_CUSTOM=y`
- `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"` (the table
  above, saved as an actual file at the project root)
- App rollback: `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` (or the
  equivalent current-IDF-version symbol), plus the application calling
  `esp_ota_mark_app_valid_cancel_rollback()` after self-validating on
  first boot of a new image — this is application logic, not just a
  config flag, and belongs wherever this repo eventually adds OTA client
  code (not scoped to this phase).

### 5.5 Initial factory image placement

The very first firmware image, written at Station 2 (§1.4), is flashed
directly into the `ota_0` slot address, with `otadata` initialized to mark
`ota_0` active — the standard ESP-IDF behavior for an `idf.py flash` (or
equivalent factory tool) targeting a pure dual-OTA partition table with
no `factory` partition. No special-casing needed at the factory step
beyond using this partition table from the very first unit built.

---

## 6. Field / RMA re-provisioning (not BLE-exposed, ever)

Stated once, plainly, because it's referenced from §1.5, §2.4, and §3.4:
**no build variant, debug or production, exposes a BLE-reachable path to
rewrite `vkz_prov`.** A unit that needs re-provisioning after leaving the
factory (RMA repair, a mislabeled unit discovered late) requires physical
UART/JTAG access at a repair facility — the same fixture-level access
Station 3 uses, gated by whatever physical/credential controls that
facility has for its factory fixtures. This is a deliberate, simple
boundary rather than a more elaborate authenticated-remote-provisioning
protocol: it avoids designing and maintaining a whole secondary
credential/signature system for what should be a rare event, at the cost
of requiring physical possession for it. If field re-provisioning volume
ever becomes high enough that this is impractical, that would be a
reason to revisit this specific boundary — not assumed to be needed
preemptively here.

---

## 7. Migration plan for this repo's existing skeleton

Everything above is a specification. This section lists exactly what
would change in the actual project (still not applied — this phase
remains documentation-only per the brief) when it's implemented:

| File | Change |
|---|---|
| `main/Kconfig.projbuild` | Remove the `VIKZAR_LATERALITY` and `VIKZAR_DEFAULT_MOUNT_LOCATION` choices entirely (§2.1). Keep `VIKZAR_DEVICE_ROLE`. Add a new `VIKZAR_BUILD_TYPE` choice (Debug / Production, §3.6). |
| `components/vikzar_config/include/vikzar_config.h` + `.c` | `vikzar_config_laterality()` and `vikzar_config_default_mount_location()` stop reading `CONFIG_VIKZAR_LATERALITY_*`/`CONFIG_VIKZAR_MOUNT_LOCATION_*` and instead delegate to the new `vikzar_provisioning` component (§2.2). `vikzar_config_vdpp_device_identifier()` and `vikzar_config_ble_device_name_prefix()`'s logic is unchanged in shape, just fed from a different data source. |
| **New component:** `components/vikzar_provisioning/` | Implements §2.2's boot-time read/validate sequence, the `vkz_prov` NVS partition access, and accessors for `gdid`/`hardware_revision`/`manufacturing_date`/calibration blob that don't exist anywhere in the current skeleton. |
| `components/vikzar_state_machine` | Add the `UNPROVISIONED` condition (§2.4) — either a new formal state or a pre-`BOOT_COMPLETE` gate, to be decided at implementation time; not a wire-format or protocol change, purely internal to this component. |
| `components/vikzar_ble/src/vikzar_ble_gap.c` | The `UNPROVISIONED` advertised-name path (§2.4) and NimBLE security-manager config: `sm_io_cap`, `sm_sc`, `sm_bonding`, `CONFIG_BT_NIMBLE_MAX_BONDS` (§3.2–§3.4). |
| `components/vikzar_ble/src/vikzar_ble_gatt_svc.c` | Add `_ENC` flags to every characteristic definition (§3.5) — currently none of them require encryption. |
| `sdkconfig.defaults` | `CONFIG_PARTITION_TABLE_CUSTOM`, NimBLE security symbols, `MAX_BONDS=1`, app-rollback config (§5.4). |
| **New file:** `partitions.csv` (project root) | The table in §5.2, once flash chip size is confirmed (§5.3). |
| `README.md` | Update to reference this document and its prerequisites, same pattern already used for the two existing architecture docs. |

---

## 8. Final readiness assessment

Answering the closing question directly, not just summarizing the above.

**Is the firmware fully ready for IMU, FSR, and EMG driver
implementation? Not yet — three specific things belong in the actual
project files first, and one is optional/parallelizable.**

| Prerequisite | Blocks driver work? | Why |
|---|---|---|
| §7's NVS-provisioning migration (laterality/role source, `vikzar_provisioning` component) | **No direct dependency**, but should land first anyway | A sensor driver (an SPI/ADC read function) doesn't care where laterality comes from. But `task_packet_encoder.c` currently reads `vikzar_config_vdpp_device_identifier()`/`vikzar_config_default_mount_location()` directly — if drivers are wired in before this migration, that wiring gets touched twice instead of once. Low cost either order, but "once" is cheaper than "twice." |
| §5's partition table + OTA reservation | **No dependency at all** | Purely a build/flash configuration concern, orthogonal to what a driver function does. Can be applied at any point, including after driver work starts, with zero rework risk to driver code itself — but per `PRODUCTION_ARCHITECTURE.md` §10/§11, this is the one genuinely irreversible-after-manufacturing decision on the entire list, so there's no reason to defer it regardless of driver-work sequencing. |
| §3's BLE security config | **No dependency on driver *code***, but touches the same `vikzar_ble` component drivers will eventually stream data through | Applying `_ENC` flags and the bonding policy is confined to `vikzar_ble_gap.c`/`vikzar_ble_gatt_svc.c` — driver code in `vikzar_tasks` calls `vikzar_ble_notify_stream()` etc. either way, unaware of the security config underneath it. Safe to sequence either before or after driver work. |
| **`SAMPLING_ARCHITECTURE.md`'s VDPP v1.1 (split/batched packets)** | **Yes — this is the one that actually matters for sequencing** | Unlike the three above, this one directly reshapes `task_sensor_sample.c` (single shared tick → per-domain cadences) and `task_packet_encoder.c` (one combined payload → two independent payload builders) — exactly the files sensor drivers plug into. Writing drivers against today's single-rate/combined-payload structure, then adopting v1.1 afterward, means restructuring the task/encoder plumbing a driver was already wired into — not the driver's own register-level read logic, but the surrounding structure it's called from. |

**Bottom line:** this manufacturing-configuration phase's three
deliverables (GDID/provisioning, NVS laterality, BLE security) are
architecturally settled and **do not block starting sensor driver
implementation** — they can be applied to the actual project before,
during, or after driver work with no meaningful rework cost either way,
with the partition table specifically recommended to land as early as
possible simply because it's the irreversible one, not because it blocks
anything.

**The one real gate is still the sampling-rate/VDPP v1.1 decision from
the previous phase.** If driver implementation begins against the
*current* locked v1.0 (single 100 Hz rate, combined Smart Pod payload),
that is a fully valid, unblocked starting point — but it should be a
deliberate choice to defer the sampling-rate change, not an accident of
sequencing. Recommend one explicit decision before writing the first
driver line: **either (a) lock in v1.0-as-is for the first driver pass
and treat the sampling-rate change as a deliberate future v1.1 migration,
or (b) adopt v1.1 first and write drivers directly against the
split/batched structure once.** Both are legitimate; only the *silent
default* of drifting into (a) without deciding it on purpose is the
outcome worth avoiding.
