/**
 * Application entry point (EMG Band firmware). Identical in content to
 * ../vikzar-pod-firmware/main/vikzar_main.c — this boot sequence was
 * already fully device-role-agnostic (it never references IMU/FSR/EMG
 * drivers directly; vikzar_tasks_init() and the Kconfig-selected device
 * role own that), so there is nothing EMG-Band-specific to change here.
 * Duplicated rather than shared via EXTRA_COMPONENT_DIRS because
 * ESP-IDF's `main` is conventionally a per-project component, not a
 * reusable one (see this project's top-level CMakeLists.txt for what
 * IS shared that way — everything except this file and Kconfig).
 *
 * Boot sequence:
 *   1. NVS init (required by the NimBLE host stack)
 *   2. Startup log banner
 *   3. State machine: POWER_ON -> SYSTEM_INIT
 *   4. BLE init (starts the NimBLE host task; advertising begins
 *      asynchronously from within its own sync callback — see
 *      components/vikzar_ble/src/vikzar_ble_gap.c)
 *   5. Task topology init (queues + the five FreeRTOS tasks)
 *   6. State machine: SYSTEM_INIT -> ADVERTISING
 *
 * Step 6 fires as soon as init has been *kicked off*, not once NimBLE has
 * actually confirmed sync — for this skeleton phase that's an accepted
 * simplification (see components/vikzar_ble's disclosure: this hasn't run
 * on real hardware yet to validate the actual boot-order timing). Wiring
 * a real "BLE stack ready" signal back here is a reasonable near-term
 * follow-up once it has.
 */

#include "esp_err.h"
#include "nvs_flash.h"

#include "vikzar_ble.h"
#include "vikzar_log.h"
#include "vikzar_state_machine.h"
#include "vikzar_tasks.h"

static void on_state_transition(vikzar_state_t from, vikzar_state_t to, vikzar_event_t event,
                                 void *user_ctx) {
    (void)user_ctx;
    VIKZAR_LOGI(VIKZAR_LOG_TAG_STATE_MACHINE, "%s -> %s (%s)", vikzar_state_to_string(from),
                vikzar_state_to_string(to), vikzar_event_to_string(event));
}

static vikzar_state_machine_t s_state_machine;

void app_main(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    vikzar_log_startup_banner();

    vikzar_state_machine_init(&s_state_machine, on_state_transition, NULL);
    vikzar_state_machine_handle_event(&s_state_machine, VIKZAR_EVENT_BOOT_COMPLETE);

    vikzar_ble_init();
    vikzar_tasks_init(&s_state_machine);

    vikzar_state_machine_handle_event(&s_state_machine, VIKZAR_EVENT_INIT_COMPLETE);
}
