/**
 * BMI270 register map (subset actually used by this driver: reset,
 * config-file upload, power/accel/gyro configuration, and raw data
 * registers — not the advanced feature-engine registers for step
 * counting/gesture detection/etc., which this application doesn't use).
 *
 * Addresses and bitfield values are per the public Bosch Sensortec
 * BMI270 register map, as consistently reproduced across Bosch's
 * datasheet and their published open-source BMI270-Sensor-API reference
 * driver. They were not re-derived from a live datasheet in this
 * environment — cross-check against the exact datasheet revision in use
 * before first real hardware bring-up (Phase 1 in
 * docs/FINAL_IMPLEMENTATION_ROADMAP.md), same disclosure standard as the
 * rest of this repo's ESP-IDF/NimBLE-facing code.
 *
 * Pure ISO C99, no ESP-IDF dependency.
 */

#ifndef VIKZAR_BMI270_REGS_H
#define VIKZAR_BMI270_REGS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Register addresses                                                    */
/* --------------------------------------------------------------------- */

#define BMI270_REG_CHIP_ID          0x00
#define BMI270_REG_ERR_REG          0x02
#define BMI270_REG_STATUS           0x03

/* Raw data: 12 contiguous bytes, accel X/Y/Z then gyro X/Y/Z, each
 * little-endian int16 (LSB register first). One burst read from
 * ACC_X_7_0 covers all six channels. */
#define BMI270_REG_ACC_X_7_0        0x0C
#define BMI270_REG_DATA_BURST_LEN   12

#define BMI270_REG_INTERNAL_STATUS  0x21

#define BMI270_REG_ACC_CONF         0x40
#define BMI270_REG_ACC_RANGE        0x41
#define BMI270_REG_GYR_CONF         0x42
#define BMI270_REG_GYR_RANGE        0x43

#define BMI270_REG_INT1_IO_CTRL     0x53
#define BMI270_REG_INT2_IO_CTRL     0x54
#define BMI270_REG_INT_MAP_DATA     0x58

#define BMI270_REG_INIT_CTRL        0x59
#define BMI270_REG_INIT_ADDR_0      0x5B
#define BMI270_REG_INIT_ADDR_1      0x5C
#define BMI270_REG_INIT_DATA        0x5E

#define BMI270_REG_PWR_CONF         0x7C
#define BMI270_REG_PWR_CTRL         0x7D
#define BMI270_REG_CMD              0x7E

/* --------------------------------------------------------------------- */
/* Values / bitfields                                                    */
/* --------------------------------------------------------------------- */

#define BMI270_CHIP_ID_VALUE        0x24

#define BMI270_CMD_SOFT_RESET       0xB6

/* PWR_CTRL bits */
#define BMI270_PWR_CTRL_AUX_EN      (1u << 0)
#define BMI270_PWR_CTRL_GYR_EN      (1u << 1)
#define BMI270_PWR_CTRL_ACC_EN      (1u << 2)
#define BMI270_PWR_CTRL_TEMP_EN     (1u << 3)

/* PWR_CONF bit 0: advanced power save. Must be disabled before the
 * config-file upload sequence. */
#define BMI270_PWR_CONF_ADV_POWER_SAVE (1u << 0)

/* INTERNAL_STATUS message field (bits 3:0): 0x01 = "initialization OK". */
#define BMI270_INTERNAL_STATUS_INIT_OK 0x01
#define BMI270_INTERNAL_STATUS_MSG_MASK 0x0F

/* ACC_RANGE values (2 bits). VDPP_v1.0.md's Smart Pod payload spec
 * (accel +-16g, 1 LSB = 0.000488g) requires BMI270_ACC_RANGE_16G. */
#define BMI270_ACC_RANGE_2G  0x00
#define BMI270_ACC_RANGE_4G  0x01
#define BMI270_ACC_RANGE_8G  0x02
#define BMI270_ACC_RANGE_16G 0x03

/* GYR_RANGE values (3 bits, low nibble). VDPP_v1.0.md's gyro spec
 * (+-2000 deg/s, 1 LSB = 0.061 deg/s) requires BMI270_GYR_RANGE_2000DPS. */
#define BMI270_GYR_RANGE_2000DPS 0x00
#define BMI270_GYR_RANGE_1000DPS 0x01
#define BMI270_GYR_RANGE_500DPS  0x02
#define BMI270_GYR_RANGE_250DPS  0x03
#define BMI270_GYR_RANGE_125DPS  0x04

/* ACC_CONF / GYR_CONF odr field (low nibble). 100 Hz is the nearest
 * standard BMI270 ODR step at/above this firmware's base 100 Hz sensor
 * task cadence (components/vikzar_config's VIKZAR_SAMPLE_RATE_HZ);
 * exact register value per Bosch's odr encoding table. */
#define BMI270_ODR_100HZ 0x08
#define BMI270_ODR_200HZ 0x09

/* Bandwidth-parameter ("normal" filter mode, value 2): ACC_CONF's bwp
 * field is 3 bits (6:4), GYR_CONF's is 2 bits (5:4) — this asymmetry is
 * real (accel has more filter-mode options than gyro on this part), but
 * the encoded value used here (2 = "normal") fits either field width
 * without setting bit 6, so the same numeric constant is correct for
 * both and doesn't collide with GYR_CONF's separate bit-6 noise_perf
 * field below. */
#define BMI270_ACC_BWP_NORMAL (0x02u << 4)
#define BMI270_GYR_BWP_NORMAL (0x02u << 4)

/* GYR_CONF noise/filter performance bits (7:6): "performance" mode
 * (both set) rather than power-optimized, appropriate for a
 * continuously-connected, mains-adjacent-charging wearable rather than a
 * coin-cell device optimizing for years of battery life. */
#define BMI270_GYR_NOISE_PERF_HIGH  (1u << 6)
#define BMI270_GYR_FILTER_PERF_HIGH (1u << 7)
#define BMI270_ACC_FILTER_PERF_HIGH (1u << 7)

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BMI270_REGS_H */
