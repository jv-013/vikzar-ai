/**
 * Thin logging wrapper over ESP-IDF's esp_log, with one canonical tag per
 * firmware module defined centrally here. Two reasons this exists instead
 * of every module just calling ESP_LOG* with an ad-hoc local tag:
 *
 *  1. Avoids tag-string drift between what a module calls itself in logs
 *     and what other modules/docs refer to it as.
 *  2. Gives a single choke point (VIKZAR_LOG*) to later add something like
 *     a ring-buffer sink for post-crash log retrieval over BLE, without
 *     touching every call site.
 */

#ifndef VIKZAR_LOG_H
#define VIKZAR_LOG_H

#include "esp_log.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VIKZAR_LOG_TAG_MAIN             "vikzar.main"
#define VIKZAR_LOG_TAG_CONFIG           "vikzar.config"
#define VIKZAR_LOG_TAG_STATE_MACHINE    "vikzar.state_machine"
#define VIKZAR_LOG_TAG_BLE              "vikzar.ble"
#define VIKZAR_LOG_TAG_TASK_SENSOR      "vikzar.task.sensor_sample"
#define VIKZAR_LOG_TAG_TASK_ENCODER     "vikzar.task.packet_encoder"
#define VIKZAR_LOG_TAG_TASK_BLE_SERVICE "vikzar.task.ble_service"
#define VIKZAR_LOG_TAG_TASK_COMMAND     "vikzar.task.command_processor"
#define VIKZAR_LOG_TAG_TASK_TELEMETRY   "vikzar.task.telemetry_power"
#define VIKZAR_LOG_TAG_VDPP             "vikzar.vdpp"

#define VIKZAR_LOGE(tag, fmt, ...) ESP_LOGE(tag, fmt, ##__VA_ARGS__)
#define VIKZAR_LOGW(tag, fmt, ...) ESP_LOGW(tag, fmt, ##__VA_ARGS__)
#define VIKZAR_LOGI(tag, fmt, ...) ESP_LOGI(tag, fmt, ##__VA_ARGS__)
#define VIKZAR_LOGD(tag, fmt, ...) ESP_LOGD(tag, fmt, ##__VA_ARGS__)
#define VIKZAR_LOGV(tag, fmt, ...) ESP_LOGV(tag, fmt, ##__VA_ARGS__)

/** Logs one banner line identifying firmware role/laterality/build at boot. */
void vikzar_log_startup_banner(void);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_LOG_H */
