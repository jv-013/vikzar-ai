/**
 * On-target Unity port of the state machine happy-path test. See
 * components/vdpp/test_apps/vdpp_test for why this exists alongside the
 * (primary, currently-executed) host suite in tools/host_tests.
 */

#include "unity.h"
#include "vikzar_state_machine.h"

TEST_CASE("full happy path reaches DEEP_SLEEP then wakes to SYSTEM_INIT", "[state_machine]") {
    vikzar_state_machine_t sm;
    vikzar_state_machine_init(&sm, NULL, NULL);

    TEST_ASSERT_TRUE(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_BOOT_COMPLETE));
    TEST_ASSERT_TRUE(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_INIT_COMPLETE));
    TEST_ASSERT_TRUE(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_BLE_CONNECTED));
    TEST_ASSERT_TRUE(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_START_CAPTURE));
    TEST_ASSERT_EQUAL(VIKZAR_STATE_RECORDING, vikzar_state_machine_current(&sm));

    TEST_ASSERT_TRUE(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_ENTER_DEEP_SLEEP));
    TEST_ASSERT_EQUAL(VIKZAR_STATE_DEEP_SLEEP, vikzar_state_machine_current(&sm));

    TEST_ASSERT_TRUE(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_WAKE));
    TEST_ASSERT_EQUAL(VIKZAR_STATE_SYSTEM_INIT, vikzar_state_machine_current(&sm));
}

TEST_CASE("illegal transition is rejected and state is unchanged", "[state_machine]") {
    vikzar_state_machine_t sm;
    vikzar_state_machine_init(&sm, NULL, NULL);

    TEST_ASSERT_FALSE(vikzar_state_machine_handle_event(&sm, VIKZAR_EVENT_START_CAPTURE));
    TEST_ASSERT_EQUAL(VIKZAR_STATE_POWER_ON, vikzar_state_machine_current(&sm));
}

void app_main(void) {
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
