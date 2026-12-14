#ifndef _COMMON_H_
#define _COMMON_H_

#include <stdint.h>

#ifndef TYPE
#define TYPE uint32_t
#endif

typedef struct {
  uint32_t num_words;
  uint64_t src_addr;
  uint64_t dst_addr;
} kernel_arg_t;

#endif
