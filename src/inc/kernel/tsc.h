#ifndef CSOS_TSC_H
#define CSOS_TSC_H

#include <stdint.h>

void tsc_set_hz(uint64_t hz);
uint64_t tsc_hz();

uint64_t monotonic_us();

#endif
