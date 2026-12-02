/**
 * ESP-IDF ADC glue for the FSR driver — see fsr_adc.h.
 */

#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "fsr_adc.h"
#include "vikzar_config.h"
#include "vikzar_log.h"

static adc_oneshot_unit_handle_t s_adc_handle;
static bool s_bus_initialized;

/* GPIO4/5/6 -> ADC1_CH3/CH4/CH5, index-matched to fsr_channel_t
 * (FSR_CHANNEL_1=0 .. FSR_CHANNEL_3=2). See vikzar_config.h for the
 * GPIO-to-channel mapping's confidence level. */
static const adc_channel_t s_fsr_adc_channels[FSR_NUM_CHANNELS] = {
    ADC_CHANNEL_3, /* VIKZAR_PIN_FSR1 (GPIO4) */
    ADC_CHANNEL_4, /* VIKZAR_PIN_FSR2 (GPIO5) */
    ADC_CHANNEL_5, /* VIKZAR_PIN_FSR3 (GPIO6) */
};

static bool fsr_adc_read_raw(void *ctx, uint8_t channel, int *out_raw) {
    (void)ctx;

    if (channel >= FSR_NUM_CHANNELS) {
        return false;
    }

    esp_err_t err =
        adc_oneshot_read(s_adc_handle, s_fsr_adc_channels[channel], out_raw);
    if (err != ESP_OK) {
        VIKZAR_LOGW("vikzar.fsr.adc", "ADC read failed, channel=%u err=%d", channel, err);
        return false;
    }
    return true;
}

static void fsr_adc_delay_us(void *ctx, uint32_t microseconds) {
    (void)ctx;
    /* Same caveat as every other driver's delay_us in this repo: a
     * blocking busy-wait. Only used here for retry backoff (1 ms) on a
     * failed single-shot read, not for inter-oversample timing (no
     * delay is needed between consecutive same-channel oneshot reads —
     * see fsr_core.c). */
    esp_rom_delay_us(microseconds);
}

bool fsr_adc_bus_init(fsr_bus_if_t *out_bus) {
    if (out_bus == NULL) {
        return false;
    }

    if (!s_bus_initialized) {
        adc_oneshot_unit_init_cfg_t unit_cfg = {
            .unit_id = VIKZAR_ADC_UNIT,
        };
        esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc_handle);
        if (err != ESP_OK) {
            VIKZAR_LOGE("vikzar.fsr.adc", "adc_oneshot_new_unit failed, err=%d", err);
            return false;
        }

        adc_oneshot_chan_cfg_t chan_cfg = {
            .atten = VIKZAR_ADC_ATTEN,
            .bitwidth = VIKZAR_ADC_BITWIDTH,
        };

        for (int i = 0; i < FSR_NUM_CHANNELS; i++) {
            err = adc_oneshot_config_channel(s_adc_handle, s_fsr_adc_channels[i], &chan_cfg);
            if (err != ESP_OK) {
                VIKZAR_LOGE("vikzar.fsr.adc",
                            "adc_oneshot_config_channel failed, channel=%d err=%d", i, err);
                return false;
            }
        }

        s_bus_initialized = true;
    }

    out_bus->read_raw = fsr_adc_read_raw;
    out_bus->delay_us = fsr_adc_delay_us;
    out_bus->ctx = NULL;

    return true;
}
