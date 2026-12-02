/**
 * MAX17048 fuel gauge driver — public API.
 *
 * Scope (Phase 4 of docs/FINAL_IMPLEMENTATION_ROADMAP.md, this
 * component): I2C initialization, reading battery voltage/state-of-
 * charge/charge-rate, and deriving a simple charge-state classification
 * from that data — plus retry-wrapped, robust error handling for all of
 * it. Deliberately does NOT implement: STATUS register alert-cause
 * decoding (see max17048_regs.h for why), a soft-reset command, or
 * automatic quick-start-on-init (see max17048_quick_start() below) —
 * each of those needed a confidence level in an exact register value
 * this driver's author didn't have, and per this phase's instructions,
 * an unconfirmed guess was not an acceptable substitute for scoping it
 * out and saying so.
 *
 * Also explicitly out of scope: TP4056's CHRG/STDBY charge-controller
 * status pins. Those are a *different* chip's GPIO-level status signals,
 * not anything MAX17048 exposes over I2C — "charge state" in this
 * driver's read functions means MAX17048's own CRATE-derived
 * classification (see max17048_charge_state_t), not TP4056's hardware
 * charge indicator. A TP4056-status reader, if ever needed, is a
 * separate, small driver, not part of this component.
 *
 * Architecture: mirrors components/bmi270 exactly. `max17048_core.c` is
 * pure ISO C99 depending only on the `max17048_bus_if_t` function-
 * pointer interface below (same shape as bmi270_bus_if_t, adapted for
 * I2C's register-address + burst read/write semantics rather than SPI's
 * dummy-byte protocol) — host-testable with a mock bus (see
 * tools/host_tests/test_max17048_core.c), same pattern as vdpp,
 * vikzar_state_machine, and bmi270_core. Only `max17048_i2c.c` (ESP-IDF
 * i2c_master glue) needs real hardware/toolchain to verify.
 */

#ifndef VIKZAR_MAX17048_H
#define VIKZAR_MAX17048_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------- */
/* Bus abstraction                                                        */
/* --------------------------------------------------------------------- */

/**
 * Reads a 16-bit MAX17048 register (`len` is always 2 in practice, but
 * kept general for symmetry with bmi270_bus_if_t and in case a future
 * caller ever needs a raw multi-byte read). Data is returned exactly as
 * received on the wire (MSB-first, per MAX17048's register convention —
 * byte-order interpretation happens in max17048_core.c, not here).
 * Returns true on success.
 */
typedef bool (*max17048_bus_read_fn_t)(void *ctx, uint8_t reg, uint8_t *out_data,
                                        size_t len);

/** Writes `len` bytes to register `reg`. Returns true on success. */
typedef bool (*max17048_bus_write_fn_t)(void *ctx, uint8_t reg, const uint8_t *data,
                                         size_t len);

typedef void (*max17048_bus_delay_us_fn_t)(void *ctx, uint32_t microseconds);

typedef struct {
    max17048_bus_read_fn_t read;
    max17048_bus_write_fn_t write;
    max17048_bus_delay_us_fn_t delay_us;
    void *ctx;
} max17048_bus_if_t;

/* --------------------------------------------------------------------- */
/* Status codes                                                          */
/* --------------------------------------------------------------------- */

typedef enum {
    MAX17048_OK = 0,
    MAX17048_ERR_BUS_IO,             /* retries exhausted on a read/write */
    MAX17048_ERR_DEVICE_NOT_RESPONDING, /* VERSION read as 0x0000 or 0xFFFF —
                                          * classic "nothing on the bus" pattern,
                                          * not a wrong-chip-revision guess */
    MAX17048_ERR_INVALID_ARGUMENT,
    MAX17048_ERR_NOT_INITIALIZED,
} max17048_status_t;

/* --------------------------------------------------------------------- */
/* Driver handle                                                         */
/* --------------------------------------------------------------------- */

typedef struct {
    max17048_bus_if_t bus;
    bool initialized;
} max17048_dev_t;

/**
 * Charge-state classification derived from MAX17048's own CRATE
 * register — NOT from TP4056's CHRG/STDBY pins (see file header). The
 * +-0.5 %/hr threshold below is this driver's own reasonable choice, not
 * a Maxim-specified constant — documented as such rather than presented
 * as a datasheet value it isn't.
 */
typedef enum {
    MAX17048_CHARGE_STATE_DISCHARGING = 0,
    MAX17048_CHARGE_STATE_CHARGING,
    MAX17048_CHARGE_STATE_IDLE_OR_FULL, /* |rate| below the classification threshold */
} max17048_charge_state_t;

#define MAX17048_CHARGE_STATE_THRESHOLD_PERCENT_PER_HR 0.5

typedef struct {
    float voltage_v;
    float percent_soc;
    float charge_rate_percent_per_hr;
    max17048_charge_state_t charge_state;
} max17048_battery_state_t;

/**
 * Initializes `dev` with the given bus interface and confirms a device
 * is actually present (VERSION register loose sanity check — see
 * max17048_regs.h and this driver's file header for why it's loose
 * rather than an exact-value match). Does NOT trigger quick-start and
 * does NOT reset any configuration — MAX17048 is self-configuring at
 * power-on by design; this driver relies on its power-on-reset defaults
 * (including the default ~4% empty-alert threshold) rather than
 * reprogramming CONFIG, since this phase's scope is reading battery
 * state, not defining a custom alert-threshold policy.
 *
 * Blocking; performs one bus transaction (plus retries on transient
 * failure). Call from task context, not an ISR.
 */
max17048_status_t max17048_init(max17048_dev_t *dev, const max17048_bus_if_t *bus);

/** Reads VCELL and converts to volts (see max17048_regs.h for the LSB spec). */
max17048_status_t max17048_read_voltage(max17048_dev_t *dev, float *out_volts);

/** Reads SOC and converts to a 0-100(ish) percent value. */
max17048_status_t max17048_read_soc_percent(max17048_dev_t *dev, float *out_percent);

/** Reads CRATE and converts to signed %/hr (positive = charging). */
max17048_status_t max17048_read_charge_rate(max17048_dev_t *dev, float *out_percent_per_hr);

/**
 * Convenience: reads VCELL, SOC, and CRATE in one call and populates the
 * derived charge_state classification. If any individual register read
 * fails after retries, returns that failure's status immediately
 * (partial results in `out` should not be trusted on non-OK return).
 */
max17048_status_t max17048_read_battery_state(max17048_dev_t *dev,
                                               max17048_battery_state_t *out);

/**
 * Reads CONFIG and returns whether its ALRT bit is set — i.e. whether
 * *any* alert condition has fired, without decoding which one (see
 * max17048_regs.h / this file's header comment for why the cause isn't
 * decoded).
 */
max17048_status_t max17048_alert_is_active(max17048_dev_t *dev, bool *out_active);

/**
 * Clears CONFIG's ALRT bit (read-modify-write). Call after handling an
 * alert; the IC will re-assert it if the condition persists or recurs.
 */
max17048_status_t max17048_clear_alert(max17048_dev_t *dev);

/**
 * Triggers a quick-start via MAX17048_MODE_QUICK_START (the I2C
 * equivalent of pulsing the physical QSTRT pin — used here instead
 * since this board's QSTRT wiring couldn't be confirmed from the
 * schematic, see vikzar_config.h). Forces the gauge to assume the cell
 * is at rest and recompute SOC from the current voltage alone, which is
 * only appropriate immediately after a genuine power-on with a relaxed
 * cell — calling it while the cell is under active load can produce a
 * momentarily inaccurate reading. This is why it's an explicit,
 * separate call rather than something max17048_init() does
 * automatically: *when* it's correct to call is a system-level decision
 * (e.g. "only after detecting a true cold power-on") this driver
 * doesn't make on the caller's behalf.
 */
max17048_status_t max17048_quick_start(max17048_dev_t *dev);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_MAX17048_H */
