/* SPDX-License-Identifier: GPL-3.0-or-later
 * Headless TSLB conformance runner used by TMR tests and CI.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/vm.h"

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: tmr-vm <file.tslb>\n");
    return 2;
  }
  Vm *vm = vm_create();
  char err[512] = {0};
  if (!vm_load_tslb_file(vm, argv[1], err, sizeof(err))) {
    fprintf(stderr, "load error: %s\n", err);
    vm_destroy(vm);
    return 1;
  }
  if (!vm_run_to_completion(vm, err, sizeof(err))) {
    fprintf(stderr, "runtime error: %s\n", err);
    vm_destroy(vm);
    return 1;
  }
  vm_destroy(vm);
  return 0;
}
