/**
 * Central configuration for Vikzar Pod/EMG Band firmware.
 *
 * Three kinds of configuration live here, deliberately kept apart:
 *
 *  1. Architecture constants (timing, task priorities/cores/stacks, queue
 *     depths, BLE connection parameters) — these come straight out of the
 *     "Locked System Architecture" docs (VDPP_v1.0.md,
 *     12_ESP32_FIRMWARE_ARCHITECTURE.md,
 *     11_PRODUCTION_BLE_GATT_SPECIFICATION.md) and are NOT meant to be
 *     runtime/build tunable — changing them means the firmware no longer
 *     matches the locked spec, so they're plain #defines, not Kconfig.
 *
 *  2. Physical hardware pinout (MCU, SPI/I2C/ADC GPIO assignments) — as of
 *     this phase, the production PCB schematic (`PCB.sch`, components
 *     ESP32-S3-MINI-1-N8 / BMI270 / ADXL372 / MAX17048 / TP4056) is the
 *     source of truth for this, superseding the target-MCU assumption in
 *     the "locked" docs above (which assumed ESP32-C3). See §"Physical
 *     hardware pinout" below and this repo's README for what changed and
 *     why. The wire-protocol/BLE-GATT specs those docs define are
 *     unaffected — MCU family doesn't change VDPP or GATT structure, only
 *     which low-level peripheral driver code talks to which pins.
 *
 *  3. Device identity (role: Smart Pod vs EMG Band, laterality: left vs
 *     right, default mount location) — this is a per-flashed-unit
 *     property the spec assumes exists but never says how it's set. It's
 *     exposed as Kconfig (`idf.py menuconfig` -> "Vikzar Firmware
 *     Configuration") so each physical unit can be built/flashed with its
 *     own identity without editing source, via vikzar_config_*() below.
 */

#ifndef VIKZAR_CONFIG_H
#define VIKZAR_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#include "vdpp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Sampling / timing — 12_ESP32_FIRMWARE_ARCHITECTURE.md sections 1 & 3  */
/* --------------------------------------------------------------------- */

#define VIKZAR_SAMPLE_RATE_HZ        100
#define VIKZAR_SAMPLE_INTERVAL_MS    10
#define VIKZAR_SAMPLE_INTERVAL_US    (1000000 / VIKZAR_SAMPLE_RATE_HZ)

/* EMG Band phase: the VIKZAR Hardware Summary specifies a strict 500 Hz
 * per-channel sampling rate for the BioAmp Candy modules ("critical for
 * capturing the fast electrical transients of muscle firing without
 * aliasing"), 5x the Smart Pod's 100 Hz — genuinely different hardware
 * with genuinely different timing needs, not a value this firmware
 * would ever want to share with VIKZAR_SAMPLE_INTERVAL_US above. See
 * vikzar_config_sample_interval_us() below for how a single flashed
 * unit picks between the two at runtime, by role. */
#define VIKZAR_EMG_SAMPLE_RATE_HZ     500
#define VIKZAR_EMG_SAMPLE_INTERVAL_MS 2 /* rounded down from 2.0ms; the exact
                                          * period is derived in _US below,
                                          * not from this rounded value */
#define VIKZAR_EMG_SAMPLE_INTERVAL_US (1000000 / VIKZAR_EMG_SAMPLE_RATE_HZ)

#define VIKZAR_HEARTBEAT_INTERVAL_MS 5000

/* EMG Band phase: how many complete, individually-valid VDPP SENSOR_DATA
 * packets Task_BLEService concatenates into one BLE NOTIFY before
 * sending (see task_ble_service.c). At 500 Hz, sending one 30-byte VDPP
 * packet (22-byte header + 6-byte EMG payload + 2-byte CRC) per NOTIFY
 * would mean 500 NOTIFY calls/second — the VIKZAR Hardware Summary's own
 * reference firmware batches for exactly this reason ("preventing data
 * bottlenecks"). Batching 5 packets/NOTIFY yields 100 NOTIFY/s, matching
 * the Smart Pod's already-accepted 100 Hz single-packet-per-NOTIFY
 * cadence — not a redesign of VDPP (every embedded packet is
 * byte-identical to a standalone one; only how many travel in one BLE
 * write changes) and not a redesign of the ETL receiver (which splits
 * a batched buffer back into individual packets before Packet
 * Validation ever sees it — see app/etl/receiver/vdpp_packet_splitter.py
 * in the vikzar-ai repo). 5 * 30 = 150 bytes, requiring a negotiated ATT
 * MTU of at least 153 bytes — comfortably under VIKZAR_BLE_TARGET_MTU
 * (247) below, but (like every BLE assumption in this repo) not yet
 * validated against real hardware/a real central's negotiated MTU.
 * Smart Pod's batch size stays 1 — functionally its current unbatched
 * behavior, unchanged — see vikzar_config_stream_batch_size() below. */
#define VIKZAR_EMG_STREAM_BATCH_SIZE   5
#define VIKZAR_SMART_POD_STREAM_BATCH_SIZE 1

/* Low battery cutoff — section 6.4: "below 3.3V (approx 5% SOC)". */
#define VIKZAR_LOW_BATTERY_MILLIVOLTS 3300

/* --------------------------------------------------------------------- */
/* FreeRTOS task topology — 12_ESP32_FIRMWARE_ARCHITECTURE.md section 3  */
/* --------------------------------------------------------------------- */

#define VIKZAR_TASK_CORE_ID 0 /* every task pinned to Core 0 per spec */

#define VIKZAR_TASK_SENSOR_SAMPLE_PRIORITY     5
#define VIKZAR_TASK_SENSOR_SAMPLE_STACK_BYTES  4096

#define VIKZAR_TASK_PACKET_ENCODER_PRIORITY    4
#define VIKZAR_TASK_PACKET_ENCODER_STACK_BYTES 4096

#define VIKZAR_TASK_BLE_SERVICE_PRIORITY       3
#define VIKZAR_TASK_BLE_SERVICE_STACK_BYTES    6144

#define VIKZAR_TASK_COMMAND_PROCESSOR_PRIORITY     2
#define VIKZAR_TASK_COMMAND_PROCESSOR_STACK_BYTES  3072

#define VIKZAR_TASK_TELEMETRY_POWER_PRIORITY       1
#define VIKZAR_TASK_TELEMETRY_POWER_STACK_BYTES    3072

/* Inter-task queues (statically allocated, section 3). */
#define VIKZAR_SENSOR_QUEUE_DEPTH 10 /* xSensorQueue: RawSample structs   */
#define VIKZAR_BLE_TX_QUEUE_DEPTH 10 /* xBLETxQueue: VDPP packet buffers  */

/* --------------------------------------------------------------------- */
/* BLE connection parameters — 11_PRODUCTION_BLE_GATT_SPECIFICATION.md   */
/* section 3.2. NimBLE connection interval units are 1.25 ms each;       */
/* supervision timeout units are 10 ms each.                             */
/* --------------------------------------------------------------------- */

#define VIKZAR_BLE_CONN_INTERVAL_MIN_UNITS   6   /* 7.5 ms */
#define VIKZAR_BLE_CONN_INTERVAL_MAX_UNITS   12  /* 15 ms  */
#define VIKZAR_BLE_CONN_LATENCY              0
#define VIKZAR_BLE_SUPERVISION_TIMEOUT_UNITS 200 /* 2000 ms */
#define VIKZAR_BLE_TARGET_MTU                247

#define VIKZAR_BLE_RECONNECT_MAX_RETRIES      3
#define VIKZAR_BLE_RECONNECT_BACKOFF_BASE_MS  1000 /* 1s, 2s, 4s */

/* --------------------------------------------------------------------- */
/* Physical hardware pinout — production PCB schematic (PCB.sch), is the */
/* source of truth for this section, superseding the ESP32-C3 pinout in  */
/* 12_ESP32_FIRMWARE_ARCHITECTURE.md. Confirmed on-schematic: MCU is     */
/* ESP32-S3-MINI-1-N8 (8 MB flash, "N8"), IMUs are BMI270 + ADXL372      */
/* sharing one SPI bus with independent chip-selects, battery gauge is   */
/* MAX17048 over I2C (not an ADC voltage divider), charge front-end is   */
/* TP4056 + DW01A + FS8205A.                                             */
/*                                                                       */
/* GPIO numbers below are cross-referenced against the schematic's net   */
/* labels (FSR1/2/3, CS_A/CS_B, INTA/INTA1, INTB/INTB1, SDA/SCL,         */
/* MOSI_B/SCK/MISO_B — all present and matching on PCB.sch) using the    */
/* clean, unambiguous pin-mapping table from the original hardware       */
/* summary (same signal names, same board family) as the numeric         */
/* source, since the schematic PDF's own text layer reorders pin         */
/* numbers unreliably. Worth a visual double-check against PCB.sch       */
/* directly before final production sign-off; not currently in doubt     */
/* enough to block driver implementation.                                */
/*                                                                       */
/* PCB revision update (post-original-schematic, per the PCB designer,   */
/* GPIO-relevant items only — none of these required a pin/constant      */
/* change below):                                                        */
/*   - External SDA/SCL pull-up resistors confirmed present (see         */
/*     components/max17048/src/max17048_i2c.c — internal pull-ups        */
/*     disabled accordingly).                                            */
/*   - A physical ON/OFF slide switch was added. Assumed to be a         */
/*     mechanical cut in the battery power path (no GPIO, no firmware    */
/*     interaction) rather than a software-readable switch — no evidence */
/*     of a switch-state GPIO exists anywhere reviewed, and if the MCU   */
/*     is running at all the switch is, by construction, ON. If this     */
/*     assumption is wrong (e.g. a soft-latch design where a GPIO senses */
/*     the switch and firmware holds its own power rail), that would     */
/*     need a real GPIO assignment this repo doesn't have evidence for   */
/*     yet — flagged here rather than guessed.                           */
/*   - TP4056 charge-current-setting resistor adjusted for a 500-800mAh  */
/*     prototype cell. Purely an analog BOM value on TP4056's ISET pin;  */
/*     TP4056 isn't I2C/firmware-configurable in this design, so no      */
/*     driver change follows from this.                                 */
/*   - NTC battery-temperature sensing via an ESP32 ADC input (2-wire    */
/*     battery connector preserved) is planned but NOT implemented       */
/*     anywhere in this repo yet: no net name, GPIO, or ADC channel for  */
/*     it has been confirmed from any schematic reviewed so far. No      */
/*     constant is defined for it below, deliberately, until that's      */
/*     confirmed — a future phase's job, not silently assumed here.      */
/* --------------------------------------------------------------------- */

/* Shared SPI bus — BMI270 (this phase) and ADXL372 (future phase) both
 * sit on this one bus with independent chip-selects; SCK/MOSI/MISO are
 * not per-device. */
#define VIKZAR_SPI_HOST         SPI2_HOST
#define VIKZAR_PIN_SPI_MOSI     15
#define VIKZAR_PIN_SPI_SCK      16
#define VIKZAR_PIN_SPI_MISO     17

/* BMI270 (Phase 1, this driver). */
#define VIKZAR_PIN_BMI270_CS    14
#define VIKZAR_PIN_BMI270_INT1  21 /* net "INTB"  */
#define VIKZAR_PIN_BMI270_INT2  22 /* net "INTB1" */

/* ADXL372 (this driver) — shares VIKZAR_SPI_HOST/MOSI/SCK/MISO above
 * with BMI270, own CS/INT pins. Cross-referenced against the schematic
 * the same way as BMI270's pins. */
#define VIKZAR_PIN_ADXL372_CS    12 /* net "CS_A"  */
#define VIKZAR_PIN_ADXL372_INT1  18 /* net "INTA"  */
#define VIKZAR_PIN_ADXL372_INT2  20 /* net "INTA1" */

/* MAX17048 battery fuel gauge (Phase 4, this driver) — separate I2C
 * bus, the only I2C device on this board (no bus-sharing concerns).
 * Cross-referenced against the schematic the same way as the SPI pins
 * above. */
#define VIKZAR_I2C_PORT     I2C_NUM_0
#define VIKZAR_PIN_I2C_SDA  11
#define VIKZAR_PIN_I2C_SCL  10

/* MAX17048's ALERT pin connects to a schematic net literally named
 * "INT" (test point TP11), but which ESP32-S3 GPIO that net lands on
 * could not be confidently extracted from the schematic text the way
 * CS_A/CS_B/INTA/INTA1/INTB/INTB1 could (those matched a clean,
 * independently-sourced pin table; this one didn't have an equivalent
 * cross-reference). Rather than guess a number, this driver doesn't use
 * the physical ALERT pin at all — MAX17048's alert state is also
 * readable over I2C (CONFIG register's ALRT bit, see
 * components/max17048), which this driver polls instead. If a future
 * phase wants interrupt-driven low-battery wake, that GPIO needs
 * confirming against the schematic first — no constant is defined here
 * for it, deliberately, rather than defining one with an unconfirmed
 * value.
 *
 * Similarly, MAX17048's QSTRT pin has no clear net/GPIO evidence in the
 * schematic text either. Not used: this driver triggers quick-start (if
 * ever called — it's an explicit opt-in, not automatic, see
 * components/max17048/include/max17048.h) via the equivalent I2C MODE
 * register command instead of the physical pin, which sidesteps needing
 * to know its wiring at all. */

/* FSR zones 1-3 (Phase 2, this driver) — ADC1, cross-referenced against
 * the schematic the same way as the SPI/I2C pins above: GPIO4, GPIO5,
 * GPIO6. On ESP32-S3, ADC1's 10 channels map to GPIO1-GPIO10 as
 * ADC1_CH0-ADC1_CH9 respectively (a fixed silicon mapping, not a board
 * wiring choice) — GPIO4/5/6 are therefore ADC1_CH3/CH4/CH5. Worth a
 * datasheet double-check like everything else in this section, but this
 * particular mapping is standard/well-documented, not schematic-text
 * dependent the way the SPI/I2C GPIO numbers were. */
#define VIKZAR_ADC_UNIT           ADC_UNIT_1
#define VIKZAR_ADC_ATTEN          ADC_ATTEN_DB_12 /* full ~0-3.3V range; see
                                                    * components/fsr for the
                                                    * ESP-IDF version-naming
                                                    * caveat (was DB_11 in
                                                    * older IDF) */
#define VIKZAR_ADC_BITWIDTH       ADC_BITWIDTH_12  /* matches VDPP's 0-4095 */

#define VIKZAR_PIN_FSR1           4  /* ADC1_CH3 */
#define VIKZAR_PIN_FSR2           5  /* ADC1_CH4 */
#define VIKZAR_PIN_FSR3           6  /* ADC1_CH5 */

/* --------------------------------------------------------------------- */
/* EMG Band pinout — VIKZAR Hardware Summary (EMG strap section) is the  */
/* source of truth for this section. Genuinely different hardware from  */
/* everything above: MCU is ESP32-C3 (not the Smart Pod's ESP32-S3), no */
/* SPI/I2C peripherals at all, exactly two analog inputs. A single      */
/* flashed unit is always exactly one role (Smart Pod XOR EMG Band, see */
/* "Device identity" below), so these constants coexisting with the     */
/* Smart-Pod-only ones above is harmless — whichever role isn't active  */
/* simply never references its own section's constants. Built as a      */
/* separate top-level project (firmware/vikzar-emg-firmware/, its own   */
/* sdkconfig.defaults targeting esp32c3) that reuses this component     */
/* unmodified via EXTRA_COMPONENT_DIRS, since ESP-IDF's IDF_TARGET is a */
/* single, whole-project setting — one build cannot produce both an S3  */
/* and a C3 image, so unlike role/laterality (a real Kconfig choice     */
/* within one project), the S3-vs-C3 split has to be a separate project.*/
/* --------------------------------------------------------------------- */

/* BioAmp Candy quadriceps (GPIO3) / hamstrings (GPIO4) — ADC1 only, per
 * the hardware summary's own "ADC/BLE Conflict" section: ADC2 shares
 * internal resources with the radio on ESP32-C3 and would be corrupted
 * while BLE is active, so both signal wires are strictly ADC1 pins,
 * exactly like the Smart Pod's FSR zones above are strictly ADC1 for
 * the analogous reason on ESP32-S3. ESP32-C3's ADC1 maps channels 0-4
 * directly onto GPIO0-GPIO4 (a fixed 1:1 silicon mapping per the
 * ESP32-C3 technical reference manual — no offset the way ESP32-S3's
 * ADC1_CH0=GPIO1 mapping has), so GPIO3/GPIO4 are ADC1_CH3/CH4
 * directly. Worth a datasheet double-check like every mapping in this
 * section, but this one is standard/well-documented, not schematic-text
 * dependent. VIKZAR_ADC_UNIT/_ATTEN/_BITWIDTH above are SoC-agnostic
 * ESP-IDF enum names and are reused here unmodified — both boards use
 * the same 12-bit, full-range ADC configuration. */
#define VIKZAR_PIN_EMG_QUADS      3  /* ADC1_CH3, BioAmp Candy #1 */
#define VIKZAR_PIN_EMG_HAMS       4  /* ADC1_CH4, BioAmp Candy #2 */

/* --------------------------------------------------------------------- */
/* Device identity — compile-time selected, see main/Kconfig.projbuild.  */
/* --------------------------------------------------------------------- */

typedef enum {
    VIKZAR_ROLE_SMART_POD = 0,
    VIKZAR_ROLE_EMG_BAND = 1,
} vikzar_device_role_t;

typedef enum {
    VIKZAR_LATERALITY_LEFT = 0,
    VIKZAR_LATERALITY_RIGHT = 1,
} vikzar_laterality_t;

vikzar_device_role_t vikzar_config_device_role(void);
vikzar_laterality_t vikzar_config_laterality(void);

/** Maps role+laterality to the VDPP header's device_identifier field. */
vdpp_device_identifier_t vikzar_config_vdpp_device_identifier(void);

/** Build-configured default mount_location (VDPP header field). */
vdpp_mount_location_t vikzar_config_default_mount_location(void);

/**
 * BLE advertised local name prefix, e.g. "VKZ-POD-L" or "VKZ-EMG-R"
 * (11_PRODUCTION_BLE_GATT_SPECIFICATION.md section 3.1). The caller
 * appends "-XXXX" (last 4 hex chars of the BLE MAC).
 */
const char *vikzar_config_ble_device_name_prefix(void);

/** Model Number string for the Device Information Service (0x2A24). */
const char *vikzar_config_dis_model_number(void);

/**
 * Task_SensorSample's periodic sampling interval, in microseconds:
 * VIKZAR_SAMPLE_INTERVAL_US (100 Hz) for Smart Pod,
 * VIKZAR_EMG_SAMPLE_INTERVAL_US (500 Hz) for EMG Band. See
 * task_sensor_sample.c.
 */
uint32_t vikzar_config_sample_interval_us(void);

/**
 * Task_BLEService's stream-characteristic batch size, in complete VDPP
 * packets per BLE NOTIFY: VIKZAR_SMART_POD_STREAM_BATCH_SIZE (1 — its
 * existing, unbatched behavior) for Smart Pod,
 * VIKZAR_EMG_STREAM_BATCH_SIZE (5) for EMG Band. See task_ble_service.c
 * and VIKZAR_EMG_STREAM_BATCH_SIZE's own comment above for why.
 */
size_t vikzar_config_stream_batch_size(void);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_CONFIG_H */
