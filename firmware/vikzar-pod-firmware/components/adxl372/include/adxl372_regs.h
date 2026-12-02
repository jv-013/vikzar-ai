/**
 * ADXL372 register map (subset used by this driver: identification,
 * X/Y/Z data, power/timing configuration, INT1 mapping, and self-test —
 * not the activity/inactivity threshold-detection engine or the
 * MaxPeak/offset-trim registers, all unused by this application).
 *
 * *** CONFIDENCE DISCLOSURE — read before hardware bring-up ***
 * ADXL372 is a far less commonly cross-referenced part than BMI270 (a
 * specialized high-g shock sensor vs. a near-ubiquitous general-purpose
 * IMU) — this driver's author has meaningfully lower confidence in the
 * exact register map/bitfields here than in bmi270_regs.h's equivalent,
 * and says so per-field below rather than presenting uniform confidence
 * that isn't warranted. The single highest-risk item is NOT a register
 * value at all — it's the SPI command-byte framing in adxl372_core.c
 * (address bit position / R/W bit position), since ADXL372 is believed
 * to use a different convention than BMI270 (Analog Devices' [7-bit
 * addr][R/W in bit0] style vs. Bosch's [R/W in bit7][7-bit addr] style)
 * — get that wrong and NOTHING on this chip communicates, which is at
 * least a loud, obvious failure rather than a silent one. Verify SPI
 * framing and the DEVID_AD/DEVID_MST/PARTID identification (the values
 * this driver's author has the HIGHEST confidence in, being literally
 * the chip's documented self-identification constants) before trusting
 * anything else here.
 */

#ifndef VIKZAR_ADXL372_REGS_H
#define VIKZAR_ADXL372_REGS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Identification — highest confidence: these are the chip's own         */
/* documented self-ID constants, consistently reproduced wherever         */
/* ADXL372 is referenced.                                                 */
/* --------------------------------------------------------------------- */

#define ADXL372_REG_DEVID_AD   0x00
#define ADXL372_REG_DEVID_MST  0x01
#define ADXL372_REG_PARTID     0x02
#define ADXL372_REG_REVID      0x03

#define ADXL372_DEVID_AD_VALUE  0xAD
#define ADXL372_DEVID_MST_VALUE 0x1D
#define ADXL372_PARTID_VALUE    0xFA

/* --------------------------------------------------------------------- */
/* Status / data — moderate-to-high confidence on addresses; the 12-bit  */
/* left-justified-in-16-bit packing format is the part this driver's     */
/* author is most sure of structurally (a common ADI high-resolution     */
/* MEMS convention), though the exact bit boundary is worth confirming.  */
/* --------------------------------------------------------------------- */

#define ADXL372_REG_STATUS         0x04
#define ADXL372_REG_STATUS2        0x05
#define ADXL372_REG_FIFO_ENTRIES2  0x06
#define ADXL372_REG_FIFO_ENTRIES   0x07

/* X/Y/Z data: 6 contiguous bytes, one burst read. Each axis is a 12-bit
 * two's-complement value packed as [DATA_H: 8 bits][DATA_L: upper 4
 * bits used, lower 4 reserved] -> raw12 = (DATA_H << 4) | (DATA_L >> 4),
 * then sign-extend bit 11. Big-endian byte order (H before L), unlike
 * BMI270's little-endian 16-bit registers — easy to get backwards if
 * this code is ever used as a template for another part. */
#define ADXL372_REG_XDATA_H  0x08
#define ADXL372_REG_XDATA_L  0x09
#define ADXL372_REG_YDATA_H  0x0A
#define ADXL372_REG_YDATA_L  0x0B
#define ADXL372_REG_ZDATA_H  0x0C
#define ADXL372_REG_ZDATA_L  0x0D
#define ADXL372_REG_DATA_BURST_LEN 6

/* --------------------------------------------------------------------- */
/* Configuration — lower confidence on exact bit positions within each   */
/* register; addresses are believed correct (consistent with the         */
/* register map's general ordering), bitfield meanings less so.          */
/* --------------------------------------------------------------------- */

#define ADXL372_REG_INT1_MAP  0x3B
#define ADXL372_REG_INT2_MAP  0x3C
#define ADXL372_REG_TIMING    0x3D
#define ADXL372_REG_MEASURE   0x3E
#define ADXL372_REG_POWER_CTL 0x3F

/* SELF_TEST — LOWEST confidence register in this file: believed to
 * exist around this address with a single ST enable bit, but this
 * driver's author could not confirm it with the same certainty as
 * everything above. See adxl372.h's adxl372_set_self_test() doc comment
 * for how this uncertainty is handled (mechanism implemented, pass/fail
 * threshold deliberately NOT invented). */
#define ADXL372_REG_SELF_TEST 0x40
#define ADXL372_SELF_TEST_ST_BIT (1u << 0)

/* POWER_CTL bits[1:0]: MODE. Config registers (TIMING, etc.) are
 * believed to require STANDBY mode to change safely — a common MEMS
 * accelerometer requirement this driver follows defensively even though
 * the exact datasheet wording wasn't available to confirm verbatim. */
#define ADXL372_MODE_STANDBY  0x00
#define ADXL372_MODE_MEASURE  0x03 /* "full bandwidth measurement mode" */

/* TIMING bits[7:5]: ODR. This driver configures 1600 Hz — its own
 * engineering choice (not a datasheet-mandated value), documented in
 * adxl372_core.c where it's applied, not asserted here as a spec value. */
#define ADXL372_ODR_400HZ  (0x00u << 5)
#define ADXL372_ODR_800HZ  (0x01u << 5)
#define ADXL372_ODR_1600HZ (0x02u << 5)
#define ADXL372_ODR_3200HZ (0x03u << 5)
#define ADXL372_ODR_6400HZ (0x04u << 5)

/* INT1_MAP / INT2_MAP: believed bit0 = DATA_RDY (assert on new sample
 * ready) — a common convention, but the exact bit position within this
 * specific register is one of the lower-confidence items in this file. */
#define ADXL372_INT_MAP_DATA_RDY (1u << 0)

/* Full-scale range is NOT a configurable field in this driver: ADXL372
 * is understood to be a fixed single-range (+-200g) part with no
 * range-select register, unlike BMI270's ACC_RANGE. If that
 * understanding is wrong, this is the first thing to revisit. */

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_ADXL372_REGS_H */
