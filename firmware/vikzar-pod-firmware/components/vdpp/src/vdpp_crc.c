/**
 * CRC-16/CCITT-FALSE per VDPP_v1.0.md section 6:
 *   Polynomial 0x1021, initial value 0xFFFF, no input/output reflection,
 *   no final XOR.
 *
 * Bit-by-bit implementation (not table-driven) — 22-byte header + up to
 * 32-byte payload is at most 54 bytes per packet at 100 Hz, well within
 * an RISC-V single-core ESP32-C3's budget without needing a lookup table.
 */

#include "vdpp.h"

uint16_t vdpp_crc16_ccitt_false(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFFu;

    if (data == NULL) {
        return crc;
    }

    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int bit = 0; bit < 8; bit++) {
            if (crc & 0x8000u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }

    return crc;
}
