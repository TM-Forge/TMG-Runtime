/* SPDX-License-Identifier: GPL-3.0-or-later
 * TSLB verifier/loader fuzz harness (run under ASan/UBSan in CI).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../core/vm.h"

static uint64_t rng = 0x123456789abcdefULL;
static uint32_t rnd(void) {
  rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
  return (uint32_t)(rng >> 16);
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: tmr-fuzz-verifier <valid.tslb> [iterations]\n"); return 2; }
  int iterations = argc > 2 ? atoi(argv[2]) : 5000;
  FILE *f = fopen(argv[1], "rb");
  if (!f) { perror("open"); return 2; }
  fseek(f, 0, SEEK_END); long sz = ftell(f); rewind(f);
  if (sz <= 0) { fclose(f); return 2; }
  uint8_t *orig = (uint8_t *)malloc((size_t)sz);
  if (!orig) return 2;
  if (fread(orig, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(orig); return 2; }
  fclose(f);
  uint8_t *mut = (uint8_t *)malloc((size_t)sz);
  if (!mut) return 2;
  Vm *vm = vm_create();
  char err[256];
  if (!vm_load_tslb(vm, orig, (size_t)sz, err, sizeof(err))) {
    fprintf(stderr, "fixture failed to load: %s\n", err);
    return 1;
  }
  vm_destroy(vm);
  int accepted = 0;
  for (int it = 0; it < iterations; it++) {
    size_t len = (size_t)sz;
    memcpy(mut, orig, (size_t)sz);
    int mode = (int)(rnd() % 10);
    if (mode == 0) {
      len = (size_t)(rnd() % (uint32_t)sz);
    } else {
      int changes = 1 + (int)(rnd() % 8);
      for (int i = 0; i < changes; i++) {
        size_t pos = (size_t)(rnd() % (uint32_t)sz);
        mut[pos] = (uint8_t)rnd();
      }
    }
    Vm *v = vm_create();
    if (vm_verify_tslb(v, mut, len, err, sizeof(err))) {
      accepted++;
      if (vm_load_tslb(v, mut, len, err, sizeof(err))) {
        /* Exercise module start safely on some accepted mutations. */
        if ((it & 7) == 0) {
          char e2[256];
          vm_start(v, e2, sizeof(e2));
        }
      }
    }
    vm_destroy(v);
  }
  free(mut); free(orig);
  printf("fuzz ok: %d iterations, %d structurally accepted mutations\n", iterations, accepted);
  return 0;
}
