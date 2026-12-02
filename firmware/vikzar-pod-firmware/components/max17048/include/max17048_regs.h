/**
 * MAX17048 register map (subset used by this driver: identity/version,
 * cell voltage, state of charge, charge rate, mode/quick-start, and
 * config/alert-flag — not the full register set, e.g. hibernate-mode
 * threshold tuning registers are omitted as unused by this application).
 *
 * Addresses, scaling factors, and bitfields are per the public Maxim/
 * Analog Devices MAX17048 datasheet, as consistently reproduced across
 * Maxim's own application notes and the numerous open-source MAX1704x
 * driver implementations that cite them. Not re-derived from a live
 * datasheet in this environment — cross-check against the datasheet
 * before first hardware bring-up, same disclosure standard as
 * components/bmi270/include/bmi270_regs.h.
 *
 * One register (STATUS, 0x1A) is deliberately NOT included here: its
 * individual alert-cause bit assignments (SOC change / voltage high /
 * voltage low / voltage reset / reset-indicator) were not something this
 * driver's author could reproduce with confidence. This driver instead
 * uses CONFIG's single ALRT bit (below) — "has any alert condition
 * fired," well-documented and unambiguous — as its alert-detection
 * mechanism, and treats decoding the *cause* of an alert from STATUS as
 * an explicitly out-of-scope future enhancement rather than a guess.
 *
 * Pure ISO C99, no ESP-IDF dependency.
 */

#ifndef VIKZAR_MAX17048_REGS_H
#define VIKZAR_MAX17048_REGS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed 7-bit I2C address — MAX17048 has no ADDR strap/pin, this value
 * is not board-specific. */
#define MAX17048_I2C_ADDRESS 0x36

/* --------------------------------------------------------------------- */
/* Register addresses (all 16-bit, MSB-first on the wire)                */
/* --------------------------------------------------------------------- */

#define MAX17048_REG_VCELL   0x02
#define MAX17048_REG_SOC     0x04
#define MAX17048_REG_MODE    0x06
#define MAX17048_REG_VERSION 0x08
#define MAX17048_REG_CRATE   0x16
#define MAX17048_REG_CONFIG  0x0C

/* --------------------------------------------------------------------- */
/* Scaling factors (datasheet-specified — see file header disclosure)    */
/* --------------------------------------------------------------------- */

/* VCELL: full 16-bit unsigned register, 78.125 uV per LSB (MAX17048's
 * improved resolution vs. the older MAX17043's 1.25 mV/LSB, 12-bit
 * scheme — easy to accidentally confuse the two parts' scaling). */
#define MAX17048_VCELL_VOLTS_PER_LSB 0.000078125

/* SOC: upper byte = integer percent, lower byte = 1/256ths fractional
 * percent. Combined as msb + lsb/256.0. */
#define MAX17048_SOC_LSB_FRACTION (1.0 / 256.0)

/* CRATE: signed 16-bit, 0.208 %/hr per LSB. Positive = charging,
 * negative = discharging (sign convention per datasheet). */
#define MAX17048_CRATE_PERCENT_PER_HR_PER_LSB 0.208

/* --------------------------------------------------------------------- */
/* MODE register                                                         */
/* --------------------------------------------------------------------- */

/* Writing this exact 16-bit value to MODE triggers a quick-start (the
 * I2C-command equivalent of a QSTRT pin pulse) — see max17048.h's
 * max17048_quick_start() doc comment for why this driver uses the
 * command instead of a physical pin. */
#define MAX17048_MODE_QUICK_START 0x4000

/* --------------------------------------------------------------------- */
/* CONFIG register                                                       */
/* --------------------------------------------------------------------- */

/* Bit 5 (0x0020) of the low byte: ALRT — set by the IC when an alert
 * condition has fired (SOC below threshold, voltage high/low, reset).
 * Also directly controls the physical ALRT pin's asserted state. Write
 * 0 to clear once handled. This driver reads/clears only this single
 * flag bit — not the per-cause STATUS register bits (see file header). */
#define MAX17048_CONFIG_ALRT_BIT (1u << 5)

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_MAX17048_REGS_H */
