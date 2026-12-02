/**
 * Internal little-endian pack/unpack helpers shared by the VDPP codec and
 * payload modules. Not part of the public component API — do not include
 * from outside components/vdpp/src.
 *
 * Byte-at-a-time access (never a pointer cast to a wider integer type) so
 * these are correct regardless of host/target alignment requirements or
 * struct padding rules.
 */

#ifndef VIKZAR_VDPP_BYTES_H
#define VIKZAR_VDPP_BYTES_H

#include <stdint.h>

static inline void vdpp_put_u8(uint8_t *p, uint8_t v) {
    p[0] = v;
}

static inline uint8_t vdpp_get_u8(const uint8_t *p) {
    return p[0];
}

static inline void vdpp_put_u16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline uint16_t vdpp_get_u16le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline void vdpp_put_i16le(uint8_t *p, int16_t v) {
    vdpp_put_u16le(p, (uint16_t)v);
}

static inline int16_t vdpp_get_i16le(const uint8_t *p) {
    return (int16_t)vdpp_get_u16le(p);
}

static inline void vdpp_put_u32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline uint32_t vdpp_get_u32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static inline void vdpp_put_u64le(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) {
        p[i] = (uint8_t)((v >> (8 * i)) & 0xFFu);
    }
}

static inline uint64_t vdpp_get_u64le(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) {
        v |= ((uint64_t)p[i]) << (8 * i);
    }
    return v;
}

#endif /* VIKZAR_VDPP_BYTES_H */
