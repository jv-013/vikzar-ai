/**
 * VDPP packet encoder — combines this repo's four Smart Pod sensor
 * drivers (BMI270, FSR, ADXL372, MAX17048) with VDPP's already-frozen
 * header/CRC/payload primitives (components/vdpp) into complete,
 * ready-to-transmit packet byte buffers.
 *
 * Scope: SENSOR_DATA (Smart Pod, VDPP v1.1 — BMI270 + FSR + ADXL372
 * combined into the 24-byte payload from the prior phase; EMG Band,
 * this phase — BioAmp Candy's two channels), HEARTBEAT (MAX17048), and
 * DEVICE_INFO.
 *
 * Explicitly, deliberately NOT in this component: any BLE/transport
 * code, any FreeRTOS task/queue integration, any dependency on
 * vikzar_ble or vikzar_tasks. This module's entire job ends at "produce
 * a finished byte buffer" — what happens to that buffer next (streamed
 * over a GATT characteristic, written to a queue, etc.) is a later
 * phase's concern and is not referenced here at all, by design.
 *
 * Pure ISO C99. Depends on components/vdpp (protocol) and the four
 * driver components' PUBLIC HEADERS only (for their raw-sample struct
 * types) — not on ESP-IDF, not on any driver's hardware-facing SPI/I2C/
 * ADC glue source files. Host-testable in full (see
 * tools/host_tests/test_vdpp_encoder.c), same as every *_core.c file in
 * this repo.
 *
 * Two things this encoder deliberately does NOT own, and takes as
 * explicit caller-supplied inputs instead, because it has no legitimate
 * way to know them on its own:
 *   - `device_timestamp_ms`: no clock/time source is referenced here at
 *     all (keeps this component dependency-free and host-testable
 *     without a mock clock). A future task-layer caller supplies this
 *     from e.g. esp_timer_get_time().
 *   - Status flag bits this encoder has no visibility into
 *     (RECORDING_ACTIVE from the state machine, TIME_SYNCHRONIZED from
 *     the command processor, SENSOR_FAULT from... no single owner is
 *     obvious yet). See vdpp_encoder_compute_status_flags()'s
 *     `extra_flags` parameter.
 *
 * One judgment call, documented rather than silently assumed:
 * VDPP_v1.0.md describes `sequence_number` only as "a monotonically
 * increasing packet counter per device session," without saying whether
 * that's one counter shared across every packet type a device sends, or
 * a separate counter per packet type. This encoder implements ONE
 * shared counter across SENSOR_DATA/HEARTBEAT/DEVICE_INFO — the simpler
 * reading, and the one that lets a receiver detect a gap in ANY packet
 * type from a device using a single running expectation, not three.
 */

#ifndef VIKZAR_VDPP_ENCODER_H
#define VIKZAR_VDPP_ENCODER_H

#include <stdint.h>

#include "vdpp.h"
#include "vdpp_payloads.h"

#include "adxl372.h"
#include "bioamp_candy.h"
#include "bmi270.h"
#include "fsr.h"
#include "max17048.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    vdpp_device_identifier_t device_identifier;
    vdpp_mount_location_t mount_location;
    uint32_t sequence_number;
} vdpp_encoder_t;

/**
 * Initializes `enc` with a fixed device identity (unchanging for the
 * life of a flashed unit — matching vikzar_config_vdpp_device_identifier()/
 * vikzar_config_default_mount_location(), which a future integration
 * would source these from) and sequence_number = 0.
 */
void vdpp_encoder_init(vdpp_encoder_t *enc, vdpp_device_identifier_t device_identifier,
                        vdpp_mount_location_t mount_location);

/**
 * Resets the shared sequence counter to 0. VDPP_v1.0.md section 5.4 ties
 * this to START_CAPTURE ("Device sets status_flags Bit 4 to 1 and resets
 * sequence counter") — calling this at the right moment is a future
 * command-processor integration's responsibility, not something this
 * encoder decides on its own; the mechanism is provided, not wired to
 * anything automatically.
 */
void vdpp_encoder_reset_sequence(vdpp_encoder_t *enc);

/**
 * Computes a VDPP status_flags byte: `extra_flags` OR'd with
 * VDPP_STATUS_FLAG_LOW_BATTERY (if `battery->percent_soc` is below
 * VDPP_STATUS_FLAG_LOW_BATTERY's spec-defined 15% threshold, see
 * vdpp.h) and VDPP_STATUS_FLAG_CHARGING (if `battery->charge_state ==
 * MAX17048_CHARGE_STATE_CHARGING`) — the two bits this encoder can
 * legitimately derive on its own from data it already has access to.
 * `extra_flags` carries whatever the caller determines for the
 * remaining bits (RECORDING_ACTIVE, TIME_SYNCHRONIZED, SENSOR_FAULT);
 * pass 0 if none apply. `battery` may be NULL (e.g. before the first
 * MAX17048 read succeeds) — LOW_BATTERY/CHARGING are simply left unset
 * in that case, not guessed at.
 *
 * Intended to be called once per packet-building pass and the result
 * passed as `status_flags` to whichever build_* function(s) follow —
 * status_flags is a header field present on every packet type, not
 * something HEARTBEAT alone carries, so this is deliberately a
 * standalone helper rather than folded into vdpp_encoder_build_heartbeat().
 */
uint8_t vdpp_encoder_compute_status_flags(const max17048_battery_state_t *battery,
                                           uint8_t extra_flags);

/**
 * Builds a complete Smart Pod SENSOR_DATA packet (VDPP v1.1, 24-byte
 * payload, 48 bytes total) from one reading each of BMI270, FSR, and
 * ADXL372 — a direct field-for-field combination, no unit conversion
 * (see vdpp_payloads.h's vdpp_smart_pod_sensor_data_v1_1_t: every driver
 * in this repo was deliberately built to output exactly the types/
 * ranges this payload expects). Increments `enc->sequence_number` on
 * success only.
 *
 * Returns the total packet length written to `out_buf` (48), or 0 on
 * failure (see `*out_status`). `out_buf_size` must be >= 48
 * (VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_SMART_POD_SENSOR_DATA_V1_1 +
 * VDPP_TRAILER_SIZE).
 */
size_t vdpp_encoder_build_smart_pod_sensor_data(
    vdpp_encoder_t *enc, uint8_t status_flags, uint64_t device_timestamp_ms,
    const bmi270_raw_sample_t *imu, const fsr_reading_t *fsr,
    const adxl372_raw_sample_t *high_g, uint8_t *out_buf, size_t out_buf_size,
    vdpp_status_t *out_status);

/**
 * Builds a complete EMG Band SENSOR_DATA packet (30 bytes total) from
 * one BioAmp Candy reading (components/bioamp_candy).
 *
 * vdpp_emg_band_sensor_data_t (vdpp_payloads.h) has three uint16
 * fields — quadriceps, hamstring, raw_emg_ref — but this hardware (per
 * the VIKZAR Hardware Summary's EMG strap BOM/wiring) has exactly two
 * physical ADC channels: BioAmp Candy's own reference electrode is part
 * of its analog front end, not a separate signal this MCU samples.
 * raw_emg_ref is therefore always written as 0 here — a documented
 * absence, not a fabricated third channel — rather than inventing a
 * value or silently redefining VDPP's already-frozen payload shape to
 * drop the field.
 *
 * Increments `enc->sequence_number` on success only. Returns the total
 * packet length (30), or 0 on failure. `out_buf_size` must be >= 30
 * (VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_EMG_BAND_SENSOR_DATA +
 * VDPP_TRAILER_SIZE).
 */
size_t vdpp_encoder_build_emg_band_sensor_data(vdpp_encoder_t *enc, uint8_t status_flags,
                                                uint64_t device_timestamp_ms,
                                                const bioamp_candy_reading_t *emg,
                                                uint8_t *out_buf, size_t out_buf_size,
                                                vdpp_status_t *out_status);

/**
 * Builds a complete HEARTBEAT packet (28 bytes total) from a MAX17048
 * reading plus an explicit board temperature.
 *
 * `board_temperature_c` is NOT derived from `battery` — MAX17048
 * reports voltage/SOC/charge-rate, not temperature. Battery temperature
 * sensing (an NTC on an ESP32 ADC input, per the latest PCB revision)
 * has no driver in this repo yet — no GPIO/net evidence for it has been
 * confirmed from any schematic reviewed so far (see vikzar_config.h).
 * Until that driver exists, callers must supply this value from
 * whatever source they have (a placeholder they choose consciously, not
 * one this encoder invents on their behalf).
 *
 * `percent_soc` is clamped to [0, 100] before narrowing to uint8_t —
 * MAX17048's ModelGauge algorithm can report slightly above 100% near
 * full charge, which this is where that gets clamped for the wire
 * format. `voltage_v` is converted to millivolts by rounding
 * `voltage_v * 1000`.
 *
 * Increments `enc->sequence_number` on success only. Returns the total
 * packet length (28), or 0 on failure. `out_buf_size` must be >= 28.
 */
size_t vdpp_encoder_build_heartbeat(vdpp_encoder_t *enc, uint8_t status_flags,
                                     uint64_t device_timestamp_ms,
                                     const max17048_battery_state_t *battery,
                                     int8_t board_temperature_c, uint8_t *out_buf,
                                     size_t out_buf_size, vdpp_status_t *out_status);

/**
 * Builds a complete DEVICE_INFO packet (56 bytes total) from an
 * already-populated vdpp_device_info_t (components/vdpp/include/
 * vdpp_payloads.h — this encoder adds no fields of its own; firmware
 * version/hardware revision/serial number/MAC are identity facts a
 * future caller sources from provisioning data, not something this
 * encoder determines).
 *
 * Increments `enc->sequence_number` on success only. Returns the total
 * packet length (56), or 0 on failure. `out_buf_size` must be >= 56.
 */
size_t vdpp_encoder_build_device_info(vdpp_encoder_t *enc, uint8_t status_flags,
                                       uint64_t device_timestamp_ms,
                                       const vdpp_device_info_t *identity, uint8_t *out_buf,
                                       size_t out_buf_size, vdpp_status_t *out_status);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_VDPP_ENCODER_H */
