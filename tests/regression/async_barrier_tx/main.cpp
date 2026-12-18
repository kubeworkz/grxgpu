#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

#include <VX_types.h>
#include <vortex.h>

#ifdef VX_CFG_EXT_DXA_ENABLE
#include <dxa.h>
#endif

#include "common.h"

#define RT_CHECK(_expr)                                         \
  do {                                                          \
    int _ret = _expr;                                           \
    if (0 == _ret)                                              \
      break;                                                    \
    printf("Error: '%s' returned %d!\n", #_expr, (int)_ret);    \
    cleanup();                                                  \
    exit(-1);                                                   \
  } while (false)

// One wave is a tile per core, and a single wave is all launch and DXA
// warm-up: the cycle measurement then says more about dispatch skew than about
// the byte-credited barrier. Run enough waves that the tile round trip is what
// dominates the kernel.
constexpr uint32_t kCores = 4;
constexpr uint32_t kRounds = 512;
constexpr uint32_t kNumBlocks = kCores * kRounds;
constexpr uint32_t kTileElems = TX_TILE_ELEMS;
constexpr uint32_t kTotalElems = kNumBlocks * kTileElems;
constexpr uint32_t kTileBytes = kTileElems * sizeof(uint32_t);

const char* kernel_file = "kernel.vxbin";

vx_device_h device = nullptr;
vx_buffer_h src_buffer = nullptr;
vx_buffer_h dst_buffer = nullptr;
vx_queue_h  queue = nullptr;
vx_module_h module_ = nullptr;
vx_kernel_h kernel = nullptr;
kernel_arg_t kernel_arg = {};

void cleanup() {
  if (device) {
    if (src_buffer) vx_buffer_release(src_buffer);
    if (dst_buffer) vx_buffer_release(dst_buffer);
    if (kernel)  vx_kernel_release(kernel);
    if (module_) vx_module_release(module_);
    if (queue)   vx_queue_release(queue);
    vx_device_dump_perf(device, stdout);
    vx_device_release(device);
  }
}

int main(int argc, char* argv[]) {
  for (int i = 1; i < argc; ++i) {
    if (strcmp(argv[i], "-k") == 0 && i + 1 < argc) {
      kernel_file = argv[++i];
    } else if (strcmp(argv[i], "-h") == 0) {
      std::cout << "Usage: [-k kernel.vxbin]\n";
      return 0;
    }
  }

  const uint32_t buf_bytes = kTotalElems * sizeof(uint32_t);

  std::printf("blocks: %u, tile elems: %u, tile bytes: %u\n",
              kNumBlocks, kTileElems, kTileBytes);

  RT_CHECK(vx_device_open(0, &device));

  vx_queue_info_t qi = { sizeof(qi), nullptr, VX_QUEUE_PRIORITY_NORMAL, 0 };
  RT_CHECK(vx_queue_create(device, &qi, &queue));

#ifdef VX_CFG_EXT_DXA_ENABLE
  uint64_t isa_flags = 0;
  RT_CHECK(vx_device_query(device, VX_CAPS_ISA_FLAGS, &isa_flags));
  if ((isa_flags & VX_ISA_EXT_DXA) == 0) {
    std::cerr << "Error: DXA ISA extension is disabled.\n";
    cleanup();
    return -1;
  }
#endif

  RT_CHECK(vx_check_occupancy(device, TX_BLOCK_THREADS, kTileBytes));

  kernel_arg.num_blocks = kNumBlocks;

  RT_CHECK(vx_buffer_create(device, buf_bytes, VX_MEM_READ, &src_buffer));
  RT_CHECK(vx_buffer_address(src_buffer, &kernel_arg.src_addr));
  RT_CHECK(vx_buffer_create(device, buf_bytes, VX_MEM_WRITE, &dst_buffer));
  RT_CHECK(vx_buffer_address(dst_buffer, &kernel_arg.dst_addr));

  std::vector<uint32_t> h_src(kTotalElems);
  std::vector<uint32_t> h_dst(kTotalElems, 0xdeadbeefu);
  for (uint32_t i = 0; i < kTotalElems; ++i)
    h_src[i] = i + 1;

  RT_CHECK(vx_enqueue_write(queue, src_buffer, 0, h_src.data(), buf_bytes, 0, nullptr, nullptr));

#ifdef VX_CFG_EXT_DXA_ENABLE
  // 1-D row-major descriptor: the kernel issues tile (blockIdx.x) of it.
  RT_CHECK(vortex::dxa::program_1d(device, /*desc_slot=*/0, kernel_arg.src_addr,
                                   kTotalElems, kTileElems, sizeof(uint32_t)));
#endif

  RT_CHECK(vx_module_load_file(device, kernel_file, &module_));
  RT_CHECK(vx_module_get_kernel(module_, "main", &kernel));

  vx_event_h launch_ev = nullptr;
  vx_event_h read_ev = nullptr;
  {
    vx_launch_info_t li = {};
    li.struct_size  = sizeof(li);
    li.kernel       = kernel;
    li.args_host    = &kernel_arg;
    li.args_size    = sizeof(kernel_arg);
    li.ndim         = 1;
    li.grid_dim[0]  = kNumBlocks;
    li.block_dim[0] = TX_BLOCK_THREADS;
    li.lmem_size    = kTileBytes;
    RT_CHECK(vx_enqueue_launch(queue, &li, 0, nullptr, &launch_ev));
  }
  RT_CHECK(vx_enqueue_read(queue, h_dst.data(), dst_buffer, 0, buf_bytes,
                           1, &launch_ev, &read_ev));
  RT_CHECK(vx_event_wait_value(read_ev, 1, VX_TIMEOUT_INFINITE));
  vx_event_release(launch_ev);
  vx_event_release(read_ev);

  uint64_t ref_sum = 0;
  uint64_t got_sum = 0;
  int errors = 0;
  for (uint32_t i = 0; i < kTotalElems; ++i) {
    ref_sum += h_src[i];
    got_sum += h_dst[i];
    if (h_dst[i] != h_src[i]) {
      if (errors < 8) {
        std::fprintf(stderr, "error: dst[%u]=0x%x, expected 0x%x\n",
                     i, h_dst[i], h_src[i]);
      }
      ++errors;
    }
  }
  // Equal sums hide a torn tile only if both are zero, so reject that too.
  if (got_sum == 0 || got_sum != ref_sum) {
    std::fprintf(stderr, "error: checksum 0x%llx, expected 0x%llx\n",
                 static_cast<unsigned long long>(got_sum),
                 static_cast<unsigned long long>(ref_sum));
    ++errors;
  }

  std::printf("checksum: 0x%llx, errors: %d\n",
              static_cast<unsigned long long>(got_sum), errors);

  cleanup();

  if (errors != 0) {
    std::printf("FAILED\n");
    return -1;
  }
  std::printf("PASSED\n");
  return 0;
}
