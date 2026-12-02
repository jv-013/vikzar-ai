/**
 * ESP-IDF ADC bus implementation of bioamp_candy_bus_if_t
 * (bioamp_candy.h), using esp_adc/adc_oneshot.h and the GPIO/
 * attenuation/bitwidth assignments from vikzar_config.h — mirrors
 * components/fsr/include/fsr_adc.h exactly, same adc_oneshot.h choice
 * over the legacy driver/adc.h API for the same ESP-IDF v5.x migration
 * reasons.
 *
 * Not host-testable (depends on ESP-IDF's esp_adc/adc_oneshot.h) — the
 * portable range-validation/retry logic this binds to lives in
 * components/bioamp_candy/src/bioamp_candy_core.c instead, which is
 * host-tested. Not compiled/verified against a real ESP-IDF toolchain
 * in this environment (no ESP-IDF toolchain installed here), same
 * disclosure as every other ESP-IDF-facing file in this repo — and
 * targets ESP32-C3 specifically (this EMG Band firmware's MCU, per the
 * VIKZAR Hardware Summary), unlike the Smart Pod firmware's ESP32-S3
 * target, so it has never shared a build with fsr_adc.c even though the
 * two are structurally identical.
 */

#ifndef VIKZAR_BIOAMP_CANDY_ADC_H
#define VIKZAR_BIOAMP_CANDY_ADC_H

#include <stdbool.h>

#include "bioamp_candy.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initializes ADC1 (VIKZAR_ADC_UNIT) and configures both EMG channels
 * (VIKZAR_PIN_EMG_QUADS/VIKZAR_PIN_EMG_HAMS, i.e. ADC1_CH3/CH4 on
 * ESP32-C3) with VIKZAR_ADC_ATTEN / VIKZAR_ADC_BITWIDTH. Populates
 * `out_bus` with a working read_raw/delay_us pair. Returns false on any
 * ESP-IDF driver error.
 *
 * Call once at startup, before bioamp_candy_init(). Not safe to call
 * concurrently from multiple tasks.
 */
bool bioamp_candy_adc_bus_init(bioamp_candy_bus_if_t *out_bus);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_BIOAMP_CANDY_ADC_H */
