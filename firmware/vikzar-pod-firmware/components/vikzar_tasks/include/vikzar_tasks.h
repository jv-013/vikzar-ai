/**
 * FreeRTOS task topology per 12_ESP32_FIRMWARE_ARCHITECTURE.md section 3:
 *
 *   Task_SensorSample (prio 5) -> xSensorQueue -> Task_PacketEncoder (prio 4)
 *     -> xBLETxQueue -> Task_BLEService (prio 3) -> BLE NOTIFY
 *   Task_CommandProcessor (prio 2): drains COMMAND_REQ packets forwarded
 *     from vikzar_ble's write callback, drives the shared state machine,
 *     sends COMMAND_ACK / TIME_SYNC_RESPONSE.
 *   Task_TelemetryPower (prio 1, 5s period): builds and sends HEARTBEAT.
 *
 * Hardware sensor/battery reads: EMG Band's two BioAmp Candy channels
 * are real (components/bioamp_candy, wired in task_sensor_sample.c).
 * Smart Pod's IMU/FSR reads and battery reads (Task_TelemetryPower) are
 * still stubs (zeroed/fixed placeholder values, clearly marked) — no
 * task-layer integration exists yet for those drivers, out of scope for
 * this EMG Band phase. Task_BLEService additionally batches N complete
 * VDPP packets per BLE NOTIFY where N = vikzar_config_stream_batch_size()
 * (1 for Smart Pod — unchanged behavior; 5 for EMG Band, see
 * vikzar_config.h's VIKZAR_EMG_STREAM_BATCH_SIZE for why).
 */

#ifndef VIKZAR_TASKS_H
#define VIKZAR_TASKS_H

#include "vikzar_state_machine.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Creates xSensorQueue, xBLETxQueue, the command queue, and all five
 * FreeRTOS tasks, and wires vikzar_ble's command/connection callbacks to
 * `state_machine`. Call once from app_main, after vikzar_ble_init().
 *
 * `state_machine` must outlive every task created here (main.c owns it
 * for the process lifetime, so this is never an issue in practice).
 */
void vikzar_tasks_init(vikzar_state_machine_t *state_machine);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_TASKS_H */
