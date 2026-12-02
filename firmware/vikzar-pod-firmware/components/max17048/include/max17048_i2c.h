/**
 * ESP-IDF I2C bus implementation of max17048_bus_if_t (max17048.h),
 * using the I2C port and GPIO assignments from vikzar_config.h (source
 * of truth: the production PCB schematic, PCB.sch).
 *
 * Not host-testable (depends on ESP-IDF's driver/i2c.h) — the portable
 * init/read/scale logic this binds to lives in
 * components/max17048/src/max17048_core.c instead, which is host-tested.
 * Not compiled/verified against a real ESP-IDF toolchain in this
 * environment, same disclosure as components/bmi270/include/bmi270_spi.h.
 *
 * Uses ESP-IDF's legacy `driver/i2c.h` API (i2c_driver_install /
 * i2c_master_write_read_device) rather than the newer i2c_master.h API
 * introduced in later ESP-IDF v5.x releases — deliberately, since this
 * project's sdkconfig.defaults doesn't pin an exact v5.x point release
 * and the legacy API has been stable across a wider version range.
 * Revisit once the exact toolchain version is fixed.
 */

#ifndef VIKZAR_MAX17048_I2C_H
#define VIKZAR_MAX17048_I2C_H

#include <stdbool.h>

#include "max17048.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initializes the I2C bus (VIKZAR_I2C_PORT, SDA/SCL from vikzar_config.h)
 * and populates `out_bus` with working read/write/delay_us callbacks
 * addressed to MAX17048_I2C_ADDRESS. Returns false on any ESP-IDF driver
 * error.
 *
 * Call once at startup, before max17048_init(). Not safe to call
 * concurrently from multiple tasks. If a future phase adds another I2C
 * device on this same bus, this function's bus-install step (as opposed
 * to the device-address binding) would need to become shared/idempotent
 * the same way bmi270_spi_bus_init() already handles SPI bus sharing
 * with ADXL372 — not needed yet, since MAX17048 is currently the only
 * I2C device on this board (see vikzar_config.h).
 */
bool max17048_i2c_bus_init(max17048_bus_if_t *out_bus);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_MAX17048_I2C_H */
