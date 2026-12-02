#!/usr/bin/env bash
# Compiles and runs the host-side VDPP sanity tests natively (no ESP-IDF,
# no target hardware required). Exits non-zero on any failure.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FW_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
VDPP_DIR="${FW_ROOT}/components/vdpp"
OUT_DIR="${SCRIPT_DIR}/build"

mkdir -p "${OUT_DIR}"

STATE_MACHINE_DIR="${FW_ROOT}/components/vikzar_state_machine"
BMI270_DIR="${FW_ROOT}/components/bmi270"
MAX17048_DIR="${FW_ROOT}/components/max17048"
FSR_DIR="${FW_ROOT}/components/fsr"
ADXL372_DIR="${FW_ROOT}/components/adxl372"
BIOAMP_CANDY_DIR="${FW_ROOT}/components/bioamp_candy"
VDPP_ENCODER_DIR="${FW_ROOT}/components/vdpp_encoder"
VIKZAR_BLE_DIR="${FW_ROOT}/components/vikzar_ble"

CC="${CC:-cc}"

"${CC}" -std=c99 -Wall -Wextra -Werror \
    -I "${VDPP_DIR}/include" \
    "${SCRIPT_DIR}/test_vdpp.c" \
    "${VDPP_DIR}/src/vdpp_crc.c" \
    "${VDPP_DIR}/src/vdpp_codec.c" \
    "${VDPP_DIR}/src/vdpp_payloads.c" \
    -o "${OUT_DIR}/test_vdpp"

"${CC}" -std=c99 -Wall -Wextra -Werror \
    -I "${STATE_MACHINE_DIR}/include" \
    "${SCRIPT_DIR}/test_state_machine.c" \
    "${STATE_MACHINE_DIR}/src/vikzar_state_machine.c" \
    -o "${OUT_DIR}/test_state_machine"

"${CC}" -std=c99 -Wall -Wextra -Werror \
    -I "${BMI270_DIR}/include" \
    "${SCRIPT_DIR}/test_bmi270_core.c" \
    "${BMI270_DIR}/src/bmi270_core.c" \
    -o "${OUT_DIR}/test_bmi270_core"

"${CC}" -std=c99 -Wall -Wextra -Werror \
    -I "${MAX17048_DIR}/include" \
    "${SCRIPT_DIR}/test_max17048_core.c" \
    "${MAX17048_DIR}/src/max17048_core.c" \
    -lm \
    -o "${OUT_DIR}/test_max17048_core"

"${CC}" -std=c99 -Wall -Wextra -Werror \
    -I "${FSR_DIR}/include" \
    "${SCRIPT_DIR}/test_fsr_core.c" \
    "${FSR_DIR}/src/fsr_core.c" \
    -o "${OUT_DIR}/test_fsr_core"

"${CC}" -std=c99 -Wall -Wextra -Werror \
    -I "${ADXL372_DIR}/include" \
    "${SCRIPT_DIR}/test_adxl372_core.c" \
    "${ADXL372_DIR}/src/adxl372_core.c" \
    -o "${OUT_DIR}/test_adxl372_core"

"${CC}" -std=c99 -Wall -Wextra -Werror \
    -I "${BIOAMP_CANDY_DIR}/include" \
    "${SCRIPT_DIR}/test_bioamp_candy_core.c" \
    "${BIOAMP_CANDY_DIR}/src/bioamp_candy_core.c" \
    -o "${OUT_DIR}/test_bioamp_candy_core"

# vdpp_encoder.c only reads struct fields from the four drivers' public
# headers (types, not function calls) — no driver *_core.c files need
# compiling/linking here, only their include dirs for the header types.
"${CC}" -std=c99 -Wall -Wextra -Werror \
    -I "${VDPP_DIR}/include" \
    -I "${VDPP_ENCODER_DIR}/include" \
    -I "${BMI270_DIR}/include" \
    -I "${FSR_DIR}/include" \
    -I "${ADXL372_DIR}/include" \
    -I "${MAX17048_DIR}/include" \
    -I "${BIOAMP_CANDY_DIR}/include" \
    "${SCRIPT_DIR}/test_vdpp_encoder.c" \
    "${VDPP_ENCODER_DIR}/src/vdpp_encoder.c" \
    "${VDPP_DIR}/src/vdpp_crc.c" \
    "${VDPP_DIR}/src/vdpp_codec.c" \
    "${VDPP_DIR}/src/vdpp_payloads.c" \
    -o "${OUT_DIR}/test_vdpp_encoder"

# vikzar_ble_transport_routing.c is pure ISO C99 depending only on vdpp —
# same rationale as the vdpp_encoder build above. Uses vdpp_encoder as a
# test fixture builder, not a component dependency of the routing logic
# itself.
"${CC}" -std=c99 -Wall -Wextra -Werror \
    -I "${VDPP_DIR}/include" \
    -I "${VDPP_ENCODER_DIR}/include" \
    -I "${VIKZAR_BLE_DIR}/include" \
    -I "${BMI270_DIR}/include" \
    -I "${FSR_DIR}/include" \
    -I "${ADXL372_DIR}/include" \
    -I "${MAX17048_DIR}/include" \
    -I "${BIOAMP_CANDY_DIR}/include" \
    "${SCRIPT_DIR}/test_vikzar_ble_transport_routing.c" \
    "${VIKZAR_BLE_DIR}/src/vikzar_ble_transport_routing.c" \
    "${VDPP_ENCODER_DIR}/src/vdpp_encoder.c" \
    "${VDPP_DIR}/src/vdpp_crc.c" \
    "${VDPP_DIR}/src/vdpp_codec.c" \
    "${VDPP_DIR}/src/vdpp_payloads.c" \
    -o "${OUT_DIR}/test_vikzar_ble_transport_routing"

echo "=== vdpp ==="
"${OUT_DIR}/test_vdpp"
echo
echo "=== state machine ==="
"${OUT_DIR}/test_state_machine"
echo
echo "=== bmi270 core ==="
"${OUT_DIR}/test_bmi270_core"
echo
echo "=== max17048 core ==="
"${OUT_DIR}/test_max17048_core"
echo
echo "=== fsr core ==="
"${OUT_DIR}/test_fsr_core"
echo
echo "=== adxl372 core ==="
"${OUT_DIR}/test_adxl372_core"
echo
echo "=== bioamp_candy core ==="
"${OUT_DIR}/test_bioamp_candy_core"
echo
echo "=== vdpp encoder ==="
"${OUT_DIR}/test_vdpp_encoder"
echo
echo "=== vikzar_ble transport routing ==="
"${OUT_DIR}/test_vikzar_ble_transport_routing"
