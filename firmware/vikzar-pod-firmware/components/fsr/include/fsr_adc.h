/**
 * ESP-IDF ADC bus implementation of fsr_bus_if_t (fsr.h), using
 * esp_adc/adc_oneshot.h and the GPIO/attenuation/bitwidth assignments
 * from vikzar_config.h (source of truth: the production PCB schematic,
 * PCB.sch).
 *
 * Uses the newer esp_adc/adc_oneshot.h API rather than the legacy
 * driver/adc.h single-conversion functions — deliberately, unlike this
 * repo's I2C glue (which chose the legacy driver/i2c.h for broader
 * version-range stability): ESP-IDF v5.x's own migration guidance
 * specifically recommends adc_oneshot.h/adc_continuous.h as the current
 * API, with the old driver/adc.h calls deprecated, so there's no
 * equivalent stability argument for staying on the legacy ADC API here.
 *
 * Not host-testable (depends on ESP-IDF's esp_adc/adc_oneshot.h) — the
 * portable oversampling/calibration/clamping logic this binds to lives
 * in components/fsr/src/fsr_core.c instead, which is host-tested. Not
 * compiled/verified against a real ESP-IDF toolchain in this
 * environment, same disclosure as every other ESP-IDF-facing file in
 * this repo.
 */

#ifndef VIKZAR_FSR_ADC_H
#define VIKZAR_FSR_ADC_H

#include <stdbool.h>

#include "fsr.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initializes ADC1 (VIKZAR_ADC_UNIT) and configures all three FSR
 * channels (VIKZAR_PIN_FSR1/2/3, i.e. ADC1_CH3/CH4/CH5) with
 * VIKZAR_ADC_ATTEN / VIKZAR_ADC_BITWIDTH. Populates `out_bus` with a
 * working read_raw/delay_us pair. Returns false on any ESP-IDF driver
 * error.
 *
 * Call once at startup, before fsr_init(). Not safe to call
 * concurrently from multiple tasks.
 */
bool fsr_adc_bus_init(fsr_bus_if_t *out_bus);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_FSR_ADC_H */
