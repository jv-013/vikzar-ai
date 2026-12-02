#include "vikzar_state_machine.h"

#include <stddef.h>

typedef struct {
    vikzar_state_t from;
    vikzar_event_t event;
    vikzar_state_t to;
} vikzar_transition_rule_t;

/* clang-format off */
static const vikzar_transition_rule_t VIKZAR_TRANSITION_TABLE[] = {
    {VIKZAR_STATE_POWER_ON,     VIKZAR_EVENT_BOOT_COMPLETE,     VIKZAR_STATE_SYSTEM_INIT},

    {VIKZAR_STATE_SYSTEM_INIT,  VIKZAR_EVENT_INIT_COMPLETE,     VIKZAR_STATE_ADVERTISING},

    {VIKZAR_STATE_ADVERTISING,  VIKZAR_EVENT_BLE_CONNECTED,     VIKZAR_STATE_CONNECTED},
    {VIKZAR_STATE_ADVERTISING,  VIKZAR_EVENT_ENTER_DEEP_SLEEP,  VIKZAR_STATE_DEEP_SLEEP},

    {VIKZAR_STATE_CONNECTED,    VIKZAR_EVENT_BLE_DISCONNECTED,  VIKZAR_STATE_ADVERTISING},
    {VIKZAR_STATE_CONNECTED,    VIKZAR_EVENT_START_CAPTURE,     VIKZAR_STATE_RECORDING},
    {VIKZAR_STATE_CONNECTED,    VIKZAR_EVENT_ENTER_DEEP_SLEEP,  VIKZAR_STATE_DEEP_SLEEP},

    {VIKZAR_STATE_RECORDING,    VIKZAR_EVENT_STOP_CAPTURE,      VIKZAR_STATE_CONNECTED},
    {VIKZAR_STATE_RECORDING,    VIKZAR_EVENT_BLE_DISCONNECTED,  VIKZAR_STATE_ADVERTISING},
    {VIKZAR_STATE_RECORDING,    VIKZAR_EVENT_ENTER_DEEP_SLEEP,  VIKZAR_STATE_DEEP_SLEEP},

    {VIKZAR_STATE_DEEP_SLEEP,   VIKZAR_EVENT_WAKE,              VIKZAR_STATE_SYSTEM_INIT},

    {VIKZAR_STATE_ERROR,        VIKZAR_EVENT_RECOVERY_COMPLETE, VIKZAR_STATE_SYSTEM_INIT},

    /* FAULT_DETECTED is legal from every operational state (not from
     * ERROR itself — a fault while already in ERROR is not a new
     * transition). */
    {VIKZAR_STATE_POWER_ON,     VIKZAR_EVENT_FAULT_DETECTED,    VIKZAR_STATE_ERROR},
    {VIKZAR_STATE_SYSTEM_INIT,  VIKZAR_EVENT_FAULT_DETECTED,    VIKZAR_STATE_ERROR},
    {VIKZAR_STATE_ADVERTISING,  VIKZAR_EVENT_FAULT_DETECTED,    VIKZAR_STATE_ERROR},
    {VIKZAR_STATE_CONNECTED,    VIKZAR_EVENT_FAULT_DETECTED,    VIKZAR_STATE_ERROR},
    {VIKZAR_STATE_RECORDING,    VIKZAR_EVENT_FAULT_DETECTED,    VIKZAR_STATE_ERROR},
    {VIKZAR_STATE_DEEP_SLEEP,   VIKZAR_EVENT_FAULT_DETECTED,    VIKZAR_STATE_ERROR},
};
/* clang-format on */

#define VIKZAR_TRANSITION_TABLE_LEN \
    (sizeof(VIKZAR_TRANSITION_TABLE) / sizeof(VIKZAR_TRANSITION_TABLE[0]))

void vikzar_state_machine_init(vikzar_state_machine_t *sm,
                                vikzar_state_transition_cb_t on_transition,
                                void *user_ctx) {
    if (sm == NULL) {
        return;
    }
    sm->current_state = VIKZAR_STATE_POWER_ON;
    sm->on_transition = on_transition;
    sm->user_ctx = user_ctx;
}

vikzar_state_t vikzar_state_machine_current(const vikzar_state_machine_t *sm) {
    if (sm == NULL) {
        return VIKZAR_STATE_ERROR;
    }
    return sm->current_state;
}

bool vikzar_state_machine_handle_event(vikzar_state_machine_t *sm,
                                        vikzar_event_t event) {
    if (sm == NULL) {
        return false;
    }

    for (size_t i = 0; i < VIKZAR_TRANSITION_TABLE_LEN; i++) {
        const vikzar_transition_rule_t *rule = &VIKZAR_TRANSITION_TABLE[i];
        if (rule->from == sm->current_state && rule->event == event) {
            vikzar_state_t from = sm->current_state;
            sm->current_state = rule->to;
            if (sm->on_transition != NULL) {
                sm->on_transition(from, rule->to, event, sm->user_ctx);
            }
            return true;
        }
    }

    return false;
}

const char *vikzar_state_to_string(vikzar_state_t state) {
    switch (state) {
        case VIKZAR_STATE_POWER_ON:    return "POWER_ON";
        case VIKZAR_STATE_SYSTEM_INIT: return "SYSTEM_INIT";
        case VIKZAR_STATE_ADVERTISING: return "ADVERTISING";
        case VIKZAR_STATE_CONNECTED:   return "CONNECTED";
        case VIKZAR_STATE_RECORDING:   return "RECORDING";
        case VIKZAR_STATE_DEEP_SLEEP:  return "DEEP_SLEEP";
        case VIKZAR_STATE_ERROR:       return "ERROR";
        default:                      return "UNKNOWN_STATE";
    }
}

const char *vikzar_event_to_string(vikzar_event_t event) {
    switch (event) {
        case VIKZAR_EVENT_BOOT_COMPLETE:    return "BOOT_COMPLETE";
        case VIKZAR_EVENT_INIT_COMPLETE:    return "INIT_COMPLETE";
        case VIKZAR_EVENT_BLE_CONNECTED:    return "BLE_CONNECTED";
        case VIKZAR_EVENT_BLE_DISCONNECTED: return "BLE_DISCONNECTED";
        case VIKZAR_EVENT_START_CAPTURE:    return "START_CAPTURE";
        case VIKZAR_EVENT_STOP_CAPTURE:     return "STOP_CAPTURE";
        case VIKZAR_EVENT_ENTER_DEEP_SLEEP: return "ENTER_DEEP_SLEEP";
        case VIKZAR_EVENT_WAKE:             return "WAKE";
        case VIKZAR_EVENT_FAULT_DETECTED:   return "FAULT_DETECTED";
        case VIKZAR_EVENT_RECOVERY_COMPLETE: return "RECOVERY_COMPLETE";
        default:                            return "UNKNOWN_EVENT";
    }
}
