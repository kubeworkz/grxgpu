// Fragment-record CSR test (FRAG_POS / FRAG_PID).
//
// The raster engine launches the fragment shader once per packed fragment wave
// and lands each lane's {pos, pid} record in the warp's launch registers, which
// the shader reads back as the FRAG_POS / FRAG_PID CSRs. Every other graphics
// test only exercises these reads as part of a full draw, where a wrong record
// shows up as a wrong image — and the image tests still have their own coverage
// gaps. This test checks the two reads on their own:
//
//   - the shader writes the raw pos word and the raw pid it read into per-pixel
//     logs, at the (x, y) it decoded from pos;
//   - the host rebuilds the covered-pixel set with the same coverage walk the
//     graphics model uses, and for every pixel the shader wrote checks that the
//     word is exactly {covered=1, y, x} and the pid is the primitive covering
//     that pixel.
//
// The check is one-sided on the covered set: a covered pixel the device never
// shades is counted and printed, not failed (coverage delivery is a separate
// defect). A pixel the device does shade must carry the right record, so a wrong
// x, y, covered bit or pid fails.

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <unordered_map>
#include <vector>
#include <unistd.h>
#include <vortex2.h>
#include <graphics.h>
#include <gfx_frag_rast.h>
#include "common.h"

using namespace vortex;
using namespace vortex::graphics;

#define CHECK(_expr)                                                  \
  do {                                                                \
    int _rc = (_expr);                                                \
    if (_rc != 0) {                                                   \
      std::cout << "Error: '" << #_expr << "' returned " << _rc << std::endl; \
      return -1;                                                      \
    }                                                                 \
  } while (false)

static uint32_t dst_width  = 128;
static uint32_t dst_height = 128;

static void add_triangle(std::unordered_map<uint32_t, vertex_t>& verts,
                         std::vector<primitive_t>& prims,
                         float ax, float ay, float bx, float by,
                         float cx, float cy) {
  const uint32_t base = static_cast<uint32_t>(verts.size());
  const float xy[3][2] = {{ax, ay}, {bx, by}, {cx, cy}};
  for (uint32_t i = 0; i < 3; ++i) {
    vertex_t v{};
    v.pos[0] = xy[i][0];
    v.pos[1] = xy[i][1];
    v.pos[2] = 0.5f;
    v.pos[3] = 1.0f;
    v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
    verts[base + i] = v;
  }
  prims.push_back({base, base + 1, base + 2});
}

// Covered-pixel set and owning pid, from the coverage walk the graphics model
// and the software rasterizer share.
static void mark_coverage(const std::vector<uint8_t>& primbuf,
                          std::vector<uint8_t>& covered,
                          std::vector<int32_t>& pid_of) {
  const rast_prim_t* prims = reinterpret_cast<const rast_prim_t*>(primbuf.data());
  const uint32_t num_prims = static_cast<uint32_t>(primbuf.size() / sizeof(rast_prim_t));
  const gfx_rast::RastConfig cfg{
      VX_CFG_RASTER_BIN_LOG_SIZE, 0, 0, dst_width, dst_height};
  const uint32_t tile = 1u << cfg.tile_logsize;

  for (uint32_t pid = 0; pid < num_prims; ++pid) {
    for (uint32_t ty = 0; ty < dst_height; ty += tile) {
      for (uint32_t tx = 0; tx < dst_width; tx += tile) {
        gfx_rast::rast_walk_primitive(cfg, tx, ty, pid, prims[pid].edges,
          [&](uint32_t pos_mask, const vec3e_t*, uint32_t prim) {
            uint32_t qx = (pos_mask >> 4) & ((1u << (VX_RASTER_DIM_BITS - 1)) - 1);
            uint32_t qy = (pos_mask >> (4 + (VX_RASTER_DIM_BITS - 1)))
                        & ((1u << (VX_RASTER_DIM_BITS - 1)) - 1);
            for (uint32_t s = 0; s < VX_FRAG_QUAD_LANES; ++s) {
              if (!((pos_mask >> s) & 1)) continue;
              uint32_t x = (qx << 1) | (s & 1);
              uint32_t y = (qy << 1) | (s >> 1);
              if (x >= dst_width || y >= dst_height) continue;
              covered[y * dst_width + x] = 1;
              pid_of[y * dst_width + x] = static_cast<int32_t>(prim);
            }
          });
      }
    }
  }
}

static void release_all(vx_buffer_h* bufs, uint32_t n) {
  for (uint32_t i = 0; i < n; ++i) {
    if (bufs[i]) vx_buffer_release(bufs[i]);
  }
}

static int run() {
  vx_device_h device = nullptr;
  CHECK(vx_device_open(0, &device));

  vx_queue_h queue = nullptr;
  vx_queue_info_t qi = { sizeof(qi), nullptr, VX_QUEUE_PRIORITY_NORMAL, 0 };
  CHECK(vx_queue_create(device, &qi, &queue));

  uint64_t isa_flags = 0;
  CHECK(vx_device_query(device, VX_CAPS_ISA_FLAGS, &isa_flags));
  if ((isa_flags & VX_ISA_EXT_RASTER) == 0) {
    std::cout << "RASTER extension not supported (build with -DVX_CFG_EXT_RASTER_ENABLE)"
              << std::endl;
    return -1;
  }
  uint64_t num_threads = 0, num_warps = 0;
  CHECK(vx_device_query(device, VX_CAPS_NUM_THREADS, &num_threads));
  CHECK(vx_device_query(device, VX_CAPS_NUM_WARPS,   &num_warps));

  vx_module_h module_ = nullptr;
  vx_kernel_h kernel  = nullptr;
  CHECK(vx_module_load_file(device, "kernel.vxbin", &module_));
  CHECK(vx_module_get_kernel(module_, "main", &kernel));

  // Two disjoint triangles. The right one carries a different pid, so a CSR
  // that returns a constant (for example 0) fails on its pixels.
  std::unordered_map<uint32_t, vertex_t> verts;
  std::vector<primitive_t> prims;
  add_triangle(verts, prims, -0.80f, -0.80f, -0.05f, -0.80f, -0.45f, 0.30f);
  add_triangle(verts, prims,  0.05f, -0.80f,  0.80f, -0.80f,  0.45f, 0.30f);

  std::vector<uint8_t> tilebuf, primbuf;
  const uint32_t num_tiles = Binning(tilebuf, primbuf, verts, prims,
                                     dst_width, dst_height, 0.0f, 1.0f,
                                     VX_CFG_RASTER_BIN_LOG_SIZE);
  const uint32_t num_prims = static_cast<uint32_t>(primbuf.size() / sizeof(rast_prim_t));
  std::cout << "Binning: " << num_tiles << " tiles, " << num_prims
            << " primitives" << std::endl;
  if (num_tiles == 0 || num_prims != prims.size()) {
    std::cout << "Error: unexpected binning result" << std::endl;
    return -1;
  }

  vx_buffer_h bufs[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
  vx_buffer_h& tile_buffer = bufs[0];
  vx_buffer_h& prim_buffer = bufs[1];
  vx_buffer_h& pos_buffer  = bufs[2];
  vx_buffer_h& pid_buffer  = bufs[3];
  vx_buffer_h& arg_buffer  = bufs[4];
  uint64_t tile_addr = 0, prim_addr = 0, pos_addr = 0, pid_addr = 0;

  // The raster unit reads the tile/primitive buffers through its own master, so
  // both must be physically addressed.
  CHECK(vx_buffer_create(device, tilebuf.size(), VX_MEM_READ | VX_MEM_PHYS, &tile_buffer));
  CHECK(vx_buffer_address(tile_buffer, &tile_addr));
  CHECK(vx_buffer_create(device, primbuf.size(), VX_MEM_READ | VX_MEM_PHYS, &prim_buffer));
  CHECK(vx_buffer_address(prim_buffer, &prim_addr));

  const uint32_t num_px = dst_width * dst_height;
  CHECK(vx_buffer_create(device, num_px * sizeof(uint32_t), VX_MEM_WRITE, &pos_buffer));
  CHECK(vx_buffer_address(pos_buffer, &pos_addr));
  CHECK(vx_buffer_create(device, num_px * sizeof(uint32_t), VX_MEM_WRITE, &pid_buffer));
  CHECK(vx_buffer_address(pid_buffer, &pid_addr));

  // Log sentinels: no covered lane ever writes 0 (bit 31 is set) or all-ones.
  {
    std::vector<uint32_t> zero(num_px, 0u);
    std::vector<uint32_t> ones(num_px, 0xffffffffu);
    vx_event_h ev1 = nullptr, ev2 = nullptr;
    CHECK(vx_enqueue_write(queue, pos_buffer, 0, zero.data(), zero.size() * 4, 0, nullptr, &ev1));
    CHECK(vx_enqueue_write(queue, pid_buffer, 0, ones.data(), ones.size() * 4, 0, nullptr, &ev2));
    CHECK(vx_event_wait_value(ev1, 1, VX_TIMEOUT_INFINITE));
    CHECK(vx_event_wait_value(ev2, 1, VX_TIMEOUT_INFINITE));
    vx_event_release(ev1);
    vx_event_release(ev2);
  }

  CHECK(vx_enqueue_write(queue, tile_buffer, 0, tilebuf.data(), tilebuf.size(), 0, nullptr, nullptr));
  CHECK(vx_enqueue_write(queue, prim_buffer, 0, primbuf.data(), primbuf.size(), 0, nullptr, nullptr));

  frag_arg_t args = {};
  args.dst_width   = dst_width;
  args.dst_height  = dst_height;
  args.poslog_addr = pos_addr;
  args.pidlog_addr = pid_addr;
  CHECK(vx_buffer_create(device, sizeof(args), VX_MEM_READ, &arg_buffer));
  uint64_t arg_addr = 0;
  CHECK(vx_buffer_address(arg_buffer, &arg_addr));
  CHECK(vx_enqueue_write(queue, arg_buffer, 0, &args, sizeof(args), 0, nullptr, nullptr));

  // Configure the raster unit and the fragment dispatch, then kick with no host
  // fragment grid: the raster engine injects the fragment warps.
  uint64_t frag_entry = 0;
  CHECK(vx_kernel_address(kernel, &frag_entry));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_TBUF_ADDR, tile_addr / 64, 0, nullptr, nullptr));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_TILE_COUNT, num_tiles, 0, nullptr, nullptr));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_PBUF_ADDR, prim_addr / 64, 0, nullptr, nullptr));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_PBUF_STRIDE,
                             static_cast<uint32_t>(sizeof(rast_prim_t)), 0, nullptr, nullptr));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_SCISSOR_X, (dst_width << 16) | 0, 0, nullptr, nullptr));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_SCISSOR_Y, (dst_height << 16) | 0, 0, nullptr, nullptr));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_FRAG_ENTRY_LO, static_cast<uint32_t>(frag_entry & 0xffffffff), 0, nullptr, nullptr));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_FRAG_ENTRY_HI, static_cast<uint32_t>(frag_entry >> 32), 0, nullptr, nullptr));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_FRAG_PARAM_LO, static_cast<uint32_t>(arg_addr & 0xffffffff), 0, nullptr, nullptr));
  CHECK(vx_enqueue_dcr_write(queue, VX_DCR_RASTER_FRAG_PARAM_HI, static_cast<uint32_t>(arg_addr >> 32), 0, nullptr, nullptr));

  vx_launch_info_t li = {};
  li.struct_size  = sizeof(li);
  li.kernel       = kernel;
  li.args_host    = &args;
  li.args_size    = sizeof(args);
  li.ndim         = 1;
  li.grid_dim[0]  = 0;
  li.block_dim[0] = static_cast<uint32_t>(num_threads * num_warps);
  vx_event_h launch_ev = nullptr;
  CHECK(vx_enqueue_launch(queue, &li, 0, nullptr, &launch_ev));
  CHECK(vx_event_wait_value(launch_ev, 1, VX_TIMEOUT_INFINITE));
  vx_event_release(launch_ev);

  std::vector<uint32_t> poslog(num_px), pidlog(num_px);
  {
    vx_event_h ev1 = nullptr, ev2 = nullptr;
    CHECK(vx_enqueue_read(queue, poslog.data(), pos_buffer, 0, num_px * 4, 0, nullptr, &ev1));
    CHECK(vx_enqueue_read(queue, pidlog.data(), pid_buffer, 0, num_px * 4, 0, nullptr, &ev2));
    CHECK(vx_event_wait_value(ev1, 1, VX_TIMEOUT_INFINITE));
    CHECK(vx_event_wait_value(ev2, 1, VX_TIMEOUT_INFINITE));
    vx_event_release(ev1);
    vx_event_release(ev2);
  }

  std::vector<uint8_t> covered(num_px, 0);
  std::vector<int32_t> pid_of(num_px, -1);
  mark_coverage(primbuf, covered, pid_of);

  uint32_t expected = 0, written = 0;
  for (uint32_t i = 0; i < num_px; ++i) {
    if (covered[i]) ++expected;
    if (poslog[i] == 0 && pidlog[i] == 0xffffffffu) continue;
    ++written;
  }

  int errors = 0;
  uint32_t seen[4] = {0, 0, 0, 0};
  for (uint32_t i = 0; i < num_px; ++i) {
    if (poslog[i] == 0 && pidlog[i] == 0xffffffffu) continue;
    const uint32_t x = i % dst_width;
    const uint32_t y = i / dst_width;
    const uint32_t want_pos = (1u << 31) | (y << 16) | x;
    bool bad = false;
    if (poslog[i] != want_pos) {
      if (errors < 16) std::cout << "FAILED: pixel (" << x << "," << y << ") FRAG_POS=0x"
                                 << std::hex << poslog[i] << std::dec << ", expected 0x"
                                 << std::hex << want_pos << std::dec
                                 << " (FRAG_PID=" << std::dec << pidlog[i] << ")" << std::endl;
      bad = true;
    } else if (!covered[i]) {
      if (errors < 16) std::cout << "FAILED: pixel (" << x << "," << y
                                 << ") shaded but the primitive does not cover it" << std::endl;
      bad = true;
    } else if (pidlog[i] != static_cast<uint32_t>(pid_of[i])) {
      if (errors < 16) std::cout << "FAILED: pixel (" << x << "," << y << ") FRAG_PID="
                                 << pidlog[i] << ", expected " << pid_of[i] << std::endl;
      bad = true;
    }
    if (bad) { ++errors; continue; }
    if (pid_of[i] < 4) ++seen[pid_of[i]];
  }

  uint32_t missing = 0;
  for (uint32_t i = 0; i < num_px; ++i) {
    if (covered[i] && poslog[i] == 0 && pidlog[i] == 0xffffffffu) ++missing;
  }
  std::cout << "fragments: covered=" << expected << " shaded=" << written
            << " missing=" << missing << " errors=" << errors << std::endl;

  if (written == 0) {
    std::cout << "FAILED: the fragment shader ran on no lane" << std::endl;
    ++errors;
  }
  for (uint32_t p = 0; p < num_prims && p < 4; ++p) {
    if (seen[p] == 0) {
      std::cout << "FAILED: primitive " << p << " produced no shaded fragment" << std::endl;
      ++errors;
    }
  }

  vx_device_dump_perf(device, stdout);
  vx_kernel_release(kernel);
  vx_module_release(module_);
  release_all(bufs, 5);
  vx_queue_release(queue);
  vx_device_release(device);

  if (errors != 0) {
    std::cout << "FAILED!" << std::endl;
    return 1;
  }
  std::cout << "PASSED!" << std::endl;
  return 0;
}

int main(int argc, char* argv[]) {
  int c;
  while ((c = getopt(argc, argv, "w:h:?")) != -1) {
    switch (c) {
    case 'w': dst_width  = static_cast<uint32_t>(std::atoi(optarg)); break;
    case 'h': dst_height = static_cast<uint32_t>(std::atoi(optarg)); break;
    default:
      std::cout << "Usage: [-w width] [-h height]" << std::endl;
      return (c == '?') ? 0 : -1;
    }
  }
  return run();
}
