# Standalone ESP-IDF test application for the vdpp component.
#
# Build/flash/run on target with:
#   cd components/vdpp/test_apps/vdpp_test
#   idf.py set-target esp32c3
#   idf.py -p <PORT> flash monitor
#
# This exercises the exact same codec through Unity on real hardware, as a
# complement to tools/host_tests (which runs natively today, see the
# top-level firmware README for why both exist).

cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../..")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(vdpp_test)
