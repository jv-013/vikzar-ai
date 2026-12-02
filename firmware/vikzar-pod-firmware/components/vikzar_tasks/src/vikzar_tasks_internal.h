/**
 * State shared between the task implementation files in this component.
 * Not a public component header.
 */

#ifndef VIKZAR_TASKS_INTERNAL_H
#define VIKZAR_TASKS_INTERNAL_H

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include "raw_sample.h"
#include "vdpp.h"
#include "vikzar_config.h"
#include "vikzar_state_machine.h"

static inline uint64_t vikzar_now_ms(void) {
    return (uint64_t)(esp_timer_get_time() / 1000);
}

/* Task_BLEService's batch send buffer must fit the largest batch either
 * role could ever configure (see vikzar_config_stream_batch_size()) of
 * the largest possible single packet (VDPP_MAX_PACKET_SIZE). Smart
 * Pod's batch size (1) needs far less, but one shared constant sized
 * for the larger EMG Band case keeps this simple and is a small, fixed
 * amount of stack (5 * 56 = 280 bytes). */
#define VIKZAR_STREAM_BATCH_BUF_BYTES (VIKZAR_EMG_STREAM_BATCH_SIZE * VDPP_MAX_PACKET_SIZE)

#ifdef __cplusplus
extern "C" {
#endif

/* One fixed-size, already-framed VDPP packet buffer. Used both for
 * xBLETxQueue (Task_PacketEncoder -> Task_BLEService) and the command
 * queue (vikzar_ble's write callback -> Task_CommandProcessor) — 56 bytes
 * is VDPP_MAX_PACKET_SIZE (see components/vdpp/include/vdpp.h), enough for
 * every packet type this protocol defines. FreeRTOS queue items must be
 * fixed-size, hence the fixed buffer rather than a pointer + separate
 * allocation. */
typedef struct {
    uint8_t data[56];
    size_t len;
} vikzar_vdpp_packet_buffer_t;

extern QueueHandle_t g_vikzar_sensor_queue;  /* holds vikzar_raw_sample_t */
extern QueueHandle_t g_vikzar_ble_tx_queue;  /* holds vikzar_vdpp_packet_buffer_t */
extern QueueHandle_t g_vikzar_command_queue; /* holds vikzar_vdpp_packet_buffer_t */
extern SemaphoreHandle_t g_vikzar_sensor_sample_sem;

extern vikzar_state_machine_t *g_vikzar_state_machine;

void vikzar_task_sensor_sample_start(void);
void vikzar_task_packet_encoder_start(void);
void vikzar_task_ble_service_start(void);
void vikzar_task_command_processor_start(void);
void vikzar_task_telemetry_power_start(void);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_TASKS_INTERNAL_H */
