/**
 * Task_TelemetryPower — 12_ESP32_FIRMWARE_ARCHITECTURE.md section 3, row 5
 * and section 6: "5000 ms (5 s). Measures battery voltage/temperature,
 * updates VDPP HEARTBEAT characteristic 7B9E0011." / "When battery drops
 * below 3.3V (approx 5% SOC), firmware emits final HEARTBEAT with Low
 * Battery status flag set, closes BLE connection, and enters deep sleep."
 *
 * TODO(hardware): vikzar_stub_read_battery() below returns a fixed,
 * always-healthy reading (no ADC voltage-divider / charge-detect GPIO
 * driver exists yet). The low-battery shutdown *logic* downstream of it
 * is real and will engage correctly once a real reading is wired in.
 */

#include <stdbool.h>

#include "freertos/task.h"

#include "vdpp.h"
#include "vdpp_payloads.h"
#include "vikzar_ble.h"
#include "vikzar_config.h"
#include "vikzar_log.h"
#include "vikzar_tasks_internal.h"

static uint32_t s_telemetry_sequence_number;

typedef struct {
    uint8_t percentage;
    uint16_t millivolts;
    int8_t temperature_c;
    bool charging;
} vikzar_battery_reading_t;

/** TODO(hardware): replace with a real ADC voltage-divider read + charge
 * detect GPIO read once that driver exists. */
static vikzar_battery_reading_t vikzar_stub_read_battery(void) {
    vikzar_battery_reading_t reading = {
        .percentage = 87,
        .millivolts = 3800,
        .temperature_c = 25,
        .charging = false,
    };
    return reading;
}

static void send_heartbeat(const vikzar_battery_reading_t *battery, bool low_battery) {
    vdpp_heartbeat_t hb = {
        .battery_percentage = battery->percentage,
        .battery_millivolts = battery->millivolts,
        .board_temperature_c = battery->temperature_c,
    };
    uint8_t payload[VDPP_PAYLOAD_LEN_HEARTBEAT];
    if (vdpp_pack_heartbeat(&hb, payload, sizeof(payload)) != VDPP_OK) {
        return;
    }

    uint8_t status_flags = 0;
    if (low_battery) {
        status_flags |= VDPP_STATUS_FLAG_LOW_BATTERY;
    }
    if (battery->charging) {
        status_flags |= VDPP_STATUS_FLAG_CHARGING;
    }
    if (vikzar_state_machine_current(g_vikzar_state_machine) == VIKZAR_STATE_RECORDING) {
        status_flags |= VDPP_STATUS_FLAG_RECORDING_ACTIVE;
    }

    vdpp_header_t header = {
        .version = VDPP_PROTOCOL_VERSION_1_0,
        .packet_type = VDPP_PACKET_TYPE_HEARTBEAT,
        .device_identifier = vikzar_config_vdpp_device_identifier(),
        .mount_location = vikzar_config_default_mount_location(),
        .status_flags = status_flags,
        .sequence_number = s_telemetry_sequence_number++,
        .device_timestamp_ms = vikzar_now_ms(),
    };

    uint8_t packet[VDPP_HEADER_SIZE + VDPP_PAYLOAD_LEN_HEARTBEAT + VDPP_TRAILER_SIZE];
    vdpp_status_t build_status;
    size_t total =
        vdpp_build_packet(&header, payload, sizeof(payload), packet, sizeof(packet), &build_status);
    if (build_status != VDPP_OK || total == 0) {
        VIKZAR_LOGE(VIKZAR_LOG_TAG_TASK_TELEMETRY, "HEARTBEAT build failed, status=%d",
                    build_status);
        return;
    }

    vikzar_ble_notify_heartbeat(packet, total, battery->percentage);
}

static void task_telemetry_power_main(void *arg) {
    (void)arg;
    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(VIKZAR_HEARTBEAT_INTERVAL_MS);

    for (;;) {
        vTaskDelayUntil(&last_wake, period);

        vikzar_battery_reading_t battery = vikzar_stub_read_battery();
        bool low_battery = battery.millivolts < VIKZAR_LOW_BATTERY_MILLIVOLTS;

        send_heartbeat(&battery, low_battery);

        if (low_battery) {
            VIKZAR_LOGW(VIKZAR_LOG_TAG_TASK_TELEMETRY,
                        "low battery (%u mV < %u mV): final HEARTBEAT sent, entering shutdown path",
                        battery.millivolts, VIKZAR_LOW_BATTERY_MILLIVOLTS);
            vikzar_state_machine_handle_event(g_vikzar_state_machine,
                                               VIKZAR_EVENT_ENTER_DEEP_SLEEP);
            /* TODO(hardware): as in task_command_processor.c's
             * ENTER_DEEP_SLEEP handling, actually calling
             * esp_deep_sleep_start() is deferred until a wake source is a
             * settled product decision. */
        }
    }
}

void vikzar_task_telemetry_power_start(void) {
    BaseType_t ok = xTaskCreatePinnedToCore(
        task_telemetry_power_main, "Task_TelemetryPower", VIKZAR_TASK_TELEMETRY_POWER_STACK_BYTES,
        NULL, VIKZAR_TASK_TELEMETRY_POWER_PRIORITY, NULL, VIKZAR_TASK_CORE_ID);
    configASSERT(ok == pdPASS);
}
