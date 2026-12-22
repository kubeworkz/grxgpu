#ifndef _COMMON_H_
#define _COMMON_H_

#include <stdint.h>

typedef struct {
  uint32_t iters;
  float a;
  float b;
  uint64_t dst_addr;
} kernel_arg_t;

#endif
