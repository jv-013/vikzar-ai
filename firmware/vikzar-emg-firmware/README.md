# vikzar-emg-firmware

ESP-IDF / FreeRTOS / NimBLE firmware for the Vikzar EMG Band strap
(two BioAmp Candy analog EMG channels on an ESP32-C3), per the VIKZAR
Hardware Summary. A separate top-level project from
`../vikzar-pod-firmware` because ESP-IDF's `IDF_TARGET` is a
single, whole-project setting and this hardware is a different chip
(ESP32-C3 vs. the Smart Pod's ESP32-S3) — see `CMakeLists.txt` for the
full rationale. Everything else — VDPP, `vdpp_encoder`, `vikzar_ble`'s
GATT layer, `vikzar_config`, `vikzar_tasks`' five-task pipeline,
`vikzar_state_machine`, `vikzar_log`, and the `bioamp_candy` driver —
is reused unmodified from `../vikzar-pod-firmware/components` via
`EXTRA_COMPONENT_DIRS`. Only `main/` (device-role-agnostic, identical
in content to the Smart Pod project's) and `sdkconfig.defaults`
(ESP32-C3 target) are new to this directory.

This is a new, isolated project. Nothing in `vikzar-ai` or `vikzar-app`
outside `vikzar-ai/firmware/` was modified to build it.

## Hardware

Per the VIKZAR Hardware Summary's EMG strap section:

- **MCU: ESP32-C3 Development Board.**
- **Two BioAmp Candy analog EMG modules** — quadriceps on GPIO3,
  hamstrings on GPIO4, both strictly ADC1 (ADC2 is corrupted by radio
  activity on this chip while BLE is active).
- **500 Hz sampling per channel**, 12-bit ADC (0-4095), no oversampling
  (see `components/bioamp_candy/include/bioamp_candy.h` for why —
  averaging would attenuate the muscle-activation transients this
  hardware exists to capture).
- **BLE GATT streaming**, reusing the same VSDS/VDTS characteristics
  (`7B9E0002` Stream, `7B9E0011` Heartbeat) as the Smart Pod — packets
  are routed by `packet_type`, not by which project sent them.
- **Packet batching**: 5 complete VDPP EMG SENSOR_DATA packets per BLE
  NOTIFY (see `vikzar_config.h`'s `VIKZAR_EMG_STREAM_BATCH_SIZE` for the
  100 Hz-equivalent-NOTIFY-rate rationale). The Python laptop receiver
  must split a batched notification back into individual packets before
  handing them to Packet Validation — see
  `app/etl/receiver/vdpp_packet_splitter.py` in the `vikzar-ai` repo.

`vdpp_emg_band_sensor_data_t`'s third field, `raw_emg_ref`, has no
corresponding physical channel on this hardware (BioAmp Candy's
reference electrode is part of its own analog front end, not a separate
ADC input) — it is always written as 0, not fabricated. See
`vdpp_encoder_build_emg_band_sensor_data()`'s header comment.

## Building

Requires ESP-IDF v5.x (`idf.py`) — not installed in the environment this
was written in, so `idf.py build` has not actually been run against this
tree (same disclosure as every ESP-IDF-facing file in `vikzar-pod-firmware`).

```bash
idf.py set-target esp32c3
idf.py menuconfig   # optional: Vikzar Firmware Configuration -> laterality/mount
idf.py build
idf.py -p <PORT> flash monitor
```

## Testing

`components/bioamp_candy/src/bioamp_candy_core.c` is pure ISO C99 and
host-tested alongside every other driver core in this repo — see
`../vikzar-pod-firmware/tools/host_tests/run.sh` (that script already
covers `bioamp_candy_core` and the new `vdpp_encoder_build_emg_band_
sensor_data` tests; nothing in this directory needs its own copy).
`components/bioamp_candy/src/bioamp_candy_adc.c` (ESP-IDF ADC glue),
`task_sensor_sample.c`'s EMG read path, and `task_ble_service.c`'s
batching are not host-testable (real ESP-IDF/FreeRTOS dependency) and
have not been verified against real hardware.
