/**
 * Firmware system state machine.
 *
 * States and the primary loop (POWER_ON -> SYSTEM_INIT -> ADVERTISING <->
 * CONNECTED -> RECORDING -> DEEP_SLEEP) are exactly
 * 12_ESP32_FIRMWARE_ARCHITECTURE.md section 5's diagram. ERROR is added
 * beyond that diagram to implement section 1's design principle 4
 * ("invalid sensor states or BLE stack lockups trigger safe restarts
 * without data corruption") — the diagram doesn't draw a fault path, but
 * the doc requires one exist, so it's modeled explicitly here rather than
 * left implicit.
 *
 * Two transitions needed a judgment call because the spec's diagram
 * compresses two distinct VDPP commands (STOP_CAPTURE and
 * ENTER_DEEP_SLEEP, VDPP_v1.0.md section 5.4) onto a single labeled arrow
 * out of RECORDING ("STOP_CAPTURE / Sleep Command" -> DEEP_SLEEP). Taken
 * literally that would mean stopping a capture always sleeps the device,
 * which would make STOP_CAPTURE indistinguishable from ENTER_DEEP_SLEEP.
 * Implemented instead as two separate transitions matching the two
 * separate command IDs the protocol actually defines:
 *   - STOP_CAPTURE:      RECORDING   -> CONNECTED (stay connected, idle)
 *   - ENTER_DEEP_SLEEP:  ADVERTISING | CONNECTED | RECORDING -> DEEP_SLEEP
 *
 * Pure ISO C99, no FreeRTOS/ESP-IDF dependency — host-testable, same as
 * components/vdpp.
 */

#ifndef VIKZAR_STATE_MACHINE_H
#define VIKZAR_STATE_MACHINE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VIKZAR_STATE_POWER_ON = 0,
    VIKZAR_STATE_SYSTEM_INIT,
    VIKZAR_STATE_ADVERTISING,
    VIKZAR_STATE_CONNECTED,
    VIKZAR_STATE_RECORDING,
    VIKZAR_STATE_DEEP_SLEEP,
    VIKZAR_STATE_ERROR,
    VIKZAR_STATE_COUNT,
} vikzar_state_t;

typedef enum {
    VIKZAR_EVENT_BOOT_COMPLETE = 0,  /* POWER_ON -> SYSTEM_INIT */
    VIKZAR_EVENT_INIT_COMPLETE,      /* SYSTEM_INIT -> ADVERTISING */
    VIKZAR_EVENT_BLE_CONNECTED,      /* ADVERTISING -> CONNECTED */
    VIKZAR_EVENT_BLE_DISCONNECTED,   /* CONNECTED|RECORDING -> ADVERTISING */
    VIKZAR_EVENT_START_CAPTURE,      /* CONNECTED -> RECORDING */
    VIKZAR_EVENT_STOP_CAPTURE,       /* RECORDING -> CONNECTED */
    VIKZAR_EVENT_ENTER_DEEP_SLEEP,   /* ADVERTISING|CONNECTED|RECORDING -> DEEP_SLEEP */
    VIKZAR_EVENT_WAKE,               /* DEEP_SLEEP -> SYSTEM_INIT */
    VIKZAR_EVENT_FAULT_DETECTED,     /* any non-ERROR state -> ERROR */
    VIKZAR_EVENT_RECOVERY_COMPLETE,  /* ERROR -> SYSTEM_INIT */
    VIKZAR_EVENT_COUNT,
} vikzar_event_t;

typedef void (*vikzar_state_transition_cb_t)(vikzar_state_t from,
                                              vikzar_state_t to,
                                              vikzar_event_t event,
                                              void *user_ctx);

typedef struct {
    vikzar_state_t current_state;
    vikzar_state_transition_cb_t on_transition; /* may be NULL */
    void *user_ctx;
} vikzar_state_machine_t;

/** Initializes `sm` in VIKZAR_STATE_POWER_ON. `on_transition` may be NULL. */
void vikzar_state_machine_init(vikzar_state_machine_t *sm,
                                vikzar_state_transition_cb_t on_transition,
                                void *user_ctx);

vikzar_state_t vikzar_state_machine_current(const vikzar_state_machine_t *sm);

/**
 * Applies `event` to `sm` if it is a legal transition from the current
 * state. Illegal transitions (e.g. START_CAPTURE while ADVERTISING) are
 * rejected and leave `sm` unchanged — this function returns false and
 * does not call `on_transition`. Callers are expected to log the
 * rejection themselves (this component has no logging dependency by
 * design, to stay host-testable).
 */
bool vikzar_state_machine_handle_event(vikzar_state_machine_t *sm,
                                        vikzar_event_t event);

const char *vikzar_state_to_string(vikzar_state_t state);
const char *vikzar_event_to_string(vikzar_event_t event);

#ifdef __cplusplus
}
#endif

#endif /* VIKZAR_STATE_MACHINE_H */
