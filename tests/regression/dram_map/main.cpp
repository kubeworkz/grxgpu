// dram_map — copy 64 B blocks at addresses chosen across the dense 23-bit
// DRAM address map.
//
// The single-channel LPDDR5 map is dense over 8 data columns, 16 banks and
// 65536 rows: block = (row << 7) | (bank << 3) | col, giving a 512 MiB window
// at VX_MEM_USER_BASE_ADDR. The default dense case reserves blocks covering
// all column bits, bank bits, row transitions and the last block of the
// window. The sparse case uses one block per widely separated row with
// conflicting banks. The partial case writes only the first 16 B of each
// block to exercise the controller's read-modify-write path.

#include <VX_types.h>
#include <vortex2.h>
#include "common.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
const uint64_t kLowRow = 0x3000;
const uint64_t kDstLowRow = 0x5000;
const uint64_t kMidRow = 0x5555;
const uint64_t kDstMidRow = 0xaaaa;
const uint64_t kLastRow = 0xffff;
const uint64_t kPrevRow = 0xfffe;
const uint64_t kPageBytes = 128 * 64;

enum class Mode { Dense, Sparse, Partial };

struct BlockSpec {
  uint64_t row;
  uint32_t offset;
};

struct Page {
  uint64_t row;
  vx_buffer_h buf;
};

struct BlockRef {
  vx_buffer_h buf;
  uint32_t offset;
  uint64_t block;
};

Mode parse_mode(int argc, char** argv) {
  Mode mode = Mode::Dense;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--mode=sparse") == 0) {
      mode = Mode::Sparse;
    } else if (std::strcmp(argv[i], "--mode=partial") == 0) {
      mode = Mode::Partial;
    } else if (std::strcmp(argv[i], "--mode=dense") == 0) {
      mode = Mode::Dense;
    }
  }
  return mode;
}

uint64_t block_number(const BlockSpec& spec) {
  return (spec.row << 7) | (spec.offset >> 6);
}

uint32_t fill_word(uint64_t block, uint32_t word) {
  return 0x5a000000u ^ (static_cast<uint32_t>(block) << 16)
      ^ (word * 0x01010101u);
}

uint32_t sentinel_word(uint64_t block, uint32_t word) {
  return 0x3c000000u ^ (static_cast<uint32_t>(block) << 8) ^ word;
}
} // namespace

int main(int argc, char** argv) {
  const Mode mode = parse_mode(argc, argv);

  vx_device_h dev = nullptr;
  CHECK(vx_device_open(0, &dev));

  vx_queue_info_t qi = { sizeof(qi), nullptr, VX_QUEUE_PRIORITY_NORMAL, 0 };
  vx_queue_h q = nullptr;
  CHECK(vx_queue_create(dev, &qi, &q));

  const uint64_t base = static_cast<uint64_t>(VX_MEM_USER_BASE_ADDR);

  std::vector<BlockSpec> src_specs;
  std::vector<BlockSpec> dst_specs;

  if (mode == Mode::Dense || mode == Mode::Partial) {
    src_specs = {
      {kLowRow,  0x000}, {kLowRow,  0x1c0}, {kLowRow,  0x200}, {kLowRow,  0x1e00},
      {kMidRow,  0x000}, {kMidRow,  0x1e00}, {kLastRow, 0x000}, {kLastRow, 0x1fc0},
    };
    dst_specs = {
      {kDstLowRow, 0x000}, {kDstLowRow, 0x1c0}, {kDstLowRow, 0x200}, {kDstLowRow, 0x1e00},
      {kDstMidRow, 0x000}, {kDstMidRow, 0x1e00}, {kPrevRow, 0x000}, {kPrevRow, 0x1fc0},
    };
  } else {
    static const uint64_t kSrcRows[DRAM_MAP_MAX_BLOCKS] = {
      0x3000, 0x3400, 0x4000, 0x5555, 0x6000, 0x7000, 0x7fff, 0x8000,
      0x9000, 0xaaaa, 0xb000, 0xc000, 0xd000, 0xe000, 0xf000, 0xffff,
    };
    static const uint64_t kDstRows[DRAM_MAP_MAX_BLOCKS] = {
      0x3800, 0x3c00, 0x5000, 0x5800, 0x6800, 0x7800, 0x8fff, 0x9555,
      0xa000, 0xb800, 0xc800, 0xd800, 0xe800, 0xf800, 0xfff0, 0xfffe,
    };
    for (uint32_t i = 0; i < DRAM_MAP_MAX_BLOCKS; ++i) {
      const uint32_t src_bank = i & 7;
      const uint32_t src_col = (i * 3) & 7;
      const uint32_t dst_bank = (i * 5) & 15;
      const uint32_t dst_col = (i * 5 + 1) & 7;
      src_specs.push_back({kSrcRows[i], src_bank * 0x200 + src_col * 0x40});
      dst_specs.push_back({kDstRows[i], dst_bank * 0x200 + dst_col * 0x40});
    }
  }

  const uint32_t num_blocks = static_cast<uint32_t>(src_specs.size());

  std::vector<Page> pages;
  auto get_page = [&](uint64_t row) -> vx_buffer_h {
    for (const auto& page : pages) {
      if (page.row == row) {
        return page.buf;
      }
    }
    vx_buffer_h buf = nullptr;
    CHECK(vx_buffer_reserve(dev, base + (row << 7) * 64, kPageBytes,
                            VX_MEM_READ_WRITE, &buf));
    pages.push_back({row, buf});
    return buf;
  };

  std::vector<BlockRef> src_refs(num_blocks), dst_refs(num_blocks);
  for (uint32_t i = 0; i < num_blocks; ++i) {
    src_refs[i] = {get_page(src_specs[i].row), src_specs[i].offset,
                   block_number(src_specs[i])};
    dst_refs[i] = {get_page(dst_specs[i].row), dst_specs[i].offset,
                   block_number(dst_specs[i])};
  }

  vx_module_h mod = nullptr;
  vx_kernel_h kern = nullptr;
  CHECK(vx_module_load_file(dev, kernel_file, &mod));
  CHECK(vx_module_get_kernel(mod, mode == Mode::Partial ? "kernel_partial" : "main",
                             &kern));

  kernel_arg_t arg{};
  arg.num_blocks = num_blocks;

  std::vector<std::vector<uint32_t>> h_src(
      num_blocks, std::vector<uint32_t>(16));
  std::vector<std::vector<uint32_t>> h_dst_before(
      num_blocks, std::vector<uint32_t>(16));
  std::vector<std::vector<uint32_t>> h_dst(
      num_blocks, std::vector<uint32_t>(16));

  for (uint32_t i = 0; i < num_blocks; ++i) {
    uint64_t base_addr = 0;
    CHECK(vx_buffer_address(src_refs[i].buf, &base_addr));
    arg.src_addrs[i] = base_addr + src_refs[i].offset;
    CHECK(vx_buffer_address(dst_refs[i].buf, &base_addr));
    arg.dst_addrs[i] = base_addr + dst_refs[i].offset;

    for (uint32_t j = 0; j < 16; ++j) {
      h_src[i][j] = fill_word(src_refs[i].block, j);
      h_dst_before[i][j] = sentinel_word(dst_refs[i].block, j);
    }
    CHECK(vx_enqueue_write(q, src_refs[i].buf, src_refs[i].offset,
                           h_src[i].data(), 64, 0, nullptr, nullptr));
    if (mode == Mode::Partial) {
      CHECK(vx_enqueue_write(q, dst_refs[i].buf, dst_refs[i].offset,
                             h_dst_before[i].data(), 64, 0, nullptr, nullptr));
    }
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

  std::vector<vx_event_h> read_ev(num_blocks, nullptr);
  CHECK(vx_enqueue_launch(q, &li, 0, nullptr, nullptr));
  for (uint32_t i = 0; i < num_blocks; ++i) {
    CHECK(vx_enqueue_read(q, h_dst[i].data(), dst_refs[i].buf,
                          dst_refs[i].offset, 64, 0, nullptr, &read_ev[i]));
  }
  CHECK(vx_event_wait_value(read_ev[num_blocks - 1], 1,
                            VX_TIMEOUT_INFINITE));

  const uint32_t written_words = (mode == Mode::Partial) ? 4 : 16;
  int errors = 0;
  for (uint32_t i = 0; i < num_blocks; ++i) {
    for (uint32_t j = 0; j < 16; ++j) {
      const uint32_t expected = (j < written_words) ? h_src[i][j]
                                                    : h_dst_before[i][j];
      if (h_dst[i][j] != expected) {
        if (errors < 16) {
          std::printf("*** block=%u src=0x%llx dst=0x%llx word=%u expected=0x%x actual=0x%x\n",
                      i, (unsigned long long)arg.src_addrs[i],
                      (unsigned long long)arg.dst_addrs[i], j,
                      expected, h_dst[i][j]);
        }
        ++errors;
      }
    }
  }

  for (uint32_t i = 0; i < num_blocks; ++i) {
    CHECK(vx_event_release(read_ev[i]));
  }
  for (const auto& page : pages) {
    CHECK(vx_buffer_release(page.buf));
  }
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
