#ifndef _COMMON_H_
#define _COMMON_H_

typedef struct {
  uint64_t dst_addr;
  uint32_t num_words;
  uint32_t reserved;
} kernel_arg_t;

#endif
