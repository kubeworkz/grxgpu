#include <vx_spawn2.h>
#include <vx_graphics.h>
#include "common.h"

using namespace vortex::graphics;

// RASTER dispatch (push): straight-line fragment shader. The raster engine
// launches it once per packed fragment wave with this lane's {pos, pid} record
// already in the warp's launch registers, which it reads as the FRAG_POS /
// FRAG_PID CSRs. The lane writes both raw reads into the per-pixel logs, at the
// pixel it decoded from FRAG_POS, so the host can check the record against the
// coverage walk for that pixel.
__kernel void kernel_main(frag_arg_t* __UNIFORM__ arg) {

  frag_payload_t p;
  vx_frag_load(p);

  uint32_t x = vx_frag_x(p);
  uint32_t y = vx_frag_y(p);

  // A helper lane (not covered) may not export, so it logs nothing.
  if (vx_frag_covered(p) && x < arg->dst_width && y < arg->dst_height) {
    uint32_t i = y * arg->dst_width + x;
    reinterpret_cast<uint32_t*>((uintptr_t)arg->poslog_addr)[i] = p.pos;
    reinterpret_cast<uint32_t*>((uintptr_t)arg->pidlog_addr)[i] = p.pid;
  }
}
