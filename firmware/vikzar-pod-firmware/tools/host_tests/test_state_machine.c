/**
 * Host-side sanity tests for the firmware state machine. See
 * test_vdpp.c for why these run natively instead of only on-target.
 */

#include <assert.h>
#include <stdio.h>

#include "vikzar_state_machine.h"

static int g_tests_run = 0;
static int g_last_cb_from = -1;
static int g_last_cb_to = -1;
static int g_last_cb_event = -1;
static int g_cb_call_count = 0;

#define RUN(test_fn)                    \
    do {                                 \
        printf("  RUN  %s\n", #test_fn); \
        test_fn();                       \
        g_tests_run++;                   \
        printf("  OK   %s\n", #test_fn); \
    } while (0)

static void record_transition(vikzar_state_t from, vikzar_state_t to,
                               vikzar_event_t event, void *user_ctx) {
    (void)user_ctx;
    g_last_cb_from = (int)from;
    g_last_cb_to = (int)to;
    g_last_cb_event = (int)event;
    g_cb_call_count++;
}

static void test_full_happy_path(void) {
    vikzar_state_machine_t sm;
    vikzar_state_machine_init(&sm, record_transition, NULL);
    g_cb_call_count = 0;

    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_POWER_ON);

    assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_BOOT_COMPLETE));
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_SYSTEM_INIT);

    assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_INIT_COMPLETE));
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_ADVERTISING);

    assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_BLE_CONNECTED));
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_CONNECTED);

    assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_START_CAPTURE));
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_RECORDING);

    assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_STOP_CAPTURE));
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_CONNECTED);

    assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_BLE_DISCONNECTED));
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_ADVERTISING);

    assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_ENTER_DEEP_SLEEP));
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_DEEP_SLEEP);

    assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_WAKE));
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_SYSTEM_INIT);

    assert(g_cb_call_count == 8);
    assert(g_last_cb_from == VIKZAR_STATE_DEEP_SLEEP);
    assert(g_last_cb_to == VIKZAR_STATE_SYSTEM_INIT);
    assert(g_last_cb_event == VIKZAR_EVENT_WAKE);
}

static void test_illegal_transition_rejected(void) {
    vikzar_state_machine_t sm;
    vikzar_state_machine_init(&sm, NULL, NULL);

    /* Cannot START_CAPTURE while still in POWER_ON. */
    bool ok = vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_START_CAPTURE);
    assert(ok == false);
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_POWER_ON);
}

static void test_deep_sleep_reachable_from_recording(void) {
    vikzar_state_machine_t sm;
    vikzar_state_machine_init(&sm, NULL, NULL);
    vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_BOOT_COMPLETE);
    vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_INIT_COMPLETE);
    vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_BLE_CONNECTED);
    vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_START_CAPTURE);
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_RECORDING);

    /* ENTER_DEEP_SLEEP mid-recording must be honored directly, without
     * requiring an intermediate STOP_CAPTURE (per the resolved reading of
     * section 5's RECORDING arrow — see header comment). */
    assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_ENTER_DEEP_SLEEP));
    assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_DEEP_SLEEP);
}

static void test_fault_and_recovery_from_every_operational_state(void) {
    vikzar_event_t boot_sequences[][4] = {
        {VIKZAR_EVENT_BOOT_COMPLETE, VIKZAR_EVENT_COUNT, VIKZAR_EVENT_COUNT, VIKZAR_EVENT_COUNT},
        {VIKZAR_EVENT_BOOT_COMPLETE, VIKZAR_EVENT_INIT_COMPLETE, VIKZAR_EVENT_COUNT, VIKZAR_EVENT_COUNT},
        {VIKZAR_EVENT_BOOT_COMPLETE, VIKZAR_EVENT_INIT_COMPLETE, VIKZAR_EVENT_BLE_CONNECTED, VIKZAR_EVENT_COUNT},
        {VIKZAR_EVENT_BOOT_COMPLETE, VIKZAR_EVENT_INIT_COMPLETE, VIKZAR_EVENT_BLE_CONNECTED, VIKZAR_EVENT_START_CAPTURE},
    };

    for (size_t i = 0; i < sizeof(boot_sequences) / sizeof(boot_sequences[0]); i++) {
        vikzar_state_machine_t sm;
        vikzar_state_machine_init(&sm, NULL, NULL);
        for (size_t j = 0; j < 4; j++) {
            if (boot_sequences[i][j] == VIKZAR_EVENT_COUNT) {
                break;
            }
            assert(vikzar_state_machine_handle_event(&sm, boot_sequences[i][j]));
        }

        assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_FAULT_DETECTED));
        assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_ERROR);

        assert(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_RECOVERY_COMPLETE));
        assert(vikzar_state_machine_current(&sm) == VIKZAR_STATE_SYSTEM_INIT);
    }
}

static void test_state_and_event_to_string_never_null(void) {
    for (int s = 0; s < VIKZAR_STATE_COUNT; s++) {
        assert(vikzar_state_to_string((vikzar_state_t)s) != NULL);
    }
    for (int e = 0; e < VIKZAR_EVENT_COUNT; e++) {
        assert(vikzar_event_to_string((vikzar_event_t)e) != NULL);
    }
}

int main(void) {
    printf("State machine host test suite\n");

    RUN(test_full_happy_path);
    RUN(test_illegal_transition_rejected);
    RUN(test_deep_sleep_reachable_from_recording);
    RUN(test_fault_and_recovery_from_every_operational_state);
    RUN(test_state_and_event_to_string_never_null);

    printf("\n%d/%d tests passed\n", g_tests_run, g_tests_run);
    return 0;
}
