/**
 * ESP-IDF ADC glue for the BioAmp Candy driver — see bioamp_candy_adc.h.
 */

#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "bioamp_candy_adc.h"
#include "vikzar_config.h"
#include "vikzar_log.h"

static adc_oneshot_unit_handle_t s_adc_handle;
static bool s_bus_initialized;

/* GPIO3/GPIO4 -> ADC1_CH3/CH4, index-matched to bioamp_candy_channel_t
 * (BIOAMP_CANDY_CHANNEL_QUADRICEPS=0, _HAMSTRINGS=1). ESP32-C3's ADC1
 * maps channels 0-4 directly onto GPIO0-GPIO4 (a fixed 1:1 silicon
 * mapping per Espressif's ESP32-C3 technical reference manual, unlike
 * ESP32-S3's offset-by-one ADC1 mapping that components/fsr's own
 * comment already flags) — so GPIO3 is ADC1_CH3 and GPIO4 is ADC1_CH4
 * directly. Worth a datasheet double-check like every pin mapping in
 * this repo, but this particular one is standard/well-documented, the
 * same confidence level components/fsr's own S3 mapping comment
 * describes for its GPIO4/5/6 -> CH3/4/5 mapping. */
static const adc_channel_t s_bioamp_candy_adc_channels[BIOAMP_CANDY_NUM_CHANNELS] = {
    ADC_CHANNEL_3, /* VIKZAR_PIN_EMG_QUADS (GPIO3) */
    ADC_CHANNEL_4, /* VIKZAR_PIN_EMG_HAMS (GPIO4) */
};

static bool bioamp_candy_adc_read_raw(void *ctx, uint8_t channel, int *out_raw) {
    (void)ctx;

    if (channel >= BIOAMP_CANDY_NUM_CHANNELS) {
        return false;
    }

    esp_err_t err =
        adc_oneshot_read(s_adc_handle, s_bioamp_candy_adc_channels[channel], out_raw);
    if (err != ESP_OK) {
        VIKZAR_LOGW("vikzar.bioamp_candy.adc", "ADC read failed, channel=%u err=%d", channel,
                    err);
        return false;
    }
    return true;
}

static void bioamp_candy_adc_delay_us(void *ctx, uint32_t microseconds) {
    (void)ctx;
    /* Same caveat as every other driver's delay_us in this repo: a
     * blocking busy-wait. Only used here for the short retry backoff on
     * a failed single-shot read (bioamp_candy_core.c) — kept
     * deliberately short (50us) to preserve this driver's 2ms/500Hz
     * sampling budget. */
    esp_rom_delay_us(microseconds);
}

bool bioamp_candy_adc_bus_init(bioamp_candy_bus_if_t *out_bus) {
    if (out_bus == NULL) {
        return false;
    }

    if (!s_bus_initialized) {
        adc_oneshot_unit_init_cfg_t unit_cfg = {
            .unit_id = VIKZAR_ADC_UNIT,
        };
        esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc_handle);
        if (err != ESP_OK) {
            VIKZAR_LOGE("vikzar.bioamp_candy.adc", "adc_oneshot_new_unit failed, err=%d", err);
            return false;
        }

        adc_oneshot_chan_cfg_t chan_cfg = {
            .atten = VIKZAR_ADC_ATTEN,
            .bitwidth = VIKZAR_ADC_BITWIDTH,
        };

        for (int i = 0; i < BIOAMP_CANDY_NUM_CHANNELS; i++) {
            err = adc_oneshot_config_channel(s_adc_handle, s_bioamp_candy_adc_channels[i],
                                              &chan_cfg);
            if (err != ESP_OK) {
                VIKZAR_LOGE("vikzar.bioamp_candy.adc",
                            "adc_oneshot_config_channel failed, channel=%d err=%d", i, err);
                return false;
            }
        }

        s_bus_initialized = true;
    }

    out_bus->read_raw = bioamp_candy_adc_read_raw;
    out_bus->delay_us = bioamp_candy_adc_delay_us;
    out_bus->ctx = NULL;

    return true;
}
