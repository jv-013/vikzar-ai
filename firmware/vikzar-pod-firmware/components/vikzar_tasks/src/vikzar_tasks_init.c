#include <string.h>

#include "vikzar_ble.h"
#include "vikzar_config.h"
#include "vikzar_log.h"
#include "vikzar_tasks.h"
#include "vikzar_tasks_internal.h"

QueueHandle_t g_vikzar_sensor_queue;
QueueHandle_t g_vikzar_ble_tx_queue;
QueueHandle_t g_vikzar_command_queue;
SemaphoreHandle_t g_vikzar_sensor_sample_sem;

vikzar_state_machine_t *g_vikzar_state_machine;

/* --------------------------------------------------------------------- */
/* vikzar_ble callbacks -> state machine / command queue                  */
/* --------------------------------------------------------------------- */

static void on_ble_connection_changed(bool connected, void *user_ctx) {
    (void)user_ctx;
    vikzar_event_t event = connected ? VIKZAR_EVENT_BLE_CONNECTED : VIKZAR_EVENT_BLE_DISCONNECTED;
    if (!vikzar_state_machine_handle_event(g_vikzar_state_machine, event)) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_MAIN, "ignored %s in state %s",
                    vikzar_event_to_string(event),
                    vikzar_state_to_string(vikzar_state_machine_current(g_vikzar_state_machine)));
    }
}

/* Runs on the NimBLE host task (see vikzar_ble_gatt_svc.c's
 * cmd_sync_access_cb) — must not block, so it only copies the packet into
 * the command queue for Task_CommandProcessor to actually handle. */
static void on_command_req_received(const uint8_t *payload, size_t payload_len, void *user_ctx) {
    (void)user_ctx;

    if (payload_len > sizeof(((vikzar_vdpp_packet_buffer_t *)0)->data)) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_MAIN, "COMMAND_REQ packet too large (%u bytes), dropped",
                    (unsigned)payload_len);
        return;
    }

    vikzar_vdpp_packet_buffer_t buf;
    memcpy(buf.data, payload, payload_len);
    buf.len = payload_len;

    if (xQueueSend(g_vikzar_command_queue, &buf, 0) != pdTRUE) {
        VIKZAR_LOGW(VIKZAR_LOG_TAG_MAIN, "command queue full, COMMAND_REQ dropped");
    }
}

void vikzar_tasks_init(vikzar_state_machine_t *state_machine) {
    g_vikzar_state_machine = state_machine;

    g_vikzar_sensor_queue =
        xQueueCreate(VIKZAR_SENSOR_QUEUE_DEPTH, sizeof(vikzar_raw_sample_t));
    g_vikzar_ble_tx_queue =
        xQueueCreate(VIKZAR_BLE_TX_QUEUE_DEPTH, sizeof(vikzar_vdpp_packet_buffer_t));
    /* Command traffic is low-rate and operator-driven; a shallow queue is
     * enough and keeps worst-case memory bounded. */
    g_vikzar_command_queue = xQueueCreate(4, sizeof(vikzar_vdpp_packet_buffer_t));
    g_vikzar_sensor_sample_sem = xSemaphoreCreateBinary();

    configASSERT(g_vikzar_sensor_queue != NULL);
    configASSERT(g_vikzar_ble_tx_queue != NULL);
    configASSERT(g_vikzar_command_queue != NULL);
    configASSERT(g_vikzar_sensor_sample_sem != NULL);

    vikzar_ble_set_connection_handler(on_ble_connection_changed, NULL);
    vikzar_ble_set_command_handler(on_command_req_received, NULL);

    vikzar_task_sensor_sample_start();
    vikzar_task_packet_encoder_start();
    vikzar_task_ble_service_start();
    vikzar_task_command_processor_start();
    vikzar_task_telemetry_power_start();
}
