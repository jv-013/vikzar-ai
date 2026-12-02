/**
 * Task_BLEService — 12_ESP32_FIRMWARE_ARCHITECTURE.md section 3, row 3:
 * "Pops xBLETxQueue and emits BLE GATT notification on Characteristic
 * `7B9E0002`."
 *
 * The actual NimBLE call lives in vikzar_ble (vikzar_ble_notify_stream);
 * this task only owns draining the queue at the documented priority so a
 * slow/blocked BLE stack can't stall Task_PacketEncoder or
 * Task_SensorSample upstream of it.
 *
 * Packet batching (EMG Band phase): vikzar_config_stream_batch_size()
 * (see vikzar_config.h) controls how many complete, individually-valid
 * VDPP packets get concatenated into ONE BLE NOTIFY call. Smart Pod's
 * batch size is 1 — every packet dequeued is copied into the batch
 * buffer and sent immediately, functionally identical to this task's
 * prior unbatched behavior. EMG Band's batch size is 5 (500 Hz sampling
 * would otherwise mean 500 NOTIFY calls/second). This is pure transport
 * concatenation: each embedded packet is byte-identical to a standalone
 * one (vikzar_ble_notify_stream() never inspects packet contents, only
 * writes bytes to the characteristic), so VDPP's wire format is
 * completely unmodified — see app/etl/receiver/vdpp_packet_splitter.py
 * in the vikzar-ai repo for where a batched notification gets split
 * back into individual packets before Packet Validation ever sees one.
 * Batching happens after the first (blocking) dequeue drains up to
 * (batch_size - 1) more packets non-blockingly and sends whatever
 * accumulated — never waiting for a full batch, so latency at
 * less-than-full throughput never grows unbounded.
 */

#include <string.h>

#include "freertos/task.h"

#include "vikzar_ble.h"
#include "vikzar_config.h"
#include "vikzar_log.h"
#include "vikzar_tasks_internal.h"

static void task_ble_service_main(void *arg) {
    (void)arg;
    vikzar_vdpp_packet_buffer_t packet;
    size_t batch_size = vikzar_config_stream_batch_size();
    uint8_t batch_buf[VIKZAR_STREAM_BATCH_BUF_BYTES];

    for (;;) {
        if (xQueueReceive(g_vikzar_ble_tx_queue, &packet, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        size_t batch_len = 0;
        size_t batch_count = 0;

        if (packet.len <= sizeof(batch_buf)) {
            memcpy(batch_buf, packet.data, packet.len);
            batch_len = packet.len;
            batch_count = 1;
        } else {
            /* Cannot happen given VIKZAR_STREAM_BATCH_BUF_BYTES's sizing
             * (batch_size * VDPP_MAX_PACKET_SIZE, and packet.len is
             * always <= VDPP_MAX_PACKET_SIZE — see
             * vikzar_vdpp_packet_buffer_t) — defensive only. */
            VIKZAR_LOGE(VIKZAR_LOG_TAG_TASK_BLE_SERVICE,
                        "packet too large for batch buffer, dropped");
            continue;
        }

        while (batch_count < batch_size) {
            vikzar_vdpp_packet_buffer_t next;
            if (xQueueReceive(g_vikzar_ble_tx_queue, &next, 0) != pdTRUE) {
                break; /* nothing more queued right now — send what's accumulated */
            }
            if (batch_len + next.len > sizeof(batch_buf)) {
                break; /* defensive, see note above */
            }
            memcpy(batch_buf + batch_len, next.data, next.len);
            batch_len += next.len;
            batch_count++;
        }

        if (!vikzar_ble_notify_stream(batch_buf, batch_len)) {
            /* Not connected, or the NimBLE call failed — both are
             * expected/normal (e.g. between connections) and are
             * already logged inside vikzar_ble at WARN, so this is
             * intentionally silent here to avoid double-logging every
             * dropped sample/batch. */
        }
    }
}

void vikzar_task_ble_service_start(void) {
    BaseType_t ok =
        xTaskCreatePinnedToCore(task_ble_service_main, "Task_BLEService",
                                 VIKZAR_TASK_BLE_SERVICE_STACK_BYTES, NULL,
                                 VIKZAR_TASK_BLE_SERVICE_PRIORITY, NULL, VIKZAR_TASK_CORE_ID);
    configASSERT(ok == pdPASS);
}
