#ifndef _COMMON_H_
#define _COMMON_H_

#include <stdint.h>

// Fragment-shader args for the fragment-record CSR test. The shader writes the
// {pos, pid} record it read back into these two per-pixel logs, addressed by the
// pixel it decoded from the record.
typedef struct {
  uint32_t dst_width;
  uint32_t dst_height;
  uint64_t poslog_addr;
  uint64_t pidlog_addr;
} frag_arg_t;

#endif
