/**
 * ESP-IDF SPI bus implementation of adxl372_bus_if_t (adxl372.h),
 * sharing the same VIKZAR_SPI_HOST/MOSI/SCK/MISO bus already configured
 * for BMI270 (components/bmi270/src/bmi270_spi.c), with ADXL372's own
 * chip-select (VIKZAR_PIN_ADXL372_CS, see vikzar_config.h — source of
 * truth: the production PCB schematic, PCB.sch).
 *
 * Not host-testable (depends on ESP-IDF's driver/spi_master.h) — the
 * portable init/read/scale logic this binds to lives in
 * components/adxl372/src/adxl372_core.c instead, which is host-tested.
 * Not compiled/verified against a real ESP-IDF toolchain in this
 * environment, same disclosure as every other ESP-IDF-facing file in
 * this repo.
 *
 * SPI command-byte framing here is this driver's single largest
 * uncertainty (see adxl372_regs.h) — implemented as [7-bit register
 * address][R/W in bit 0], the Analog Devices convention this driver's
 * author believes applies, as opposed to BMI270's Bosch-style [R/W in
 * bit 7][7-bit address]. If hardware bring-up shows every read
 * off-by-one-bit or nonsensical, this is the first place to check.
 */

#ifndef VIKZAR_ADXL372_SPI_H
#define VIKZAR_ADXL372_SPI_H

#include <stdbool.h>

#include "adxl372.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initializes the shared SPI2_HOST bus (idempotent — tolerates BMI270
 * having already initialized it first, and vice versa; see
 * adxl372_spi.c) and adds the ADXL372 device on
 * VIKZAR_PIN_ADXL372_CS. Populates `out_bus` with working read/write/
 * delay_us callbacks bound to that device. Returns false on any ESP-IDF
 * driver error.
 *
 * Call once at startup, before adxl372_init(). Not safe to call
 * concurrently from multiple tasks.
 */
bool adxl372_spi_bus_init(adxl372_bus_if_t *out_bus);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_ADXL372_SPI_H */
