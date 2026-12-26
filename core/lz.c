/* SPDX-License-Identifier: GPL-3.0-or-later
 * Simple LZ4-block-style decoder matching server/native/lz.js.
 */
#include <string.h>
#include "lz.h"

int tmr_lz_decompress(const uint8_t *src, size_t src_size, uint8_t *dst, uint32_t expected_size) {
  size_t ip = 0, op = 0;
  while (ip < src_size) {
    uint8_t token = src[ip++];
    uint32_t lit_len = token >> 4;
    if (lit_len == 15) {
      uint8_t b;
      do {
        if (ip >= src_size) return 0;
        b = src[ip++];
        if (lit_len > 0xfffffff0u - b) return 0;
        lit_len += b;
      } while (b == 255);
    }
    if (ip + lit_len > src_size) return 0;
    if ((uint64_t)op + lit_len > expected_size) return 0;
    memcpy(dst + op, src + ip, lit_len);
    ip += lit_len; op += lit_len;
    if (ip >= src_size) break;
    if (ip + 2 > src_size) return 0;
    uint32_t offset = (uint32_t)src[ip] | ((uint32_t)src[ip + 1] << 8);
    ip += 2;
    if (offset == 0 || offset > op) return 0;
    uint32_t match_len = (uint32_t)(token & 0x0f) + 4;
    if ((token & 0x0f) == 15) {
      uint8_t b;
      do {
        if (ip >= src_size) return 0;
        b = src[ip++];
        if (match_len > 0xfffffff0u - b) return 0;
        match_len += b;
      } while (b == 255);
    }
    if ((uint64_t)op + match_len > expected_size) return 0;
    for (uint32_t i = 0; i < match_len; i++) dst[op + i] = dst[op - offset + i];
    op += match_len;
  }
  return op == expected_size;
}
