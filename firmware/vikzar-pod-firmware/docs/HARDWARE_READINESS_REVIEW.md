# Hardware Readiness Review

**Status:** Final pre-Phase-1 review. This is a **review and checklist**,
not a fifth architecture document — it creates no new design, revisits no
frozen decision from `PRODUCTION_ARCHITECTURE.md`,
`SAMPLING_ARCHITECTURE.md`, `MANUFACTURING_CONFIGURATION.md`, or
`FINAL_IMPLEMENTATION_ROADMAP.md`, and defers to all four wherever they
already answer a question. Its only job is to enumerate what's left.

**Scope:** New documentation inside
`vikzar-ai/firmware/vikzar-pod-firmware/` only. Nothing in `vikzar-ai` or
`vikzar-app` was modified. No firmware code was written.

**Method:** every one of this repo's own `docs/*.md` files, the
`TODO(hardware)` markers already present in this repo's own skeleton code
(`grep`-verified, not recalled from memory — see below), and the
read-only, locked `12_ESP32_FIRMWARE_ARCHITECTURE.md` pinout in
`vikzar-ai` were reviewed together to produce this list.

---

## 1. Must decide before writing code

Each item below would produce either a compile-time blocker, a
silently-wrong runtime value, or a decision baked into driver structure
that's expensive to unwind later. Each is tagged with the phase (from
`FINAL_IMPLEMENTATION_ROADMAP.md` §4) it actually blocks — not every item
blocks every phase.

### 1.1 IMU sensor IC selection — blocks Phase 1 entirely

Still open (`PRODUCTION_ARCHITECTURE.md` §10.4): the production docs
describe the IMU only generically ("6-axis IMU, Accel/Gyro @ 100 Hz");
the two originally-shortlisted parts (LSM6DSV32X, BMI270) were never
resolved to one. This is the single hardest blocker on the entire
roadmap — register map, WHOAMI value, SPI mode/clock, and FIFO
configuration are all part-specific, so Phase 1 cannot start writing real
driver code without it.

**Recommendation: BMI270.** Technical justification, not a preference:

- VDPP_v1.0.md's already-**locked** `SENSOR_DATA` payload spec states
  exact scale factors: accel ±16g at 1 LSB = 0.000488 g, gyro ±2000°/s at
  1 LSB = 0.061°/s. Both of these are BMI270's own native full-scale
  register settings at 16-bit output — the match isn't approximate, it's
  exact to the LSB. Choosing BMI270 requires **zero change** to a
  document this phase was explicitly told not to touch.
- LSM6DSV32X's headline feature is an *extended* accelerometer range up
  to ±32g plus an onboard fusion/ML core. None of that is usable without
  either under-driving the part at ±16g (paying for capability the
  frozen protocol can't carry) or changing the locked accel range/LSB —
  a protocol change explicitly out of scope right now.
- BMI270 is low-power, SPI-capable (matching the already-locked SPI
  pinout, §1.4 below), and was already one of the two shortlisted parts —
  this isn't a third, unvetted option being introduced.

This is a recommendation for whoever owns the BOM to confirm, not a
unilateral hardware change — sourcing/pricing/lead-time are outside what
this review can see.

### 1.2 ADC attenuation configuration — blocks Phases 2, 3, and 4 from producing correct values

Not present anywhere in this repo (`grep`-confirmed: no
`adc_atten`/`ADC_ATTEN`/`attenuation` reference exists in any `.c`/`.h`
file) and not specified in the locked `12_ESP32_FIRMWARE_ARCHITECTURE.md`
beyond "12-bit ADC" resolution. Without an explicit attenuation setting,
ESP-IDF's ADC driver will run with *some* default, but FSR (Phase 2), EMG
(Phase 3), and battery-divider (Phase 4) readings will all be scaled
against the wrong voltage range — the code compiles and runs, the values
are wrong, which is a worse failure mode than a build error because
nothing flags it.

**Recommendation: 11 dB attenuation, full ~0–3.3 V measurable range.**
Justification: every ADC1 signal in this design (FSR zones, EMG channels,
battery-divider output) is already documented as operating across the
ESP32's 0–3.3 V logic range, and this is the exact attenuation setting
the original prototype firmware already used and validated
(`analogSetAttenuation(ADC_11db)`) for the same class of 0–3.3 V-referenced
signals on the same MCU family. (ESP-IDF has renamed this constant across
versions — confirm the exact v5.x symbol at implementation time; the
11 dB / full-range *engineering* choice is what matters, not the literal
macro name.)

### 1.3 Battery voltage divider resistor values — blocks Phase 4

Named explicitly in the brief, and correctly — nothing in any reviewed
document specifies R1/R2. `MANUFACTURING_CONFIGURATION.md`'s NVS schema
reserves space to *store* a calibration result; it does not supply the
divider ratio that produces one.

**No firm recommendation is possible from documentation alone** — this
genuinely needs bench measurement against a real battery and real ADC
noise floor, exactly as `PRODUCTION_ARCHITECTURE.md` §9.3 already flagged
("empirical validation... not measured"). What can be offered is a
worked starting point, explicitly not a final value: a Li-Po's charged
voltage (~4.2 V) needs to be divided down to comfortably clear the
ADC's ~3.3 V ceiling with margin — a 1:1 divider (e.g. R1 = R2 = 10 kΩ)
yields 2.1 V at 4.2 V battery, leaving headroom. This is a starting point
for Phase 4's bench work, not a decided constant.

### 1.4 Charge-management IC identity and its status-pin polarity — blocks Phase 4's charging flag

The locked pinout labels GPIO10 "Charging Detect (Input Pullup)" but
names no IC. The original prototype hardware summary mentioned
TP4056+DW01A+ME6211; nothing in the current, frozen production docs
confirms whether that carried forward. Without knowing the actual part,
whether "charging" reads as GPIO-high or GPIO-low can't be determined —
most charge-management ICs of this class pull the status pin low while
charging and high-impedance otherwise, but that's chip-specific, not
something to assume.

**No recommendation offered** — this needs confirmation from whoever
owns the current BOM, not an engineering judgment call from this review.

### 1.5 SPI bus timing (mode, clock speed) — blocks Phase 1, but is a direct consequence of §1.1, not a separate open question

SCK/MOSI/MISO/CS/INT1 pin assignments are already fixed
(`12_ESP32_FIRMWARE_ARCHITECTURE.md` §4, unchanged, not revisited here).
SPI mode (0–3) and maximum clock speed are read directly from whichever
IMU's datasheet is chosen in §1.1 — once that decision lands, this one is
answered by the datasheet, not by a separate design choice.

---

## 2. Can be decided later without causing firmware rewrites

Each item confirmed non-blocking for Phase 1 through Phase 5 (driver +
encoder work) specifically — not because the item doesn't matter, but
because nothing in those phases' code depends on its resolution.

| Item | Why it's safely deferrable | When it actually needs resolving |
|---|---|---|
| Laterality/`mount_location`: `Kconfig` → NVS migration | Already assessed non-blocking for Phases 1–4 in `FINAL_IMPLEMENTATION_ROADMAP.md` §4.1 — reaffirmed, not re-litigated here | Before first fleet manufacturing (`MANUFACTURING_CONFIGURATION.md` §10.1) |
| OTA-capable partition table / flash chip size | Driver bring-up on a dev board uses that board's actual (known) flash size; the *production* partition table doesn't gate writing driver code | Before first fleet manufacturing (irreversible after, per `PRODUCTION_ARCHITECTURE.md` §7.3) |
| Dedicated high-g impact sensor (e.g. ADXL372) | An additive BOM decision, orthogonal to how the *main* IMU driver (§1.1) is written. If added later, it's a new driver phase, not a rewrite of Phase 1 | Whenever the BOM decision is made — no firmware deadline forces it |
| Smart Pod vs. EMG Band: one shared PCB or two separate PCBs reusing the same GPIO/ADC1-channel numbering | Firmware doesn't need this answered — role (`Kconfig`) already dispatches to the correct channel *semantics* (FSR zones vs. EMG channels) at the same GPIO/ADC addresses regardless of which manufacturing answer is true. Worth a confirmation note to whoever owns PCB layout, not a firmware blocker | Manufacturing/BOM planning, not firmware |
| Deep-sleep wake source (RTC timer vs. GPIO) | Already scoped as a `TODO(hardware)` in `task_command_processor.c` and `task_telemetry_power.c` (both `grep`-confirmed present) — affects only `ENTER_DEEP_SLEEP` command completion, not Phases 1–3's driver code at all | Before Phase 6 (BLE streaming) needs the full command path complete, or later |
| Calibration methodology/values (per-mount IMU orientation, FSR zero-offset) | Raw register reads (Phases 1–3) don't need calibration decided — calibration is applied downstream, and is already an acknowledged open item from the original architecture review | Whenever a calibration-application step is scoped — not yet on the 10-phase roadmap at all |
| BLE security config application (encryption flags, bonding policy), GDID Factory Allocation Service, RMA re-provisioning process | All already decided *in principle* (`MANUFACTURING_CONFIGURATION.md` §1–§3) — only application to code remains, and `FINAL_IMPLEMENTATION_ROADMAP.md` §4.1 already places that naturally alongside Phase 6, not before Phase 1 | Phase 6, or later |
| Multi-node orchestration, two-pods-per-player device-ID constant fix | Laptop/backend concerns (`vikzar-ai`), not firmware, at any phase | Out of this repo's scope entirely |
| VDPP header `status_flags` bits for LOW_BATTERY/CHARGING/SENSOR_FAULT/TIME_SYNCHRONIZED (`task_packet_encoder.c`'s existing TODO) | Not an open *decision* — it's implementation work gated on Phase 4 (battery) and time-sync tracking existing first, not a hardware question | Naturally resolves itself once Phase 4 lands |

---

## 3. Explicitly confirmed complete — not gaps

Checked against the brief's own example list, stated plainly rather than
silently skipped:

- **GPIO assignments**: fully specified for IMU (SPI: GPIO4/5/6/7/8),
  FSR/EMG/battery (ADC1: GPIO0/1/2/3), and charge-detect (GPIO10) in the
  locked, unmodified `12_ESP32_FIRMWARE_ARCHITECTURE.md` §4. No new
  decision needed or made here.
- **ADC channel mapping**: GPIO0–3 map to ADC1_CH0–3 by ESP32-C3 silicon,
  not by choice — not an open question. (The *semantic* dual-use question
  — same channel numbers meaning FSR zones on one product and EMG
  channels on another — is listed in §2 as a manufacturing confirmation,
  not a firmware gap, since firmware already handles it via role
  dispatch.)
- **I2C configuration**: **not applicable.** `grep`-confirmed zero I2C
  references anywhere in this repo or the locked pinout — this design
  uses SPI (IMU) and ADC1 (FSR/EMG/battery) exclusively. The original
  prototype's I2C-based MAX17048 fuel gauge was already superseded by the
  ADC-voltage-divider approach in the locked production docs
  (`PRODUCTION_ARCHITECTURE.md`'s prior-phase finding, unchanged here) —
  there is no I2C bus in this design to configure.
- **VDPP wire format / sampling rates**: fully closed by
  `FINAL_IMPLEMENTATION_ROADMAP.md` — not reopened by this review.

---

## 4. Final implementation checklist

**Gate before Phase 1 (IMU driver) may begin:**

- [ ] IMU part confirmed (§1.1) — recommendation: BMI270, pending BOM
      owner sign-off.
- [ ] SPI mode and clock speed confirmed from the chosen part's datasheet
      (§1.5 — automatic once the above is decided).

**Gate before Phase 2 (FSR driver) may begin:**

- [ ] ADC attenuation setting confirmed (§1.2) — recommendation: 11 dB /
      full 0–3.3 V range.

**Gate before Phase 3 (EMG driver) may begin:**

- [ ] ADC attenuation setting confirmed (shared with Phase 2, §1.2 —
      resolved once, applies to both).
- [ ] *(Informational only, not blocking)* confirmation requested from
      PCB/manufacturing owner: one shared Smart Pod/EMG Band board or two
      (§2's PCB item) — firmware proceeds identically either way.

**Gate before Phase 4 (battery monitor) may begin:**

- [ ] Battery voltage divider resistor values confirmed via bench
      measurement (§1.3) — starting point offered, not decided.
- [ ] Charge-management IC identity and status-pin polarity confirmed
      (§1.4) — no recommendation possible without BOM input.

**Not required before any of Phases 1–5, tracked for later gates
(`FINAL_IMPLEMENTATION_ROADMAP.md` §4.1's own phase placements govern
these — restated here only as a completeness check, not a new schedule):**

- [ ] NVS-based laterality/mount_location migration
      (`MANUFACTURING_CONFIGURATION.md` §7) — before manufacturing.
- [ ] Partition table + flash chip size finalized
      (`MANUFACTURING_CONFIGURATION.md` §5) — before manufacturing.
- [ ] BLE security config applied to `vikzar_ble`
      (`MANUFACTURING_CONFIGURATION.md` §3) — natural fit alongside
      Phase 6.
- [ ] Deep-sleep wake source decided — before Phase 6 needs the full
      command path, or later.
- [ ] Dedicated high-g impact sensor: keep exploring or drop — no
      deadline forces this.

**Everything not listed above** (GPIO assignments, ADC channel mapping,
I2C, VDPP wire format, sampling rates, BLE GATT structure, device
identity scheme, multi-device sync design) is confirmed complete or
explicitly not applicable, per §3, and requires no further decision
before Phase 1 begins.
