cmake_minimum_required(VERSION 3.16)

# EMG Band firmware — a separate top-level ESP-IDF project from
# ../vikzar-pod-firmware because ESP-IDF's IDF_TARGET (see
# sdkconfig.defaults) is a single, whole-project setting: one build
# cannot produce both an ESP32-S3 (Smart Pod) and an ESP32-C3 (EMG Band)
# image. Every shared concept — VDPP, the vdpp_encoder, vikzar_ble's
# GATT layer, vikzar_config's device-identity logic, vikzar_tasks'
# five-task pipeline, vikzar_state_machine, vikzar_log, and the new
# bioamp_candy EMG driver — is reused UNCHANGED from
# ../vikzar-pod-firmware/components via EXTRA_COMPONENT_DIRS below, the
# same pattern this repo's own test_apps/ directories already use to
# reach components from outside their own project tree. Only this
# project's main/ (a thin, already device-role-agnostic entry point,
# identical in content to the Smart Pod project's) and sdkconfig.defaults
# (ESP32-C3 target) are new.

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../vikzar-pod-firmware/components")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(vikzar_emg_firmware)
