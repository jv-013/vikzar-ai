# Phase 2 — Real Hardware Demonstration Runbook

The exact, ordered sequence to run tomorrow. For deep debugging beyond
what's inlined here, see `PHASE2_HARDWARE_BRINGUP_GUIDE.md` (per-stage
detail) and `PHASE2_PRODUCTION_TEST_CHECKLIST.md` (a flat checklist).
This document is the literal thing to follow, top to bottom.

**Two demo-only substitutions are used below, both new this phase, both
loudly labeled, neither touching any existing production file:**

1. **AI inference** (`scripts/run_demo_backend.py`): the real trained
   model rejects real ETL output today (a genuine, unresolved
   feature-schema gap — see that script's own docstring and Part 4 of
   the prior phase's report). `DemoInferenceGateway`, defined in that
   script, substitutes fixed, clinically-plausible predictions so every
   *other* stage can be demonstrated end-to-end. **Do not present its
   output as a real model result.**
2. **Firestore team fan-out** (`TeamIdInjectingTransport`, same script):
   vikzar-app's `fanOutLiveMonitoring` Cloud Function is a documented
   no-op without a `teamId`, and vikzar-ai has no team concept yet to
   supply one. The wrapper sets `team_id` on the real payload before it
   reaches the real, deployed Cloud Function — the network call, the
   Function, and Firestore are all real and unmodified.

Everything else in this runbook — firmware, BLE, VDPP, ETL, Publisher,
the backend route, `PipelineOrchestrator`, the real `ACLRiskEngine`
(including this phase's real bilateral window-skew fix), Firestore, and
the Flutter app — is real, unmodified production code.

---

## Pre-flight (complete before demo day — do not attempt same-day)

- [ ] **Bosch BMI270 config blob** (`firmware/vikzar-pod-firmware/components/bmi270/bmi270_config_file.c`) is present. Without it, Smart Pod firmware cannot link. Not included in this repo (proprietary vendor data) — obtain from Bosch's `BMI270-Sensor-API` or your vendor package.
- [ ] `idf.py build` has been run at least once for both `firmware/vikzar-pod-firmware` (`idf.py set-target esp32s3`) and `firmware/vikzar-emg-firmware` (`idf.py set-target esp32c3`) in an environment with ESP-IDF v5.x installed, and errors resolved. **This has never been run in this development environment** — budget real time for first-build API-surface fixes.
- [ ] `var/artifacts/risk_policy.json` and `var/artifacts/baselines.json` exist (`scripts/bootstrap_local_artifacts.py` if not). Confirm which `player_id` has a seeded baseline (`baselines.json` — currently only `player-001`). **Whatever `--player-id` you pass tomorrow must have a matching baseline entry, or the demo backend will reject with "Player baseline is missing a configured group/target reference."**
- [ ] A real Firebase project has `firestore.rules` deployed (already written; confirm deployed, not just committed), real `VIKZAR_FIREBASE_*` credentials available, and:
  - a real coach account (`users/{uid}.workspaces.coach.teamIds` includes a real team),
  - a real `teams/{teamId}` document,
  - a real `teams/{teamId}/members/player-001` roster entry (`role: "player"`).
  - Note this team's `teamId` — it is `VIKZAR_DEMO_TEAM_ID` below.
- [ ] Flutter app builds and runs on the demo device (`flutter run` once, ahead of time).
- [ ] All 4 physical units charged.

---

## Step 1 — Flash firmware onto all 4 devices

```bash
# Left Smart Pod
cd firmware/vikzar-pod-firmware
idf.py set-target esp32s3
idf.py menuconfig   # Vikzar Firmware Configuration -> role=Smart Pod, laterality=Left
idf.py -p <PORT_LEFT_POD> build flash monitor
```
**Checkpoint:** UART log shows a boot banner, state machine reaching idle/ready, all five `vikzar_tasks` tasks starting exactly once, no reboot loop. Ctrl+] to exit monitor.
**If it fails:** link error mentioning `bmi270_config_file` → pre-flight blob is missing, stop and fix before continuing. Panic/reboot loop → capture the backtrace, cross-reference driver init order (see bring-up guide Stage 2). Re-flashing is safe and repeatable.

Repeat identically for:
```bash
idf.py -p <PORT_RIGHT_POD> build flash monitor   # laterality=Right, same project
```

```bash
# Left EMG Band
cd firmware/vikzar-emg-firmware
idf.py set-target esp32c3
idf.py menuconfig   # laterality=Left
idf.py -p <PORT_LEFT_EMG> build flash monitor
```
```bash
idf.py -p <PORT_RIGHT_EMG> build flash monitor   # laterality=Right
```
**Checkpoint (all 4):** each device's own UART log shows the correct role/laterality printed at startup — cross-check physically which unit is which port *before* moving on; a mislabeled laterality here produces no error anywhere downstream, only silently swapped left/right data (see bring-up guide Stage 5).

---

## Step 2 — Power on all 4 devices, confirm BLE advertisement

Power on (or reset) all 4 units away from the laptop that will run the receiver, then use any BLE scanner (nRF Connect, or a short `bleak` scan) to confirm all 4 are visible within ~10s.

**Expected:** `VKZ-POD-L-XXXX`, `VKZ-POD-R-XXXX`, `VKZ-EMG-L-XXXX`, `VKZ-EMG-R-XXXX`, each advertising service UUID `7b9e0001-6f34-4b2b-a1a8-8f0e4d2c0000`.
**Checkpoint:** 4 distinct advertisements, correct name prefixes.
**If it fails:** a device not advertising means Step 1 didn't actually reach the BLE service task — go back to that device's UART log (Step 1's checkpoint), not this step.

---

## Step 3 — Start the backend (with the two labeled demo substitutions)

```bash
cd vikzar-ai
export VIKZAR_RISK_POLICY_FILE="$(pwd)/var/artifacts/risk_policy.json"
export VIKZAR_BASELINES_FILE="$(pwd)/var/artifacts/baselines.json"
export VIKZAR_AUTH_REQUIRED=false
export VIKZAR_FIREBASE_ENABLED=true
export VIKZAR_FIREBASE_PROJECT_ID="<your real Firebase project id>"
# ... plus whatever other VIKZAR_FIREBASE_* variables
# FirebaseCallableTransportConfig.from_environment requires (service
# account / region — see app/api/firebase_callable_transport.py)
export VIKZAR_DEMO_TEAM_ID="<the real teamId from Pre-flight>"
export VIKZAR_CHECKPOINT_DIRECTORY="$(pwd)/var/sessions"

python scripts/run_demo_backend.py
```
**Expected console output:** the loud demo-mode banner (fixed-value inference + team-id injection, naming your `VIKZAR_DEMO_TEAM_ID`), then uvicorn's normal startup log (`Uvicorn running on http://127.0.0.1:8000`).
**Checkpoint:** process stays up, no `APIConfigurationError` traceback.
**If it fails:**
- `"Demo backend is missing required configuration: ..."` → the named env var is unset; set it.
- `"Player baseline is missing..."` will appear **later**, at ingestion time, not startup — see Step 6.
- A Firebase-related startup error → check `VIKZAR_FIREBASE_*` credentials; if you don't have real credentials handy, set `VIKZAR_FIREBASE_ENABLED=false` and continue — you will still fully validate Steps 4–9 (through the real risk assessment), just not Firestore/Flutter (Steps 10–11).

---

## Step 4 — Start the Flutter app, sign in, reach Coach Home

```bash
cd vikzar-app
flutter run   # target the demo device
```
Sign in as the coach account from Pre-flight. Land on Coach Home (Dashboard).

**Expected UI:** "Today's Squad" card, no live-session banner yet (no session is live), "Connected Pods" placeholder unchanged, "Active Alerts" card.
**Checkpoint:** app reaches Coach Home without error; no live-session banner is present yet — this is correct, not a bug (nothing has published a session yet).
**If it fails:** an auth/permission error here is unrelated to hardware — check the coach account and `firestore.rules` deployment from Pre-flight before proceeding further.

---

## Step 5 — Start the Python receiver / ETL / AI pipeline against real hardware

```bash
cd vikzar-ai
python scripts/run_production_pipeline.py \
    --player-id player-001 --age 22 --sex male --dominant-leg right \
    --position forward --session-id demo-session-$(date +%s) \
    --backend-url http://127.0.0.1:8000 --scan-timeout 10
```

### Expected BLE logs
```
Scanning for wearables (timeout=10s)...
production_pipeline.streaming  connected_device_ids=['left_emg_band', 'left_smart_pod', 'right_emg_band', 'right_smart_pod']
Connected: ['left_emg_band', 'left_smart_pod', 'right_emg_band', 'right_smart_pod']. Streaming — press Ctrl+C to stop.
```
**Checkpoint:** all 4 device_ids present in `connected_device_ids`. Fewer than 4 is not automatically an error (graceful degradation is real and tested) — but for a full demo, all 4 should be here.
**If it fails:** `BLEDeviceNotFoundError` → neither Smart Pod was found at all, nothing else can proceed; re-check Step 2. Fewer than 4 but at least one Smart Pod → the pipeline still runs, just an asymmetric topology; check the missing device's own advertisement (Step 2) independently. `discovery.duplicate_device_id` → two units share a laterality; fix menuconfig and re-flash (Step 1).

### Expected ETL logs
No `feature_set_aggregator.unconfigured_group` warnings. Occasional, isolated `calibrator.unconfigured_channel` warnings are expected and benign (identity-default calibration, undisclosed as a bug). Console prints one line per published `RawFeatureVector`, roughly every window stride (~100ms):
```
[<uuid>] published_at=2026-07-25T09:14:02.113000+00:00
  group=left_lower_limb window=...-...ms domains={'motion': {...}, 'muscle': {...}}
  group=right_lower_limb window=...-...ms domains={'motion': {...}, 'muscle': {...}}
```
**Checkpoint:** both groups present in every printed vector, `muscle` domain present in both (both EMG Bands connected), left/right `window` values differing only by a small (sub-few-ms) amount — expected real hardware skew, not an error (this phase's fix already handles it downstream).
**If it fails:** no vectors ever print → one connected group's device stopped streaming (FeatureSetAggregator has no timeout — see bring-up guide Stage 8); check that device's BLE connection specifically, not the whole pipeline.

### Expected AI inference / backend logs
Because Step 3's backend is running in **demo mode**, every ingested vector reaches a real risk assessment (not a 422). `run_production_pipeline.py`'s own console shows no ingestion errors; the backend process (Step 3's terminal) logs each request at INFO if `VIKZAR_LOG_LEVEL` is left at default. If you instead started the **real** (non-demo) backend via `create_app_from_environment`, expect and do not treat as a bug: HTTP 422 `PIPELINE_INPUT_REJECTED`, `"Required model feature is missing: feature__motion__mean_angular_velocity."` on every vector — this is the known, unresolved, out-of-scope model gap, not a regression.
**Checkpoint:** no `production_ingestion.unexpected_response` ERROR logs from `run_production_pipeline.py`.
**If it fails:** `production_ingestion.expected_degradation` INFO logs (not errors) mean a 422 occurred but was handled gracefully — check the logged `reason` field; if it's the bilateral-pair message, that's a real regression of this phase's fix, stop and investigate `app/risk_engine/validation.py`, don't proceed.

---

## Step 6 — Verify Firestore documents

While Step 5 is still streaming, check (Firebase console, or `firebase firestore:get`):

- `sessions/<session-id>/live/current` — should exist and update roughly every published vector, camelCase fields per `IngestLiveTickPayload.to_wire()` (`sessionId`, `playerId`, `sequenceNumber`, `tickTimestamp`, `connectionStatus`, `metrics: {currentLoad, cumulativeImpacts, riskScore, riskLevel, ...}`).
- `teams/<VIKZAR_DEMO_TEAM_ID>/liveMonitoring/player-001` — should appear shortly after, via the real `fanOutLiveMonitoring` trigger, now that `teamId` is present on the tick (Step 3's second substitution). Fields per BACKEND_SPECIFICATION.md §1.4: `playerId`, `sessionId`, `displayName`, `connectionStatus`, `lastTickAt`, `currentRiskScore`, `currentRiskLevel`, `currentLoad`, `cumulativeImpacts`, `updatedAt`.

**Checkpoint:** both documents exist and `updatedAt`/`lastTickAt` are advancing in real time.
**If it fails:** `sessions/.../live/current` missing → `VIKZAR_FIREBASE_ENABLED`/credentials issue (Step 3) or Step 5 never reached a 200 (Step 5's AI/backend checkpoint). `sessions/.../live/current` present but `teams/.../liveMonitoring` missing → check Cloud Functions logs for `fanOutLiveMonitoring` specifically; confirm `VIKZAR_DEMO_TEAM_ID` was actually set before starting Step 3 (it can't be changed on a running process); confirm that team/player really exist as configured in Pre-flight.

---

## Step 7 — Verify Flutter UI updates

Return to the already-running Flutter app (Step 4), on Coach Home.

**Expected:** within a few seconds of Step 6's `teams/.../liveMonitoring` document appearing, a **"Session is live — 1 player tracked"** banner appears beneath Today's Squad. Tap it.

**Expected on Live Team Monitoring:** one player card — name, a connection-status dot, a risk chip ("Normal", Mineral Blue, given the demo gateway's fixed values), a current-load figure, no colored border (risk is Normal/Low). No fabricated fields — everything traces to the real Firestore document from Step 6.

**Checkpoint:** the banner and the card both update live as Step 5 keeps streaming (no manual refresh needed — this is a real Firestore listener).
**If it fails:** app shows the *empty* state ("Start a training session...") indefinitely → re-check Step 6's `teams/.../liveMonitoring` document actually exists for the *same* `teamId` the signed-in coach's account belongs to (Pre-flight) — a mismatched team ID here is invisible everywhere except this exact check. Banner appears but tapping shows nothing/crashes → check the Flutter console for the actual error; this path has automated test coverage (`test/features/live_monitoring/`), so a crash here indicates something environment-specific, not a known gap.

---

## Step 8 — Stop, in order

1. Ctrl+C `scripts/run_production_pipeline.py` (Step 5) — it stops the BLE receiver and awaits in-flight ingestion requests before exiting.
2. Ctrl+C `scripts/run_demo_backend.py` (Step 3).
3. Power off the 4 hardware units.

Firestore documents are left as-is (not deleted) — safe to inspect afterward; re-running Step 5 with a fresh `--session-id` starts a new, independent demonstration without needing to repeat Steps 1–4.

---

## What this run does and does not prove

**Proves, with real hardware and real, unmodified production code:** firmware boot and BLE advertisement, multi-device discovery and connection (all 4 production topologies are supported, not just 2+2), VDPP decode, the full ETL chain including this phase's real bilateral window-skew fix under genuine hardware timing, the real backend ingestion route and `PipelineOrchestrator`, the real `ACLRiskEngine`, the real Firebase sync layer, real Firestore writes at both `sessions/.../live/current` and (via the team-id fix) `teams/{teamId}/liveMonitoring`, and the real, tested Flutter Live Team Monitoring screen consuming it live.

**Does not prove:** that the trained model produces clinically meaningful predictions from real sensor data (the feature-schema gap is real, cited, and unresolved by design this phase) — the risk scores/chips seen in Step 7 are `DemoInferenceGateway`'s fixed values, not real inference. Say this explicitly if presenting the demo live.
