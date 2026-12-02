/**
 * ESP-IDF SPI glue for ADXL372 — see adxl372_spi.h.
 *
 * Command byte: (register_address << 1) | (read ? 1 : 0) — Analog
 * Devices' [7-bit addr][R/W in bit 0] convention, believed to apply here
 * (see adxl372_spi.h/adxl372_regs.h for the confidence caveat on this
 * specific point). No dummy byte is sent after the command byte (unlike
 * BMI270's SPI protocol, which does need one) — if hardware bring-up
 * shows every read shifted by one byte, a missing/extra dummy byte
 * assumption is the first thing to check.
 */

#include <string.h>

#include "esp_log.h"
#include "esp_rom_sys.h"
#include "driver/spi_master.h"

#include "adxl372_spi.h"
#include "vikzar_config.h"
#include "vikzar_log.h"

#define ADXL372_SPI_CLOCK_HZ (5 * 1000 * 1000) /* 5 MHz conservative first-bring-up */
                                                /* value; raise once signal integrity */
                                                /* is validated on real hardware, same */
                                                /* approach as bmi270_spi.c's clock  */
                                                /* choice */

#define ADXL372_SPI_MAX_TRANSACTION_BYTES 16 /* 1 (cmd) + largest single transaction */
                                              /* this driver performs (6-byte XYZ */
                                              /* burst read) with margin */

static spi_device_handle_t s_adxl372_spi_device;
static bool s_bus_initialized;

static uint8_t build_command_byte(uint8_t reg, bool read) {
    return (uint8_t)((reg << 1) | (read ? 0x01u : 0x00u));
}

static bool adxl372_spi_read(void *ctx, uint8_t reg, uint8_t *out_data, size_t len) {
    (void)ctx;

    if (len == 0 || (1 + len) > ADXL372_SPI_MAX_TRANSACTION_BYTES) {
        return false;
    }

    uint8_t tx_buf[ADXL372_SPI_MAX_TRANSACTION_BYTES] = {0};
    uint8_t rx_buf[ADXL372_SPI_MAX_TRANSACTION_BYTES] = {0};
    size_t total_len = 1 + len;

    tx_buf[0] = build_command_byte(reg, true);

    spi_transaction_t txn = {0};
    txn.length = total_len * 8;
    txn.tx_buffer = tx_buf;
    txn.rx_buffer = rx_buf;

    esp_err_t err = spi_device_polling_transmit(s_adxl372_spi_device, &txn);
    if (err != ESP_OK) {
        VIKZAR_LOGW("vikzar.adxl372.spi", "SPI read failed, reg=0x%02x err=%d", reg, err);
        return false;
    }

    memcpy(out_data, &rx_buf[1], len);
    return true;
}

static bool adxl372_spi_write(void *ctx, uint8_t reg, const uint8_t *data, size_t len) {
    (void)ctx;

    if (len == 0 || (1 + len) > ADXL372_SPI_MAX_TRANSACTION_BYTES) {
        return false;
    }

    uint8_t tx_buf[ADXL372_SPI_MAX_TRANSACTION_BYTES];
    tx_buf[0] = build_command_byte(reg, false);
    memcpy(&tx_buf[1], data, len);

    spi_transaction_t txn = {0};
    txn.length = (1 + len) * 8;
    txn.tx_buffer = tx_buf;
    txn.rx_buffer = NULL;

    esp_err_t err = spi_device_polling_transmit(s_adxl372_spi_device, &txn);
    if (err != ESP_OK) {
        VIKZAR_LOGW("vikzar.adxl372.spi", "SPI write failed, reg=0x%02x err=%d", reg, err);
        return false;
    }
    return true;
}

static void adxl372_spi_delay_us(void *ctx, uint32_t microseconds) {
    (void)ctx;
    /* Same caveat as every other driver's delay_us in this repo: a
     * blocking busy-wait, only used here for retry backoff (1 ms). */
    esp_rom_delay_us(microseconds);
}

bool adxl372_spi_bus_init(adxl372_bus_if_t *out_bus) {
    if (out_bus == NULL) {
        return false;
    }

    if (!s_bus_initialized) {
        spi_bus_config_t bus_cfg = {
            .mosi_io_num = VIKZAR_PIN_SPI_MOSI,
            .miso_io_num = VIKZAR_PIN_SPI_MISO,
            .sclk_io_num = VIKZAR_PIN_SPI_SCK,
            .quadwp_io_num = -1,
            .quadhd_io_num = -1,
            .max_transfer_sz = ADXL372_SPI_MAX_TRANSACTION_BYTES,
        };
        /* ESP_ERR_INVALID_STATE means the bus is already initialized —
         * expected and fine if bmi270_spi_bus_init() (or a future
         * driver on this same shared bus) already ran first. Whichever
         * of these two drivers' bus_init() runs first "owns" the actual
         * spi_bus_initialize() call; both tolerate not being first. */
        esp_err_t err = spi_bus_initialize(VIKZAR_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            VIKZAR_LOGE("vikzar.adxl372.spi", "spi_bus_initialize failed, err=%d", err);
            return false;
        }
        s_bus_initialized = true;
    }

    spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = ADXL372_SPI_CLOCK_HZ,
        .mode = 0, /* believed SPI mode 0 (CPOL=0, CPHA=0); not confirmed
                    * against a datasheet in this environment */
        .spics_io_num = VIKZAR_PIN_ADXL372_CS,
        .queue_size = 1,
    };

    esp_err_t err = spi_bus_add_device(VIKZAR_SPI_HOST, &dev_cfg, &s_adxl372_spi_device);
    if (err != ESP_OK) {
        VIKZAR_LOGE("vikzar.adxl372.spi", "spi_bus_add_device failed, err=%d", err);
        return false;
    }

    out_bus->read = adxl372_spi_read;
    out_bus->write = adxl372_spi_write;
    out_bus->delay_us = adxl372_spi_delay_us;
    out_bus->ctx = NULL;

    return true;
}
