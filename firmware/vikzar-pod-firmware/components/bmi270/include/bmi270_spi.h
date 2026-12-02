/**
 * ESP-IDF SPI bus implementation of bmi270_bus_if_t (bmi270.h), using
 * the shared SPI2_HOST bus and GPIO assignments from vikzar_config.h
 * (source of truth: the production PCB schematic, PCB.sch — see that
 * header and this repo's README).
 *
 * Not host-testable (depends on ESP-IDF's driver/spi_master.h) — the
 * portable init/read/scale logic this binds to lives in
 * components/bmi270/src/bmi270_core.c instead, which is host-tested.
 * Not compiled/verified against a real ESP-IDF toolchain in this
 * environment, same disclosure as the rest of this repo's ESP-IDF-facing
 * code.
 */

#ifndef VIKZAR_BMI270_SPI_H
#define VIKZAR_BMI270_SPI_H

#include <stdbool.h>

#include "bmi270.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initializes the shared SPI2_HOST bus (idempotent — safe to call once
 * even though ADXL372, a future phase, will share this same bus with
 * its own chip-select) and adds the BMI270 device on
 * VIKZAR_PIN_BMI270_CS. Populates `out_bus` with working read/write/
 * delay_us callbacks bound to that device. Returns false on any
 * ESP-IDF driver error.
 *
 * Call once at startup, before bmi270_init(). Not safe to call
 * concurrently from multiple tasks.
 */
bool bmi270_spi_bus_init(bmi270_bus_if_t *out_bus);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BMI270_SPI_H */
