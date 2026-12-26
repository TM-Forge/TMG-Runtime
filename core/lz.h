/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TMR_LZ_H
#define TMR_LZ_H
#include <stdint.h>
#include <stddef.h>
int tmr_lz_decompress(const uint8_t *src, size_t src_size, uint8_t *dst, uint32_t expected_size);
#endif
