cmake_minimum_required(VERSION 3.16)

# Three levels up from here is components/ — already contains vikzar_ble,
# vdpp, and vdpp_encoder (used as a test-fixture builder) as siblings, so
# one EXTRA_COMPONENT_DIRS entry covers all of them, same pattern as
# every other test_apps/ in this repo.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../..")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(vikzar_ble_transport_routing_test)
