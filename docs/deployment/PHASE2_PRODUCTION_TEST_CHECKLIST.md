# Phase 2 — Production Test Checklist

Concise field checklist for live hardware testing. Each item links to the
matching stage in `PHASE2_HARDWARE_BRINGUP_GUIDE.md` for full detail,
debugging steps, and recovery procedures. Check off in order — most later
checks assume earlier ones passed.

## Hardware power-up
- [ ] All 4 units (2 Smart Pods, 2 EMG Bands) power on and hold charge
- [ ] BMI270 config blob (`components/bmi270/bmi270_config_file.c`) is
      present **before** building — Smart Pod firmware will not link
      without it
- [ ] `idf.py build` succeeds for both firmware projects (first real
      build in this environment — budget time for API fixes, see guide
      Stage 1)
- [ ] `idf.py flash` succeeds for all 4 physical units

## Firmware version verification
- [ ] Each unit's UART boot log shows the expected role/laterality
      (`idf.py menuconfig` setting matches physical labeling)
- [ ] No boot loop / panic in `idf.py monitor` output for any unit
- [ ] All five `vikzar_tasks` FreeRTOS tasks start exactly once per unit

## BLE connectivity
- [ ] All 4 devices advertise with correct name prefix
      (`VKZ-POD-L/R-XXXX`, `VKZ-EMG-L/R-XXXX`) and VSDS service UUID
      (`7b9e0001-...`)
- [ ] `discover_all_wearables()` (via `scripts/run_production_pipeline.py`)
      finds all 4 within one scan window
- [ ] No `discovery.duplicate_device_id` warning (would mean two units
      share a laterality/role)
- [ ] All 4 connections established and stable (no repeated
      `BLEConnectionError`)

## Multi-device synchronization
- [ ] Physical laterality of each unit matches its advertised name AND
      its mapped `device_id` (`left_smart_pod` etc.) — verify by
      inspection, not by trusting labels (guide Stage 5)
- [ ] `reference_timestamp` progresses monotonically per device, no
      backward jumps or large gaps
- [ ] Left/right group `window_start` skew is small (sub-few-ms) — large
      skew (seconds) indicates a BLE quality issue, not a sync defect

## Packet integrity (CRC, sequence numbers, timestamps)
- [ ] Sustained decode of `ValidatedPacket`s from all 4 devices
- [ ] CRC-16/CCITT-FALSE rejections are zero or rare/isolated, not
      sustained
- [ ] Sequence numbers increment without large or growing gaps per
      device
- [ ] `device_timestamp_ms` progresses at a realistic rate (no rollover
      mid-session)

## ETL health
- [ ] Steady cadence of `AggregatedFeatureCycle`s emitted (~1 per window
      stride)
- [ ] No indefinitely-growing per-group queue (FeatureSetAggregator has
      no timeout — a stalled group's queue growing means that device's
      stream stopped, see guide Stage 8)
- [ ] Only benign `calibrator.unconfigured_channel` warnings, no
      `feature_set_aggregator.unconfigured_group` warnings

## Publisher health
- [ ] `scripts/run_production_pipeline.py` prints one line per published
      `RawFeatureVector`, both `left_lower_limb`/`right_lower_limb`
      groups present
- [ ] `muscle` domain present in both groups (both EMG Bands connected,
      2 Pods+2 EMGs topology)

## AI pipeline health
- [ ] **Expected**, not a failure: real model against real ETL output
      returns HTTP 422 `"Required model feature is missing..."` (known,
      documented, unresolved feature-schema gap — see guide Stage 10 and
      Part 4)
- [ ] `pytest tests/inference/ tests/api/test_pipeline.py -v` passes
      (proves model-loading plumbing works against a schema-compatible
      fixture)
- [ ] `pytest tests/etl/test_production_end_to_end.py -v` passes (proves
      this phase's bilateral window-skew fix against real ETL output,
      via `ContractInferenceGateway`)

## Backend health
- [ ] `uvicorn "app.api.server:create_app_from_environment" --factory`
      starts cleanly with required `VIKZAR_*` env vars set
- [ ] `POST /api/v1/sessions/start` returns 201
- [ ] `POST .../feature-vectors` does **not** return 422
      `"Every risk-history window must contain..."` — if it does, that's
      a genuine regression of this phase's fix, stop and investigate

## Firestore writes
- [ ] `VIKZAR_FIREBASE_ENABLED=true` and real Firebase credentials
      configured before expecting any writes
- [ ] `sessions/{sessionId}/live/current` document appears after a
      successful (HTTP 200) ingestion
- [ ] `teams/{teamId}/liveMonitoring/{playerId}` document appears via
      `fanOutLiveMonitoring` (check Cloud Functions logs if missing)
- [ ] Field set matches `BACKEND_SPECIFICATION.md` §21.4 exactly

## Flutter updates
- [ ] **Not testable tomorrow, by design**: `lib/features/live_monitoring/`
      is unbuilt scaffolding (`.gitkeep` only) — there is no screen to
      observe updating. Validate the Firestore documents directly
      instead (previous section) as the readiness check for this
      not-yet-built screen.
