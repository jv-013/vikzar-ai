/**
 * Task_SensorSample — 12_ESP32_FIRMWARE_ARCHITECTURE.md section 3, row 1:
 * "100 Hz (10 ms ISR). Reads IMU via SPI DMA & FSR/EMG via ADC1 DMA.
 * Pushes RawSample struct to xSensorQueue." (EMG Band phase: the actual
 * rate is role-dependent — 100 Hz for Smart Pod, 500 Hz for EMG Band,
 * see vikzar_config_sample_interval_us() — the doc line above predates
 * that distinction existing.)
 *
 * Timing strategy: an esp_timer periodic callback fires every sample
 * interval and gives a binary semaphore; this task blocks on that
 * semaphore and does the actual sensor read in task context. This is a
 * pragmatic middle ground rather than the doc's literal "inside the ISR"
 * phrasing — SPI/ADC DMA transactions are normally awaited in task
 * context, not performed inside an interrupt handler, so the interrupt's
 * real job is just supplying zero-jitter cadence. Swapping the esp_timer
 * for a hardware gptimer ISR (driver/gptimer.h) that gives the semaphore
 * from ISR context is a drop-in upgrade if esp_timer jitter ever proves
 * insufficient at either cadence — nothing else in this task needs to
 * change.
 *
 * EMG Band (this phase): real, non-blocking BioAmp Candy ADC reads via
 * components/bioamp_candy, initialized once at task start. No
 * oversampling — see bioamp_candy.h for why a fast, single raw sample
 * per channel per tick is the correct choice here, unlike FSR.
 *
 * Smart Pod: no real IMU/FSR driver exists yet (out of scope for this
 * phase, unchanged from before) — vikzar_read_sensors() below still
 * returns zeroed channel values for that role only.
 */

#include "esp_attr.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/task.h"

#include "bioamp_candy.h"
#include "bioamp_candy_adc.h"
#include "vikzar_config.h"
#include "vikzar_log.h"
#include "vikzar_tasks_internal.h"

static esp_timer_handle_t s_sample_timer;
static uint32_t s_sequence_number;

static bioamp_candy_dev_t s_bioamp_candy_dev;
static bool s_bioamp_candy_ready;

static void IRAM_ATTR sample_timer_cb(void *arg) {
    (void)arg;
    BaseType_t higher_prio_woken = pdFALSE;
    xSemaphoreGiveFromISR(g_vikzar_sensor_sample_sem, &higher_prio_woken);
    if (higher_prio_woken) {
        portYIELD_FROM_ISR();
    }
}

/**
 * Smart Pod: still a stub (TODO(hardware): replace with real SPI-DMA
 * IMU / ADC1-DMA FSR reads once that task-layer integration exists —
 * out of scope for this EMG Band phase).
 *
 * EMG Band: real bioamp_candy_read_all() reads. On a read failure
 * (BIOAMP_CANDY_ERR_BUS_IO / _OUT_OF_RANGE), this sample is not
 * produced — the caller (task_sensor_sample_main) treats that as "no
 * sample this tick" and drops it, still advancing sequence_number so
 * the gap is visible downstream (VDPP's sequence_number exists
 * specifically for "packet-loss visibility" — a genuine read failure
 * is a genuinely lost sample, so honestly representing that gap is
 * correct, not a shortcoming to hide).
 *
 * Returns true if `out->payload` was populated and should be enqueued.
 */
static bool vikzar_read_sensors(vikzar_raw_sample_t *out) {
    if (vikzar_config_device_role() == VIKZAR_ROLE_SMART_POD) {
        vdpp_smart_pod_sensor_data_t zero = {0};
        out->payload.smart_pod = zero;
        return true;
    }

    if (!s_bioamp_candy_ready) {
        return false;
    }

    bioamp_candy_reading_t reading;
    bioamp_candy_status_t status = bioamp_candy_read_all(&s_bioamp_candy_dev, &reading);
    if (status != BIOAMP_CANDY_OK) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_SENSOR, "bioamp_candy read failed, status=%d",
                    (int)status);
        return false;
    }

    vdpp_emg_band_sensor_data_t sample = {0};
    sample.quadriceps = reading.quadriceps;
    sample.hamstring = reading.hamstring;
    /* No third physical channel on this hardware — see
     * vdpp_encoder_build_emg_band_sensor_data()'s header comment
     * (components/vdpp_encoder/include/vdpp_encoder.h) for the same
     * documented absence at the packet-encoding layer. */
    sample.raw_emg_ref = 0;
    out->payload.emg_band = sample;
    return true;
}

static void task_sensor_sample_main(void *arg) {
    (void)arg;

    for (;;) {
        if (xSemaphoreTake(g_vikzar_sensor_sample_sem, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        vikzar_raw_sample_t sample;
        sample.sequence_number = s_sequence_number++;
        sample.device_timestamp_ms = vikzar_now_ms();
        if (!vikzar_read_sensors(&sample)) {
            continue; /* sequence_number already advanced above: an honest gap */
        }

        if (xQueueSend(g_vikzar_sensor_queue, &sample, 0) != pdTRUE) {
            /* Queue full: Task_PacketEncoder is falling behind (BLE
             * congestion, disconnected peer, etc). Drop the sample rather
             * than block the sampling cadence — matches
             * xSensorQueue's documented purpose of buffering "up to 100ms
             * of buffered sensor data during transient BLE latency", not
             * unbounded backpressure. */
            VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_SENSOR, "xSensorQueue full, dropped seq=%lu",
                        (unsigned long)sample.sequence_number);
        }
    }
}

void vikzar_task_sensor_sample_start(void) {
    if (vikzar_config_device_role() == VIKZAR_ROLE_EMG_BAND) {
        bioamp_candy_bus_if_t bus;
        if (bioamp_candy_adc_bus_init(&bus) &&
            bioamp_candy_init(&s_bioamp_candy_dev, &bus) == BIOAMP_CANDY_OK) {
            s_bioamp_candy_ready = true;
        } else {
            VIKZAR_LOGE(VIKZAR_LOG_TAG_TASK_SENSOR,
                        "bioamp_candy init failed; EMG samples will not be produced");
        }
    }

    const esp_timer_create_args_t timer_args = {
        .callback = &sample_timer_cb,
        .name = "vkz_sample_tick",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_sample_timer));
    ESP_ERROR_CHECK(
        esp_timer_start_periodic(s_sample_timer, vikzar_config_sample_interval_us()));

    BaseType_t ok = xTaskCreatePinnedToCore(
        task_sensor_sample_main, "Task_SensorSample", VIKZAR_TASK_SENSOR_SAMPLE_STACK_BYTES,
        NULL, VIKZAR_TASK_SENSOR_SAMPLE_PRIORITY, NULL, VIKZAR_TASK_CORE_ID);
    configASSERT(ok == pdPASS);
}
