/**
 * ESP-IDF I2C glue for MAX17048 — see max17048_i2c.h.
 */

#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "max17048_i2c.h"
#include "max17048_regs.h"
#include "vikzar_config.h"
#include "vikzar_log.h"

#define MAX17048_I2C_CLOCK_HZ    100000 /* 100 kHz standard mode; MAX17048 */
                                         /* supports up to 400 kHz fast mode */
                                         /* per datasheet, 100 kHz chosen for */
                                         /* initial bring-up margin, same */
                                         /* conservative-first-then-raise */
                                         /* approach as BMI270's SPI clock */
#define MAX17048_I2C_TIMEOUT_MS  100

/* Write transactions here are always a 1-byte register address followed
 * by at most a 2-byte (16-bit register) payload — 3 bytes covers every
 * call this driver actually makes, with a little headroom. */
#define MAX17048_I2C_WRITE_BUF_MAX 8

static bool s_bus_initialized;

static bool max17048_i2c_read(void *ctx, uint8_t reg, uint8_t *out_data, size_t len) {
    (void)ctx;

    esp_err_t err = i2c_master_write_read_device(
        VIKZAR_I2C_PORT, MAX17048_I2C_ADDRESS, &reg, 1, out_data, len,
        pdMS_TO_TICKS(MAX17048_I2C_TIMEOUT_MS));
    if (err != ESP_OK) {
        VIKZAR_LOGW("vikzar.max17048.i2c", "I2C read failed, reg=0x%02x err=%d", reg, err);
        return false;
    }
    return true;
}

static bool max17048_i2c_write(void *ctx, uint8_t reg, const uint8_t *data, size_t len) {
    (void)ctx;

    if ((1 + len) > MAX17048_I2C_WRITE_BUF_MAX) {
        return false;
    }

    uint8_t buf[MAX17048_I2C_WRITE_BUF_MAX];
    buf[0] = reg;
    memcpy(&buf[1], data, len);

    esp_err_t err = i2c_master_write_to_device(VIKZAR_I2C_PORT, MAX17048_I2C_ADDRESS, buf,
                                                1 + len, pdMS_TO_TICKS(MAX17048_I2C_TIMEOUT_MS));
    if (err != ESP_OK) {
        VIKZAR_LOGW("vikzar.max17048.i2c", "I2C write failed, reg=0x%02x err=%d", reg, err);
        return false;
    }
    return true;
}

static void max17048_i2c_delay_us(void *ctx, uint32_t microseconds) {
    (void)ctx;
    /* Same caveat as bmi270_spi.c's delay_us: a blocking busy-wait, not
     * a scheduler yield. Acceptable here since the only delay this
     * driver issues is a short (2 ms) retry backoff, not a long
     * power-up settle wait — max17048_init() deliberately does not add
     * one; see max17048.h's file header on why an unconfirmed settle
     * time wasn't hardcoded. */
    esp_rom_delay_us(microseconds);
}

bool max17048_i2c_bus_init(max17048_bus_if_t *out_bus) {
    if (out_bus == NULL) {
        return false;
    }

    if (!s_bus_initialized) {
        /* External SDA/SCL pull-up resistors are confirmed present on
         * the revised PCB (per the PCB designer, superseding this
         * driver's earlier "enable internal as a fallback" assumption
         * from when the original schematic's pull-up situation wasn't
         * clearly readable). Internal pull-ups are disabled here
         * accordingly — stacking internal + external pull-ups is
         * electrically harmless but no longer the correct/intended
         * configuration now that the real answer is known. */
        i2c_config_t conf = {
            .mode = I2C_MODE_MASTER,
            .sda_io_num = VIKZAR_PIN_I2C_SDA,
            .scl_io_num = VIKZAR_PIN_I2C_SCL,
            .sda_pullup_en = GPIO_PULLUP_DISABLE,
            .scl_pullup_en = GPIO_PULLUP_DISABLE,
            .master.clk_speed = MAX17048_I2C_CLOCK_HZ,
        };

        esp_err_t err = i2c_param_config(VIKZAR_I2C_PORT, &conf);
        if (err != ESP_OK) {
            VIKZAR_LOGE("vikzar.max17048.i2c", "i2c_param_config failed, err=%d", err);
            return false;
        }

        err = i2c_driver_install(VIKZAR_I2C_PORT, conf.mode, 0, 0, 0);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE /* already installed */) {
            VIKZAR_LOGE("vikzar.max17048.i2c", "i2c_driver_install failed, err=%d", err);
            return false;
        }

        s_bus_initialized = true;
    }

    out_bus->read = max17048_i2c_read;
    out_bus->write = max17048_i2c_write;
    out_bus->delay_us = max17048_i2c_delay_us;
    out_bus->ctx = NULL;

    return true;
}
