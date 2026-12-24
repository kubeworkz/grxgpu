// dram_map — copy 64 B blocks at addresses chosen across the dense 23-bit
// DRAM address map.
//
// The single-channel LPDDR5 map is dense over 8 data columns, 16 banks and
// 65536 rows: block = (row << 7) | (bank << 3) | col, giving a 512 MiB window
// at VX_MEM_USER_BASE_ADDR. The reserved addresses cover all column bits,
// bank bits, row transitions and the last block of the window, so RTLSim's
// attach/controller/PHY map and SimX's DRAM address handling are compared on
// real DRAM traffic after the window change.

#include <VX_types.h>
#include <vortex2.h>
#include "common.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(expr) do { \
    vx_result_t _r = (expr); \
    if (_r != VX_SUCCESS) { \
        std::fprintf(stderr, "FAIL %s:%d: '%s' returned %s\n", \
                     __FILE__, __LINE__, #expr, vx_result_string(_r)); \
        std::exit(1); \
    } \
} while (0)

namespace {
const char* kernel_file = "kernel.vxbin";

// One full row page is 8 data columns * 16 banks * 64 B = 8 KiB. The rows are
// well above runtime's normal low allocations and all lie inside the 23-bit
// (512 MiB) window.
const uint64_t kLowRow = 0x3000;   // source low page: block 0x180000
const uint64_t kDstLowRow = 0x5000; // destination low page
const uint64_t kMidRow = 0x5555;   // alternating row bits
const uint64_t kDstMidRow = 0xaaaa;
const uint64_t kLastRow = 0xffff;  // 512 MiB window ends in this row
const uint64_t kPrevRow = 0xfffe;

const uint32_t kOffsetCol0Bank0 = 0x000;
const uint32_t kOffsetCol7Bank0 = 0x1c0;
const uint32_t kOffsetCol0Bank1 = 0x200;
const uint32_t kOffsetCol0Bank15 = 0x1e00;
const uint32_t kOffsetLastBlock = 0x1fc0;

struct BlockRef {
  vx_buffer_h buf;
  uint32_t offset;
  uint64_t block;
};

uint32_t fill_word(uint32_t block, uint32_t word) {
  return 0x5a000000u ^ (block << 16) ^ (word * 0x01010101u);
}
} // namespace

int main(int /*argc*/, char** /*argv*/) {
  vx_device_h dev = nullptr;
  CHECK(vx_device_open(0, &dev));

  vx_queue_info_t qi = { sizeof(qi), nullptr, VX_QUEUE_PRIORITY_NORMAL, 0 };
  vx_queue_h q = nullptr;
  CHECK(vx_queue_create(dev, &qi, &q));

  const uint64_t base = static_cast<uint64_t>(VX_MEM_USER_BASE_ADDR);
  const uint64_t page_bytes = 128 * 64; // one row: 16 banks x 8 columns

  vx_buffer_h src_low = nullptr, dst_low = nullptr;
  vx_buffer_h src_mid = nullptr, dst_mid = nullptr;
  vx_buffer_h src_high = nullptr, dst_high = nullptr;

  CHECK(vx_buffer_reserve(dev, base + (kLowRow << 7) * 64, page_bytes,
                          VX_MEM_READ_WRITE, &src_low));
  CHECK(vx_buffer_reserve(dev, base + (kDstLowRow << 7) * 64, page_bytes,
                          VX_MEM_READ_WRITE, &dst_low));
  CHECK(vx_buffer_reserve(dev, base + (kMidRow << 7) * 64, page_bytes,
                          VX_MEM_READ_WRITE, &src_mid));
  CHECK(vx_buffer_reserve(dev, base + (kDstMidRow << 7) * 64, page_bytes,
                          VX_MEM_READ_WRITE, &dst_mid));
  CHECK(vx_buffer_reserve(dev, base + (kLastRow << 7) * 64, page_bytes,
                          VX_MEM_READ_WRITE, &src_high));
  CHECK(vx_buffer_reserve(dev, base + (kPrevRow << 7) * 64, page_bytes,
                          VX_MEM_READ_WRITE, &dst_high));

  const BlockRef src_refs[DRAM_MAP_BLOCKS] = {
    {src_low,  kOffsetCol0Bank0,   (kLowRow << 7) | 0x000},
    {src_low,  kOffsetCol7Bank0,   (kLowRow << 7) | 0x007},
    {src_low,  kOffsetCol0Bank1,   (kLowRow << 7) | 0x008},
    {src_low,  kOffsetCol0Bank15,  (kLowRow << 7) | 0x078},
    {src_mid,  kOffsetCol0Bank0,   (kMidRow << 7) | 0x000},
    {src_mid,  kOffsetCol0Bank15,  (kMidRow << 7) | 0x078},
    {src_high, kOffsetCol0Bank0,   (kLastRow << 7) | 0x000},
    {src_high, kOffsetLastBlock,   (kLastRow << 7) | 0x07f},
  };
  const BlockRef dst_refs[DRAM_MAP_BLOCKS] = {
    {dst_low,  kOffsetCol0Bank0,   (kDstLowRow << 7) | 0x000},
    {dst_low,  kOffsetCol7Bank0,   (kDstLowRow << 7) | 0x007},
    {dst_low,  kOffsetCol0Bank1,   (kDstLowRow << 7) | 0x008},
    {dst_low,  kOffsetCol0Bank15,  (kDstLowRow << 7) | 0x078},
    {dst_mid,  kOffsetCol0Bank0,   (kDstMidRow << 7) | 0x000},
    {dst_mid,  kOffsetCol0Bank15,  (kDstMidRow << 7) | 0x078},
    {dst_high, kOffsetCol0Bank0,   (kPrevRow << 7) | 0x000},
    {dst_high, kOffsetLastBlock,   (kPrevRow << 7) | 0x07f},
  };

  vx_module_h mod = nullptr;
  vx_kernel_h kern = nullptr;
  CHECK(vx_module_load_file(dev, kernel_file, &mod));
  CHECK(vx_module_get_kernel(mod, "main", &kern));

  kernel_arg_t arg{};
  arg.num_blocks = DRAM_MAP_BLOCKS;

  std::vector<std::vector<uint32_t>> h_src(
      DRAM_MAP_BLOCKS, std::vector<uint32_t>(16));
  std::vector<std::vector<uint32_t>> h_dst(
      DRAM_MAP_BLOCKS, std::vector<uint32_t>(16));

  for (uint32_t i = 0; i < DRAM_MAP_BLOCKS; ++i) {
    uint64_t base_addr = 0;
    CHECK(vx_buffer_address(src_refs[i].buf, &base_addr));
    arg.src_addrs[i] = base_addr + src_refs[i].offset;
    CHECK(vx_buffer_address(dst_refs[i].buf, &base_addr));
    arg.dst_addrs[i] = base_addr + dst_refs[i].offset;

    for (uint32_t j = 0; j < 16; ++j) {
      h_src[i][j] = fill_word(static_cast<uint32_t>(src_refs[i].block), j);
    }
    CHECK(vx_enqueue_write(q, src_refs[i].buf, src_refs[i].offset,
                           h_src[i].data(), 64, 0, nullptr, nullptr));
  }

  uint32_t global_dim = 32;
  uint32_t grid[1], block[1];
  CHECK(vx_device_max_occupancy_grid(dev, 1, &global_dim, grid, block));

  vx_launch_info_t li{};
  li.struct_size = sizeof(li);
  li.kernel = kern;
  li.args_host = &arg;
  li.args_size = sizeof(arg);
  li.ndim = 1;
  li.grid_dim[0] = grid[0];
  li.block_dim[0] = block[0];

  vx_event_h read_ev[DRAM_MAP_BLOCKS] = {};
  CHECK(vx_enqueue_launch(q, &li, 0, nullptr, nullptr));
  for (uint32_t i = 0; i < DRAM_MAP_BLOCKS; ++i) {
    CHECK(vx_enqueue_read(q, h_dst[i].data(), dst_refs[i].buf,
                          dst_refs[i].offset, 64, 0, nullptr, &read_ev[i]));
  }
  CHECK(vx_event_wait_value(read_ev[DRAM_MAP_BLOCKS - 1], 1,
                            VX_TIMEOUT_INFINITE));

  int errors = 0;
  for (uint32_t i = 0; i < DRAM_MAP_BLOCKS; ++i) {
    for (uint32_t j = 0; j < 16; ++j) {
      if (h_dst[i][j] != h_src[i][j]) {
        if (errors < 16) {
          std::printf("*** block=%u src=0x%llx dst=0x%llx word=%u expected=0x%x actual=0x%x\n",
                      i, (unsigned long long)arg.src_addrs[i],
                      (unsigned long long)arg.dst_addrs[i], j,
                      h_src[i][j], h_dst[i][j]);
        }
        ++errors;
      }
    }
  }

  for (uint32_t i = 0; i < DRAM_MAP_BLOCKS; ++i) {
    CHECK(vx_event_release(read_ev[i]));
  }
  CHECK(vx_buffer_release(dst_high));
  CHECK(vx_buffer_release(src_high));
  CHECK(vx_buffer_release(dst_mid));
  CHECK(vx_buffer_release(src_mid));
  CHECK(vx_buffer_release(dst_low));
  CHECK(vx_buffer_release(src_low));
  CHECK(vx_kernel_release(kern));
  CHECK(vx_module_release(mod));
  CHECK(vx_queue_release(q));
  vx_device_dump_perf(dev, stdout);
  CHECK(vx_device_release(dev));

  if (errors) {
    std::printf("Found %d errors!\nFAILED!\n", errors);
    return 1;
  }
  std::printf("PASSED!\n");
  return 0;
}
