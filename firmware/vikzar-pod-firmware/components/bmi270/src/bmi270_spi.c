/**
 * ESP-IDF SPI glue for BMI270 — see bmi270_spi.h.
 *
 * BMI270 SPI read protocol: transmit the register address with the MSB
 * set (0x80 | reg), then BMI270 returns one dummy byte before the real
 * data begins — a documented, BMI270-specific quirk (distinct from the
 * ordinary "garbage during the address clock-out" any register-read
 * protocol has). Real data starts at the second byte after the address
 * byte, not the first. Getting this wrong silently offsets every read
 * by one byte, so it's implemented explicitly here rather than assumed
 * away.
 *
 * Write protocol: transmit the register address with the MSB clear
 * (reg & 0x7F) followed by the data bytes — no dummy byte on writes.
 */

#include <string.h>

#include "esp_log.h"
#include "esp_rom_sys.h"
#include "driver/spi_master.h"

#include "bmi270_spi.h"
#include "vikzar_config.h"
#include "vikzar_log.h"

#define BMI270_SPI_CLOCK_HZ (8 * 1000 * 1000) /* 8 MHz; BMI270 max is 10 MHz per */
                                               /* datasheet — see README/vikzar_config.h */
                                               /* disclosure on cross-checking register */
                                               /* map details before hardware bring-up. */

#define BMI270_SPI_READ_DUMMY_BYTES 1
#define BMI270_SPI_MAX_TRANSACTION_BYTES 64 /* 1 (addr) + dummy + largest single */
                                             /* transaction this driver performs */
                                             /* (12-byte burst read) with margin */

static spi_device_handle_t s_bmi270_spi_device;
static bool s_bus_initialized;

static bool bmi270_spi_read(void *ctx, uint8_t reg, uint8_t *out_data, size_t len) {
    (void)ctx;

    if (len == 0 || (1 + BMI270_SPI_READ_DUMMY_BYTES + len) > BMI270_SPI_MAX_TRANSACTION_BYTES) {
        return false;
    }

    uint8_t tx_buf[BMI270_SPI_MAX_TRANSACTION_BYTES] = {0};
    uint8_t rx_buf[BMI270_SPI_MAX_TRANSACTION_BYTES] = {0};
    size_t total_len = 1 + BMI270_SPI_READ_DUMMY_BYTES + len;

    tx_buf[0] = (uint8_t)(reg | 0x80u);

    spi_transaction_t txn = {0};
    txn.length = total_len * 8;
    txn.tx_buffer = tx_buf;
    txn.rx_buffer = rx_buf;

    esp_err_t err = spi_device_polling_transmit(s_bmi270_spi_device, &txn);
    if (err != ESP_OK) {
        VIKZAR_LOGW("vikzar.bmi270.spi", "SPI read failed, reg=0x%02x err=%d", reg, err);
        return false;
    }

    memcpy(out_data, &rx_buf[1 + BMI270_SPI_READ_DUMMY_BYTES], len);
    return true;
}

static bool bmi270_spi_write(void *ctx, uint8_t reg, const uint8_t *data, size_t len) {
    (void)ctx;

    if (len == 0 || (1 + len) > BMI270_SPI_MAX_TRANSACTION_BYTES) {
        return false;
    }

    uint8_t tx_buf[BMI270_SPI_MAX_TRANSACTION_BYTES];
    tx_buf[0] = (uint8_t)(reg & 0x7Fu);
    memcpy(&tx_buf[1], data, len);

    spi_transaction_t txn = {0};
    txn.length = (1 + len) * 8;
    txn.tx_buffer = tx_buf;
    txn.rx_buffer = NULL;

    esp_err_t err = spi_device_polling_transmit(s_bmi270_spi_device, &txn);
    if (err != ESP_OK) {
        VIKZAR_LOGW("vikzar.bmi270.spi", "SPI write failed, reg=0x%02x err=%d", reg, err);
        return false;
    }
    return true;
}

static void bmi270_spi_delay_us(void *ctx, uint32_t microseconds) {
    (void)ctx;
    /* Busy-wait via esp_rom_delay_us would block the whole task for
     * long delays (up to 20 ms during config load) without yielding —
     * acceptable here since bmi270_init() is only ever called once at
     * startup, not from a latency-sensitive hot path, but a future
     * caller on a shared task should be aware this is a blocking call,
     * not a vTaskDelay. */
    esp_rom_delay_us(microseconds);
}

bool bmi270_spi_bus_init(bmi270_bus_if_t *out_bus) {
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
            .max_transfer_sz = BMI270_SPI_MAX_TRANSACTION_BYTES,
        };
        /* SPI_DMA_CH_AUTO lets the driver pick a DMA channel, matching
         * 12_ESP32_FIRMWARE_ARCHITECTURE.md's "SPI/DMA driver" framing —
         * ESP-IDF's spi_master driver uses DMA automatically for
         * transactions on a DMA-enabled bus once configured this way. */
        esp_err_t err = spi_bus_initialize(VIKZAR_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE /* already initialized */) {
            VIKZAR_LOGE("vikzar.bmi270.spi", "spi_bus_initialize failed, err=%d", err);
            return false;
        }
        s_bus_initialized = true;
    }

    spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = BMI270_SPI_CLOCK_HZ,
        .mode = 0, /* BMI270 SPI mode 0 (CPOL=0, CPHA=0) */
        .spics_io_num = VIKZAR_PIN_BMI270_CS,
        .queue_size = 1,
    };

    esp_err_t err = spi_bus_add_device(VIKZAR_SPI_HOST, &dev_cfg, &s_bmi270_spi_device);
    if (err != ESP_OK) {
        VIKZAR_LOGE("vikzar.bmi270.spi", "spi_bus_add_device failed, err=%d", err);
        return false;
    }

    out_bus->read = bmi270_spi_read;
    out_bus->write = bmi270_spi_write;
    out_bus->delay_us = bmi270_spi_delay_us;
    out_bus->ctx = NULL; /* device handle is held in this file's static state */

    return true;
}
