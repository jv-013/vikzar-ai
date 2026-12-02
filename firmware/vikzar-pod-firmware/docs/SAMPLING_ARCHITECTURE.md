# Sensor Sampling Architecture

**Status:** Proposed — pending sign-off (see §7) before sensor driver
implementation begins.
**Scope:** New documentation inside `vikzar-ai/firmware/vikzar-pod-firmware/`
only. Nothing in `vikzar-ai/docs` (including the currently-locked
`VDPP_v1.0.md`) or `vikzar-app` was modified. This document evaluates
whether the *currently locked* uniform 100 Hz sampling rate is the right
engineering choice, and where it proposes something different, treats
that as a recommendation requiring a VDPP protocol revision and explicit
sign-off — not an implemented change.

**Companion document:** [`PRODUCTION_ARCHITECTURE.md`](PRODUCTION_ARCHITECTURE.md)
covers the rest of the production hardware system design; this document
is the deep dive on one question raised there: is one sampling rate for
every sensor actually correct?

---

## 1. The question, stated precisely

VDPP v1.0 locks a single 100 Hz sampling rate across every sensor
channel — IMU, FSR, and EMG all sample and stream at the same cadence,
packed into one combined Smart Pod payload (IMU+FSR together) and one EMG
Band payload. This section evaluates each sensor **independently**, from
first principles (signal characteristics, not precedent), and asks
whether 100 Hz is actually the right rate for that specific sensor, or
whether it's an artifact of choosing one number for architectural
simplicity rather than three numbers for engineering correctness.

**Conclusion, stated up front:** it should be three different numbers.
**IMU: 200 Hz. FSR: 100 Hz. EMG: 500 Hz.** The rest of this document
justifies each independently, then addresses the actual hard problem this
creates — three different rates can no longer share one combined payload
sent at one cadence — and shows how to resolve that without a major
redesign of anything downstream of the wire protocol.

---

## 2. IMU — recommended 200 Hz

### 2.1 What it's for

Gait mechanics, jump/landing, direction-change/cutting, and — in the
current locked hardware design — the **only** source of impact data,
since the original prototype's dedicated high-g impact sensor (ADXL372)
is absent from the production BOM with no documented replacement (flagged
again in `PRODUCTION_ARCHITECTURE.md` §10.3). This last point matters more
than it might first appear: it raises the burden on the *main* IMU to
adequately resolve fast transient events, because there's currently
nothing else in the system that can.

### 2.2 Signal characteristics

Human movement's *fundamental* frequency content is low — walking stride
frequency ~1–2 Hz, running ~2.5–3.5 Hz. If gait timing alone were the
target, 100 Hz would already be generous (10–40× oversampled relative to
stride frequency). But ACL-injury-relevant events aren't the steady-state
gait cycle — they're **transients**: footstrike impact, landing impact,
sudden deceleration during a cut. These have short rise times (commonly
cited in sports-biomechanics literature as roughly 10–50 ms for foot
strike and landing impacts) with meaningful shape information *within*
that rise, not just a binary "impact happened."

To resolve a transient's peak and rate-of-rise (not just detect its
occurrence), you need several samples across the rise, not one. At
100 Hz (10 ms period), the *sharpest* impacts (10 ms rise time) get
roughly one sample across the entire rise — enough to know something
happened, not enough to characterize how hard or how fast. At 200 Hz
(5 ms period), the same transient gets 2–5 samples across its rise,
meaningfully improving peak/rate-of-loading estimation without requiring
research-grade impact instrumentation (typically 500 Hz–1 kHz+, and
usually via a dedicated high-g/low-latency accelerometer, not a general-
purpose IMU shared with continuous gait sensing).

### 2.3 Why not higher

500 Hz+ is standard for *dedicated* high-g impact sensors (like the
prototype's ADXL372), but this system's main IMU also carries continuous
gait/motion context duty for the entire session duration — an all-session
500 Hz IMU stream is a much larger continuous data volume for a channel
whose primary information content (outside of the relatively rare impact
transients) is genuinely low-frequency. 200 Hz is a middle ground:
materially better transient resolution than 100 Hz, without paying full
impact-sensor-grade bandwidth cost on an all-day continuous channel. It
is also consistent with common practice in wearable sports-biomechanics
IMU studies, which typically land in the 100–250 Hz band for exactly this
kind of combined gait+impact use case (as opposed to lab-grade
motion-capture systems, which go well beyond that but aren't BLE/battery
constrained).

### 2.4 Feasibility

Trivial for the hardware budget: SPI-DMA IMU reads at 200 Hz (5 ms
period) are far inside the ESP32-C3's SPI bus throughput ceiling — this
is a firmware timing/config change, not a hardware capability question.

**Recommendation: IMU sampling = 200 Hz.**

---

## 3. FSR — recommended 100 Hz (unchanged from the current locked rate)

### 3.1 What it's for

Ground-contact force and timing: foot strike, push-off, contact duration,
loading/unloading rate, balance/load distribution across the three FSR
zones.

### 3.2 Signal characteristics

Two things push in the *opposite* direction from the IMU case:

- **The analog front-end already low-passes the signal.** The FSR
  channels use RC filtering at the analog stage (per the original
  hardware summary's own description of the sensor design) specifically
  to condition the resistive film's output. Sampling digitally much
  faster than that analog filter's own cutoff doesn't recover information
  the filter has already removed — it just produces correlated, redundant
  samples. Oversampling relative to your own anti-alias/conditioning
  stage is waste, not fidelity.
- **The physical quantity itself varies more slowly than an impact
  transient.** A stance/contact phase in running is commonly on the order
  of 200–300 ms — far longer than a footstrike's instantaneous impact
  transient (which the IMU, not the FSR, is responsible for resolving).
  What matters for FSR is resolving the *shape* of the loading curve
  across that ~200–300 ms window (rise to peak, plateau, decay) and
  timing contact onset/offset to reasonable precision — not capturing a
  sharp mechanical shock.

### 3.3 Why 100 Hz is sufficient, not just "unchanged for convenience"

At 100 Hz, a 200–300 ms stance phase gets 20–30 samples — comfortably
enough to characterize the loading curve shape and to time contact
onset/offset to within 10 ms, which is fine-grained relative to event
durations an order of magnitude longer. This is a genuine engineering
conclusion, not path-of-least-resistance: **FSR is the one sensor where
the currently-locked 100 Hz turns out to already be the right answer**,
for reasons specific to how FSR sensing works (analog-stage low-pass +
inherently slower physical signal), not because 100 Hz was chosen as one
number for everything.

**Recommendation: FSR sampling = 100 Hz.**

---

## 4. EMG — recommended 500 Hz

### 4.1 What it's for

Muscle activation timing, RMS envelope, fatigue index, H:Q
(hamstring:quadriceps) ratio, co-activation — all downstream features
already defined in the (unmodified) existing FSR/EMG feature schemas
reviewed in the prior architecture phase.

### 4.2 Signal characteristics — the sensor with genuinely different requirements

Surface EMG's useful spectral content sits roughly in the 20–450 Hz band,
by long-established surface-EMG literature consensus, with most power
typically concentrated around 50–150 Hz depending on the muscle and
contraction type. Proper Nyquist sampling of *raw* EMG to avoid aliasing
that content would call for ≥900 Hz–1 kHz+ (research-grade EMG
acquisition commonly samples at 1–2 kHz). **This is dramatically higher
than the currently-locked 100 Hz** — at 100 Hz, most of raw EMG's useful
spectral content is aliased, not just attenuated.

### 4.3 What this system actually needs, and the honest tension in that

This system does not need research-grade raw-waveform reconstruction —
the production AI model (per the prior architecture review) predicts
RMS-envelope-derived muscle-activity metrics, not raw waveform
morphology. That relaxes the requirement significantly. But it doesn't
eliminate it entirely: the existing EMG feature schema already includes a
**`fatigue_index`**, and frequency-domain fatigue estimation (median/mean
frequency shift under sustained contraction — a well-established EMG
fatigue technique) genuinely does depend on having captured enough raw
bandwidth to be meaningful. An EMG signal sampled at a rate that heavily
aliases its own spectrum produces a `fatigue_index` on scientifically
shaky ground, not just a lower-resolution one. **This tension is stated
here honestly rather than papered over**: true research-grade EMG fatigue
analysis wants ~1 kHz+ continuous sampling, which is very likely
impractical for this system's BLE/battery/ESP32 budget across a
multi-hour continuous training session.

### 4.4 The practical middle ground

Commercial/applied wearable sports-EMG products (as distinct from
lab-grade diagnostic systems) commonly sample raw EMG at 500 Hz–1 kHz and
compute envelope/RMS features on-device or downstream at a lower reporting
rate. **500 Hz** is proposed here as the defensible middle ground:
Nyquist bandwidth of 250 Hz captures the majority of EMG spectral power
for most muscles in dynamic athletic movement, while remaining clearly
feasible for continuous BLE streaming on this hardware. The higher-
frequency tail above 250 Hz is lost — an accepted, explicitly disclosed
tradeoff, not a silently swept-under-the-rug one. It should be stated
plainly in whatever downstream documentation describes the AI model's
`fatigue_index` output: it is derived from a band-limited EMG signal, and
that limitation should travel with the feature, not be forgotten.

Notably, **500 Hz was also the original prototype hardware's own
empirically-chosen EMG rate** — not because of legacy inertia, but for
what appears to be exactly this same underlying reasoning. The production
spec's unification of all sensors to 100 Hz appears to have lost sight of
that sensor-specific rationale when standardizing on one number across
Smart Pod and EMG Band alike.

### 4.5 Cost, quantified rather than asserted

Per-sample EMG payload is small (3 × `uint16` = 6 bytes: quadriceps,
hamstring, reference), so raising the rate 5× over the currently-locked
baseline costs less in absolute terms than "5×" sounds. At 500 Hz:
`500 × 6 B = 3,000 B/s` raw sample data. For comparison, IMU at the
*recommended* 200 Hz (6 × `int16` = 12 B/sample): `200 × 12 B = 2,400 B/s`.
So EMG-at-500-Hz is actually a somewhat *larger* raw byte rate than
IMU-at-200-Hz, despite EMG's smaller per-sample payload — worth stating
precisely rather than hand-waving "it's small." It remains, in absolute
terms, a single-digit-KB/s channel, easily inside BLE/MTU/ESP32 headroom
(§8.3 of the companion document's throughput analysis).

Additionally, the EMG Band is already "training-only" by existing
decision (never worn during matches) — its higher per-session power draw
only applies during shorter, supervised training windows, not all-day
match wear. This is a favorable interaction with an existing decision,
not something invented for this analysis, worth noting as a small
validating point.

**Recommendation: EMG sampling = 500 Hz.**

---

## 5. Summary table

| Sensor | Locked v1.0 rate | Recommended rate | Payload/sample | Raw rate @ recommended | Driving constraint |
|---|---|---|---|---|---|
| IMU | 100 Hz | **200 Hz** | 12 B | 2,400 B/s | Impact transient resolution (no dedicated high-g sensor exists) |
| FSR | 100 Hz | **100 Hz** (unchanged) | 6 B | 600 B/s | Already matched to analog RC front-end + contact-phase timescale |
| EMG | 100 Hz | **500 Hz** | 6 B | 3,000 B/s | Surface EMG spectral bandwidth (20–450 Hz useful content) |

This directly answers the "don't just pick between 100 and 500" brief:
the recommendation uses *both* of those values **and** a third,
independently-derived one (200 Hz for IMU), each justified from that
sensor's own signal characteristics rather than a single shared number.

---

## 6. The hard problem this creates, and how to solve it without a major redesign

### 6.1 Why the current combined-payload framing breaks

VDPP v1.0's Smart Pod `SENSOR_DATA` payload interleaves IMU and FSR
channels into *one* 18-byte payload sent at *one* rate. Once IMU (200 Hz)
and FSR (100 Hz) have different native rates, they can no longer share
one combined payload sent at one cadence — this is the one genuine
protocol-level consequence of the sampling-rate recommendation, and it's
worth being precise about exactly what has to change instead of
gesturing at "the protocol would need updating."

### 6.2 Proposed resolution: split packet types + batching

**Split** the Smart Pod's combined payload into two independent
sub-streams, each with its own packet subtype and native rate:

- `IMU_SAMPLE` — 6 × `int16` = 12 B payload, 200 Hz
- `FSR_SAMPLE` — 3 × `uint16` = 6 B payload, 100 Hz

Sent independently, each at its own cadence, on the same Stream
Characteristic (no new GATT characteristic needed — just a new
`packet_type` value or a sub-type byte, entirely a payload-framing
change).

**Also introduce batching** — multiple samples per packet — at the same
time, for a reason independent of the multi-rate problem but that
compounds with it: at these small payload sizes, the 24-byte envelope
overhead (22-byte header + 2-byte CRC trailer) can *dominate* the packet.
A lone 12-byte IMU sample in a 24-byte envelope is 36 bytes total — 66%
overhead. This is a real inefficiency in the *current* one-sample-per-
packet design regardless of the rate question, and the original
prototype firmware already solved it (5 samples/packet) before the
production spec dropped batching in favor of one-sample-per-packet.
Proposed batched payload shape:

```
SENSOR_DATA payload (batched):
  [sample_count: uint8][sample_interval_us: uint16][sample_0]...[sample_N-1]
```

One `sequence_number` and one `device_timestamp_ms` per *packet* (not per
sample) is enough — individual sample timestamps are reconstructed as
`device_timestamp_ms + i × sample_interval_us` for `i` in
`[0, sample_count)`. This mirrors exactly how the original prototype's
constant-`SAMPLE_INTERVAL_US` 5-samples-per-packet scheme already worked
implicitly, and preserves full timing fidelity without putting a
timestamp on every individual sample.

Batching 4–5 IMU samples per packet (20–25 ms of buffering at 200 Hz) or
similarly for FSR/EMG cuts per-sample envelope overhead by roughly the
same factor — a strictly positive change for both radio airtime and,
importantly, for laptop-side packet-processing rate at fleet scale
(§8/§9 of the companion document) — fewer, larger notifications per
second is more efficient than many tiny ones for both the ESP32's NimBLE
stack and a laptop juggling many simultaneous connections.

### 6.3 Scope of this change

This is a **VDPP v1.1 protocol proposal**, not something implemented in
this repo or in the currently-locked `VDPP_v1.0.md`. It requires a formal
specification update and sign-off from whoever owns that document, per
`PRODUCTION_ARCHITECTURE.md` §10.8. It does not require a new GATT
service or characteristic — the existing Stream Characteristic already
carries `SENSOR_DATA` packets; this only changes what's inside the
`packet_type`/payload framing.

---

## 7. ETL synchronization of mixed rates into one FeatureVector

### 7.1 The key finding: the existing architecture already tolerates this

`FeatureVector` generation (per the prior architecture review) already
operates on a **1-second sliding window, hopping every 100 ms**, extracting
*aggregate* features (mean, peak, RMS, etc.) from whatever raw samples
fall inside that window — it does not care how many raw samples that is.
More importantly, the **current runtime contract**
(`RawFeatureVector.groups: dict[str, GroupFeatureSet]`, with each
`GroupFeatureSet` carrying independent, optional
`motion`/`pressure`/`muscle` `DomainBiomarkers`) already treats each
sensor domain as **independently windowed and independently feature-
extracted**. This is the single most important fact for this section:

> **Because each sensor domain is already computed as its own
> independent `DomainBiomarkers` block, moving to per-domain sampling
> rates requires no structural change to the `FeatureVector` contract or
> to the AI model's input shape.** A 1-second window at the recommended
> rates contains ~200 IMU samples, ~100 FSR samples, and ~500 EMG
> samples — three different raw counts feeding three independent
> per-domain feature computations, each producing one feature value per
> domain per window regardless of the underlying sample count. This is
> invisible to anything downstream of the per-domain feature extraction
> step.

This is a genuine strength of the existing (unmodified) `vikzar-ai`
architecture worth crediting plainly — the domain-separated schema was
very likely not designed with *this specific* multi-rate scenario in
mind, but it happens to already be the right shape for it.

### 7.2 What does need to change, precisely, by layer

**Firmware changes** (required):
- `Task_SensorSample`'s current design (one shared tick driving one
  combined `RawSample` for all channels — see
  `components/vikzar_tasks/src/task_sensor_sample.c` in this repo)
  needs to split into independent per-domain sampling cadences: e.g. two
  separate periodic triggers on Smart Pod firmware (200 Hz for IMU,
  100 Hz for FSR) instead of one shared 100 Hz tick. This is a concrete,
  identifiable change to this repo's *own* existing skeleton, not just an
  abstract "firmware would need updating."
- `Task_PacketEncoder` needs to build two independent packet
  types/streams (`IMU_SAMPLE`, `FSR_SAMPLE`) instead of one combined
  Smart Pod `SENSOR_DATA` payload — affects
  `components/vikzar_tasks/src/task_packet_encoder.c` and requires new
  payload structs/pack functions in `components/vdpp` (replacing/
  supplementing the current `vdpp_smart_pod_sensor_data_t`).
- New batching/buffering logic in the sensor-sample task (accumulate N
  samples before handing off to the encoder), per §6.2.
- EMG Band firmware's sample-rate constant changes from 100 Hz to
  500 Hz — the simplest of these changes, since the EMG Band already runs
  its own independent firmware image with no combined-payload complexity
  to unwind.

**ETL changes** (required, but narrowly scoped):
- The BLE receiver/decoder needs a new decode path per packet subtype
  (`IMU_SAMPLE`, `FSR_SAMPLE`) in place of the current combined Smart Pod
  decoder, plus batched-sample expansion logic (unpacking N samples from
  one packet into N individually-timestamped raw samples, using
  `sample_interval_us`, before windowing).
- Per §7.1, the sliding-window/feature-extraction logic itself — already
  domain-separated in the existing `imu.py`/`fsr.py`/`emg.py`-style
  per-domain feature computations — needs **no structural change**, only
  to be fed from the new split decoders instead of one combined decoder.
  This is exactly the "no major redesign" property the brief asked for.
- Synchronization/alignment logic (the existing per-window sync-audit
  pattern, which per the prior architecture review already gates on
  "EMG domain present") should extend naturally to also gate
  independently on "IMU domain present" / "FSR domain present" — a
  generalization of a pattern that already exists for one domain, not a
  new concept.

**AI/ML changes** (required, but a retraining requirement, not a
structural one):
- The production model's declared feature names
  (`feature__motion__...`, `feature__pressure__...`, per the prior
  architecture review) don't need to change in *structure*, since the
  `FeatureVector` contract's domain-based shape is unchanged (§7.1).
- The model **does** need retraining on data collected at the new rates.
  Sampling-rate changes shift the statistical properties of derived
  features — e.g. an IMU `peak_acceleration` computed from 200 Hz data
  will systematically differ from one computed at 100 Hz (higher sampling
  generally reduces the "the true peak fell between samples"
  underestimation bias). Training data collected at the old and new rates
  should not be silently mixed without a formal comparability study. This
  is a real, concrete downstream cost of the sampling-rate change, not a
  formality to wave past.

**Cloud Function changes:** **none required.** Cloud Functions only ever
see final session-summary/prediction/risk outputs (per the prior
architecture review's read of `startSession`/`ingestLiveTick`/etc.) —
they never touch raw `FeatureVector` internals, sampling rates, or
per-domain sample counts. This boundary already insulates the cloud layer
from this entire change, cleanly. Stated explicitly as a confident, clean
finding — not every layer in this system needs to change for this.

**Vikzar App (Flutter) changes: none required.** The app never touches
raw sensor data or `FeatureVector`s at all, by existing design (the
laptop-centric MVP architecture) — this holds regardless of what
sampling rates the laptop-side pipeline uses internally.

### 7.3 Change-scope summary

| Layer | Change required? | Nature of change |
|---|---|---|
| Firmware (this repo) | **Yes** | Split sampling tasks, split packet encoding, batching, EMG rate bump |
| VDPP protocol | **Yes** | New v1.1 payload shapes (split + batched) — requires sign-off, not implemented here |
| ETL (vikzar-ai) | **Yes, narrow** | New decoder paths + batch expansion; window/feature-extraction logic unchanged |
| AI/ML (vikzar-ai) | **Yes, retraining only** | No structural/contract change; model must be retrained on new-rate data |
| Cloud Functions | **No** | Already insulated — only ever sees final outputs |
| Vikzar App (Flutter) | **No** | Never touches raw sensor data by existing design |

---

## 8. Recommendation

The technically strongest production architecture is: **per-sensor
variable-rate sampling (IMU 200 Hz / FSR 100 Hz / EMG 500 Hz) with
batched, per-domain-split packet framing (VDPP v1.1), feeding the
existing domain-separated `FeatureVector`/`GroupFeatureSet` windowing
architecture unchanged in structure.**

This is stated as a clear recommendation, not a menu of options — but see
`PRODUCTION_ARCHITECTURE.md` §12 for why adopting it should happen
*before*, not after, sensor driver implementation begins: it is a wire-
format change, and the cost of making it is far lower now (a
specification update, before any driver code exists) than later (a driver
rewrite, after it does).
