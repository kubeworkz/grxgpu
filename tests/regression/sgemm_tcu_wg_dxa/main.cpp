#include "common.h"
#include <chrono>
#include <type_traits>
#include <cmath>
#include <iostream>
#include <rvfloats.h>
#include <string.h>
#include <tensor_cfg.h>
#include <unistd.h>
#include <util.h>
#include <vector>
#include <vortex2.h>
#include <dxa.h>

#define FLOAT_ULP_MIN 12 // floor on the fp32 per-element ULP budget
#define MAX_ERRORS 100

#define RT_CHECK(_expr)                                      \
  do {                                                       \
    int _ret = _expr;                                        \
    if (0 == _ret)                                           \
      break;                                                 \
    printf("Error: '%s' returned %d!\n", #_expr, (int)_ret); \
    cleanup();                                               \
    exit(-1);                                                \
  } while (false)

using namespace vortex;
namespace vt = tensor;

///////////////////////////////////////////////////////////////////////////////

template <typename Type>
class Comparator {};

template <>
class Comparator<vt::fp32> {
public:
  static float generate() {
    return static_cast<float>(rand()) / RAND_MAX;
  }
  static bool compare(float a, float b, int index, int errors, int ulp = FLOAT_ULP_MIN) {
    union fi_t {
      float f;
      int32_t i;
    };
    fi_t fa, fb;
    fa.f = a;
    fb.f = b;
    auto d = std::abs(fa.i - fb.i);
    if (d > ulp) {
      if (errors < MAX_ERRORS) {
        printf("*** error: [%d] expected=%f, actual=%f (d=%d ulp, budget=%d)\n", index, fb.f, fa.f,
               (int)d, ulp);
      }
      return false;
    }
    return true;
  }
};

template <>
class Comparator<vt::fp16> {
public:
  static uint16_t generate() {
    auto fvalue = float(rand()) / RAND_MAX;
    return rv_ftoh_s(bit_cast<uint32_t>(fvalue), 0, nullptr);
  }
  static bool compare(uint16_t a, uint16_t b, int index, int errors) {
    if (a != b) {
      if (errors < MAX_ERRORS) {
        printf("*** error: [%d] expected=0x%x, actual=0x%x\n", index, b, a);
      }
      return false;
    }
    return true;
  }
};

template <>
class Comparator<vt::bf16> {
public:
  static uint16_t generate() {
    auto fvalue = float(rand()) / RAND_MAX;
    return rv_ftob_s(bit_cast<uint32_t>(fvalue), 0, nullptr);
  }
  static bool compare(uint16_t a, uint16_t b, int index, int errors) {
    if (a != b) {
      if (errors < MAX_ERRORS) {
        float fa = bit_cast<float>(rv_btof_s(a, 0, nullptr));
        float fb = bit_cast<float>(rv_btof_s(b, 0, nullptr));
        printf("*** error: [%d] expected=0x%x (%.6f), actual=0x%x (%.6f)\n",
               index, b, fb, a, fa);
      }
      return false;
    }
    return true;
  }
};

template <>
class Comparator<vt::int8> {
public:
  static int8_t generate() {
    return static_cast<int8_t>(rand());
  }
  static bool compare(int8_t a, int8_t b, int index, int errors) {
    if (a != b) {
      if (errors < MAX_ERRORS) {
        printf("*** error: [%d] expected=%d, actual=%d\n", index, b, a);
      }
      return false;
    }
    return true;
  }
};

template <>
class Comparator<vt::int32> {
public:
  static int32_t generate() {
    return static_cast<int32_t>(rand());
  }
  static bool compare(int32_t a, int32_t b, int index, int errors) {
    if (a != b) {
      if (errors < MAX_ERRORS) {
        printf("*** error: [%d] expected=%d, actual=%d\n", index, b, a);
      }
      return false;
    }
    return true;
  }
};

template <>
class Comparator<vt::tf32> {
public:
  static uint32_t generate() {
    auto fvalue = float(rand()) / RAND_MAX;
    return rv_ftotf32_s(bit_cast<uint32_t>(fvalue), 0, nullptr);
  }
  static bool compare(uint32_t a, uint32_t b, int index, int errors) {
    if (a != b) {
      if (errors < MAX_ERRORS) {
        printf("*** error: [%d] expected=0x%x, actual=0x%x\n", index, b, a);
      }
      return false;
    }
    return true;
  }
};

///////////////////////////////////////////////////////////////////////////////

template <typename S, typename D>
struct muladd_t {
  using stype = typename S::dtype;
  using dtype = typename D::dtype;
  static dtype eval(stype a, stype b, dtype c) {
    return static_cast<dtype>(a) * static_cast<dtype>(b) + c;
  }
};

template <>
struct muladd_t<vt::fp16, vt::fp32> {
  static float eval(uint16_t a, uint16_t b, float c) {
    auto fa = bit_cast<float>(rv_htof_s(a, 0, nullptr));
    auto fb = bit_cast<float>(rv_htof_s(b, 0, nullptr));
    return fa * fb + c;
  }
};

template <>
struct muladd_t<vt::bf16, vt::fp32> {
  static float eval(uint16_t a, uint16_t b, float c) {
    auto fa = bit_cast<float>(rv_btof_s(a, 0, nullptr));
    auto fb = bit_cast<float>(rv_btof_s(b, 0, nullptr));
    return fa * fb + c;
  }
};

template <>
struct muladd_t<vt::tf32, vt::fp32> {
  static float eval(uint32_t a, uint32_t b, float c) {
    auto fa = bit_cast<float>(rv_tf32tof_s(a, 0, nullptr));
    auto fb = bit_cast<float>(rv_tf32tof_s(b, 0, nullptr));
    return fa * fb + c;
  }
};

template <>
struct muladd_t<vt::tf32, vt::tf32> {
  static uint32_t eval(uint32_t a, uint32_t b, uint32_t c) {
    auto fa = bit_cast<float>(rv_tf32tof_s(a, 0, nullptr));
    auto fb = bit_cast<float>(rv_tf32tof_s(b, 0, nullptr));
    auto fc = bit_cast<float>(rv_tf32tof_s(c, 0, nullptr));
    auto fd = fa * fb + fc;
    return rv_ftotf32_s(bit_cast<uint32_t>(fd), 0, nullptr);
  }
};

///////////////////////////////////////////////////////////////////////////////

using cfg = vt::wgmma_config_t<VX_CFG_NUM_THREADS, vt::ITYPE, vt::OTYPE, WGMMA_NRC>;

using itype_t = typename vt::ITYPE::dtype;
using otype_t = typename vt::OTYPE::dtype;

// fp32-accumulating FEDP rounds the running sum every accumulation step, so
// the deviation from an exact dot product grows like sqrt(K). The RTL FEDP
// rounds more aggressively than the simx model: the reported rtlsim tail is
// ~26 ULP at K=256 and ~65 ULP at K=512 (4096 elements), against ~12 ULP on
// simx. Those tails are unfiled -- no log under docs/evidence/ records a
// device ULP figure, and this test prints only PASSED! -- so they are
// reported, not reproduced. 5*sqrt(K) ULP (~1.4e-5 relative at K=512) covers
// them with margin at large output counts, yet a missing tile or dropped
// product still lands hundreds-to-thousands of ULP above it.
static int fp32_ulp_budget(uint32_t K) {
  int b = (int)std::ceil(5.0 * std::sqrt((double)K));
  if (b < FLOAT_ULP_MIN) {
    b = FLOAT_ULP_MIN;
  }
  return b;
}

static void matmul_cpu(otype_t *C, const itype_t *A, const itype_t *B,
                       uint32_t M, uint32_t N, uint32_t K) {
  for (uint32_t m = 0; m < M; ++m) {
    for (uint32_t n = 0; n < N; ++n) {
      if constexpr (std::is_same<vt::OTYPE, vt::fp32>::value) {
        // fp32 output: FEDP accumulates the K products into an fp32 accumulator,
        // rounding the running sum each step (FMA-chain semantics). Products of
        // the narrow input types are exact in fp32, so this double accumulation
        // is the exact dot product; the verify step applies fp32_ulp_budget(K)
        // to cover the per-step accumulation rounding.
        double acc = 0.0;
        for (uint32_t k = 0; k < K; ++k) {
          acc += static_cast<double>(muladd_t<vt::ITYPE, vt::OTYPE>::eval(A[m * K + k], B[k * N + n], otype_t(0)));
        }
        C[m * N + n] = static_cast<otype_t>(acc);
      } else {
        // Narrow outputs re-round the accumulator to the output type every
        // step, matching the hardware chain exactly.
        otype_t sum(0);
        for (uint32_t k = 0; k < K; ++k) {
          sum = muladd_t<vt::ITYPE, vt::OTYPE>::eval(A[m * K + k], B[k * N + n], sum);
        }
        C[m * N + n] = sum;
      }
    }
  }
}

///////////////////////////////////////////////////////////////////////////////

const char *kernel_file = "kernel.vxbin";

uint32_t xm = 64;
uint32_t xn = 64;
uint32_t xk = 64;
// `warps` (= warps per CTA = WGMMA group size) is derived at runtime from
// VX_CAPS_ISSUE_WIDTH after the device opens. WGMMA requires CTA-warp count
// to match the hardware's TCU BLOCK_SIZE (= ISSUE_WIDTH), so it's not a
// user-facing knob.
uint32_t warps = 0;
// Completion wait timeout in seconds (bounded wait instead of infinite).
// A hang here on a multi-core config almost always means the loaded
// libsimx.so was built without VX_CFG_L2_ENABLED=1 (DXA deadlocks with no
// L2 route). Override with -t.
uint32_t wait_timeout_s = 14400;

vx_device_h device = nullptr;
vx_buffer_h A_buffer = nullptr;
vx_buffer_h B_buffer = nullptr;
vx_buffer_h C_buffer = nullptr;
#ifdef WGMMA_PROFILE_WAIT
vx_buffer_h stats_buffer = nullptr;
#endif

vx_queue_h  queue   = nullptr;
vx_module_h module_ = nullptr;
vx_kernel_h kernel  = nullptr;
kernel_arg_t kernel_arg = {};
constexpr uint32_t kDescA = 0;
constexpr uint32_t kDescB = 1;

static void show_usage() {
  std::cout << "Vortex SGEMM TCU WGMMA+DXA Test." << std::endl;
  std::cout << "Usage: [-m M] [-n N] [-k K] [-t wait_timeout_sec] [-h help]" << std::endl;
}

static void parse_args(int argc, char **argv) {
  int c;
  while ((c = getopt(argc, argv, "m:n:k:t:h")) != -1) {
    switch (c) {
    case 'm': xm = atoi(optarg); break;
    case 'n': xn = atoi(optarg); break;
    case 'k': xk = atoi(optarg); break;
    case 't': wait_timeout_s = atoi(optarg); break;
    case 'h': show_usage(); exit(0); break;
    default:  show_usage(); exit(-1);
    }
  }
}

void cleanup() {
  if (device) {
    if (A_buffer) vx_buffer_release(A_buffer);
    if (B_buffer) vx_buffer_release(B_buffer);
    if (C_buffer) vx_buffer_release(C_buffer);
#ifdef WGMMA_PROFILE_WAIT
    if (stats_buffer) vx_buffer_release(stats_buffer);
#endif

    if (kernel)  vx_kernel_release(kernel);
    if (module_) vx_module_release(module_);
    if (queue)   vx_queue_release(queue);
    vx_device_dump_perf(device, stdout);
    vx_device_release(device);
  }
}

int main(int argc, char *argv[]) {
  parse_args(argc, argv);

  std::srand(50);

  std::cout << "open device connection" << std::endl;
  RT_CHECK(vx_device_open(0, &device));

  vx_queue_info_t qi = { sizeof(qi), nullptr, VX_QUEUE_PRIORITY_NORMAL, 0 };
  RT_CHECK(vx_queue_create(device, &qi, &queue));

  // Check TCU extension
  uint64_t isa_flags;
  RT_CHECK(vx_device_query(device, VX_CAPS_ISA_FLAGS, &isa_flags));
  if (!(isa_flags & VX_ISA_EXT_TCU)) {
    std::cout << "TCU extension not supported!" << std::endl;
    cleanup();
    return -1;
  }

  // Check DXA extension
  if ((isa_flags & VX_ISA_EXT_DXA) == 0) {
    std::cerr << "Error: DXA ISA extension is disabled." << std::endl;
    cleanup();
    return -1;
  }

  // --- Config banner + runtime cross-check ----------------------------------
  // Print the test's compile-time config alongside the loaded backend's
  // runtime-reported config. A clusters/cores mismatch means the loaded
  // library was built for a different VX_CFG_* config (stale library).
  {
    uint64_t dev_clusters = 0, dev_cores = 0;
    vx_device_query(device, VX_CAPS_NUM_CLUSTERS, &dev_clusters);
    vx_device_query(device, VX_CAPS_NUM_CORES, &dev_cores);

    std::cout << "config: test=(" << VX_CFG_NUM_CLUSTERS << " clusters x "
              << VX_CFG_NUM_CORES << " cores"
              << ", DXA=" << VX_CFG_NUM_DXA_CORES
              << ") device=(" << dev_clusters << " clusters x "
              << dev_cores << " cores)"
              << ", wait timeout=" << wait_timeout_s << "s" << std::endl;

    // VX_CAPS_NUM_CORES is the device-wide total; VX_CFG_NUM_CORES is per cluster.
    if ((uint32_t)dev_clusters != VX_CFG_NUM_CLUSTERS ||
        (uint32_t)dev_cores != (uint32_t)(VX_CFG_NUM_CLUSTERS * VX_CFG_NUM_CORES)) {
      std::cerr << "Error: runtime library config mismatch! Loaded backend is "
                << dev_clusters << " clusters x " << dev_cores
                << " cores but this test was built for "
                << VX_CFG_NUM_CLUSTERS << " clusters x " << VX_CFG_NUM_CORES
                << " cores. Rebuild the runtime with matching CONFIGS."
                << std::endl;
      cleanup();
      return -1;
    }
  }

  // WGMMA_DXA_DOUBLE_BUFFER requires >= 2 DXA cores (fused A+B pair needs 2 workers).
#ifdef WGMMA_DXA_DOUBLE_BUFFER
  if (VX_CFG_NUM_DXA_CORES < 2) {
    std::cerr << "Error: WGMMA_DXA_DOUBLE_BUFFER requires NUM_DXA_CORES >= 2, got "
              << VX_CFG_NUM_DXA_CORES << std::endl;
    cleanup();
    return -1;
  }
#endif

  uint64_t NT;
  RT_CHECK(vx_device_query(device, VX_CAPS_NUM_THREADS, &NT));
  if (NT != VX_CFG_NUM_THREADS) {
    std::cout << "Error: device thread count (" << NT
              << ") must match VX_CFG_NUM_THREADS=" << VX_CFG_NUM_THREADS << std::endl;
    return -1;
  }

  uint64_t num_warps;
  RT_CHECK(vx_device_query(device, VX_CAPS_NUM_WARPS, &num_warps));

  // WGMMA group size = ISSUE_WIDTH. The hardware lockstep gate dispatches
  // BLOCK_SIZE = ISSUE_WIDTH warps in parallel per uop, so the CTA must
  // launch exactly that many active warps. Derived here, not user-tunable.
  uint64_t issue_width;
  RT_CHECK(vx_device_query(device, VX_CAPS_ISSUE_WIDTH, &issue_width));
  warps = (uint32_t)issue_width;
  if (warps > num_warps) {
    std::cout << "Error: WGMMA group size (" << warps
              << " = VX_CFG_ISSUE_WIDTH) exceeds device's per-core warp count ("
              << num_warps << ")" << std::endl;
    return -1;
  }

  uint32_t M = xm;
  uint32_t N = xn;
  uint32_t K = xk;

  uint32_t cta_M = warps * cfg::xtileM;

  if ((M % cta_M) != 0) {
    std::cout << "Error: M (" << M << ") must be a multiple of cta_M=" << cta_M << std::endl;
    return -1;
  }
  if ((N % cfg::xtileN) != 0) {
    std::cout << "Error: N (" << N << ") must be a multiple of tileN=" << cfg::xtileN << std::endl;
    return -1;
  }
  if ((K % cfg::tileK) != 0) {
    std::cout << "Error: K (" << K << ") must be a multiple of tileK=" << cfg::tileK << std::endl;
    return -1;
  }

  size_t sizeA = M * K;
  size_t sizeB = K * N;
  size_t sizeC = M * N;

  // Grid: one block per CTA output tile. Block: warps * NT threads.
  uint32_t grid_dim[2]  = {N / cfg::xtileN, M / cta_M};
  uint32_t block_dim[2] = {warps * (uint32_t)NT, 1};

  // SMEM: A tile [cta_M x tileK] + B tile [tileK x tileN].
  // Double-buffered stages are bank-shifted (see wgmma_dbuf_stride_elems).
  uint32_t stage_elems = cta_M * cfg::tileK + cfg::tileK * cfg::xtileN;
#ifdef WGMMA_DXA_DOUBLE_BUFFER
  uint32_t smem_size = 2 * wgmma_dbuf_stride_elems(stage_elems, sizeof(itype_t)) * sizeof(itype_t);
#else
  uint32_t smem_size = stage_elems * sizeof(itype_t);
#endif

  std::cout << "input type: " << vt::ITYPE::name << ", output type: " << vt::OTYPE::name << std::endl;
  std::cout << "WGMMA tile: M=" << cfg::xtileM << ", N=" << cfg::xtileN << ", K=" << cfg::tileK << std::endl;
  std::cout << "CTA tile: M=" << cta_M << " (warps=" << warps << ")" << std::endl;
  std::cout << "grid: " << grid_dim[0] << "x" << grid_dim[1] << std::endl;
  std::cout << "block: " << block_dim[0] << "x" << block_dim[1] << std::endl;
  std::cout << "matrix A: " << M << "x" << K << std::endl;
  std::cout << "matrix B: " << K << "x" << N << std::endl;
  std::cout << "smem: " << smem_size << " bytes" << std::endl;

  kernel_arg.M = M;
  kernel_arg.N = N;
  kernel_arg.K = K;

  std::cout << "allocate device memory" << std::endl;
  RT_CHECK(vx_buffer_create(device, sizeA * sizeof(itype_t), VX_MEM_READ, &A_buffer));
  RT_CHECK(vx_buffer_address(A_buffer, &kernel_arg.A_addr));
  RT_CHECK(vx_buffer_create(device, sizeB * sizeof(itype_t), VX_MEM_READ, &B_buffer));
  RT_CHECK(vx_buffer_address(B_buffer, &kernel_arg.B_addr));
  RT_CHECK(vx_buffer_create(device, sizeC * sizeof(otype_t), VX_MEM_WRITE, &C_buffer));
  RT_CHECK(vx_buffer_address(C_buffer, &kernel_arg.C_addr));
#ifdef WGMMA_PROFILE_WAIT
  uint32_t num_blocks = grid_dim[0] * grid_dim[1];
  RT_CHECK(vx_buffer_create(device, num_blocks * sizeof(phase_stats_t), VX_MEM_WRITE, &stats_buffer));
  RT_CHECK(vx_buffer_address(stats_buffer, &kernel_arg.stats_addr));
#endif
  std::cout << "A_addr=0x" << std::hex << kernel_arg.A_addr << std::dec << std::endl;
  std::cout << "B_addr=0x" << std::hex << kernel_arg.B_addr << std::dec << std::endl;
  std::cout << "C_addr=0x" << std::hex << kernel_arg.C_addr << std::dec << std::endl;
#ifdef WGMMA_PROFILE_WAIT
  std::cout << "stats_addr=0x" << std::hex << kernel_arg.stats_addr << std::dec << std::endl;
#endif

  // Generate source data
  std::vector<itype_t> h_A(sizeA);
  std::vector<itype_t> h_B(sizeB);
  for (uint32_t i = 0; i < sizeA; ++i) {
    h_A[i] = Comparator<vt::ITYPE>::generate();
  }
  for (uint32_t i = 0; i < sizeB; ++i) {
    h_B[i] = Comparator<vt::ITYPE>::generate();
  }

  std::cout << "upload source data" << std::endl;
  RT_CHECK(vx_enqueue_write(queue, A_buffer, 0, h_A.data(), sizeA * sizeof(itype_t), 0, nullptr, nullptr));
  RT_CHECK(vx_enqueue_write(queue, B_buffer, 0, h_B.data(), sizeB * sizeof(itype_t), 0, nullptr, nullptr));

  // Program DXA descriptors.
  // Descriptor A: fetches tileK columns x cta_M rows from A[row, k].
  //   dim0 = K-axis (tile0 = tileK), dim1 = M-axis (tile1 = cta_M)
  //   stride0_bytes = row stride of A = K * sizeof(itype_t)
  RT_CHECK(vortex::dxa::program_2d(device, kDescA, kernel_arg.A_addr,
    /*size0=*/K, /*size1=*/M,
    /*stride0_bytes=*/K * sizeof(itype_t),
    /*tile0=*/cfg::tileK, /*tile1=*/cta_M,
    /*elem_bytes=*/sizeof(itype_t)));

  // Descriptor B: fetches tileN columns x tileK rows from B[k, col].
  //   dim0 = N-axis (tile0 = tileN), dim1 = K-axis (tile1 = tileK)
  //   stride0_bytes = row stride of B = N * sizeof(itype_t)
  //   layout = BLOCK_MAJOR → DXA reads B[K][N] row-major and scatters each
  //            element to the bbuf-native dense block-major destination
  //            (vx_tensor.h::b_blockmajor_idx); set_tile_geometry conveys tcN.
  RT_CHECK(vortex::dxa::program_2d(device, kDescB, kernel_arg.B_addr,
    /*size0=*/N, /*size1=*/K,
    /*stride0_bytes=*/N * sizeof(itype_t),
    /*tile0=*/cfg::xtileN, /*tile1=*/cfg::tileK,
    /*elem_bytes=*/sizeof(itype_t)));
  RT_CHECK(vortex::dxa::set_layout(device, kDescB,
    vortex::dxa::Layout::BlockMajor, /*rank=*/2, /*elem_bytes=*/sizeof(itype_t)));
  RT_CHECK(vortex::dxa::set_tile_geometry(device, kDescB, /*tcN=*/cfg::tcN));

  std::cout << "load kernel module" << std::endl;
  RT_CHECK(vx_module_load_file(device, kernel_file, &module_));
  RT_CHECK(vx_module_get_kernel(module_, "main", &kernel));

  // Host result buffer — must outlive the async read enqueued below.
  std::vector<otype_t> h_C(sizeC);
#ifdef WGMMA_PROFILE_WAIT
  std::vector<phase_stats_t> h_stats(num_blocks);
#endif

  auto time_start = std::chrono::high_resolution_clock::now();

  std::cout << "start device" << std::endl;
  vx_event_h launch_ev = nullptr;
  {
    vx_launch_info_t li = {};
    li.struct_size  = sizeof(li);
    li.kernel       = kernel;
    li.args_host    = &kernel_arg;
    li.args_size    = sizeof(kernel_arg);
    li.ndim         = 2;
    li.grid_dim[0]  = grid_dim[0];
    li.grid_dim[1]  = grid_dim[1];
    li.block_dim[0] = block_dim[0];
    li.block_dim[1] = block_dim[1];
    li.lmem_size    = smem_size;
    RT_CHECK(vx_enqueue_launch(queue, &li, 0, nullptr, &launch_ev));
  }

  // Download result — chained after the launch on the same queue
  std::cout << "download result" << std::endl;
  vx_event_h read_ev = nullptr;
  RT_CHECK(vx_enqueue_read(queue, h_C.data(), C_buffer, 0, sizeC * sizeof(otype_t), 1, &launch_ev, &read_ev));

  std::cout << "wait for completion (timeout " << wait_timeout_s << "s)" << std::endl;
  {
    uint64_t timeout_ns = (uint64_t)wait_timeout_s * 1000000000ull;
    auto wait_rc = vx_event_wait_value(read_ev, 1, timeout_ns);
    if (wait_rc != 0) {
      std::cerr << "Error: kernel did not complete within " << wait_timeout_s
                << "s. On a multi-core config the most likely cause is a stale"
                << " libsimx.so built without VX_CFG_L2_ENABLED=1: the DXA path"
                << " deadlocks with no L2 route (K=64..256 still pass, hiding"
                << " it). Rebuild the runtime driver with matching CONFIGS:"
                << std::endl
                << "  make -C sw/runtime/simx driver CONFIGS='-DVX_CFG_NUM_CLUSTERS=... "
                << "-DVX_CFG_NUM_CORES=... -DVX_CFG_L2_ENABLED=1 -DVX_CFG_NUM_DXA_CORES=...'"
                << std::endl;
      // The device worker threads are wedged mid-simulation — a normal
      // device release would block forever joining them. Bail out now.
      std::cerr.flush();
      _exit(-1);
    }
  }
  vx_event_release(read_ev);
  vx_event_release(launch_ev);

  auto time_end = std::chrono::high_resolution_clock::now();
  double elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(time_end - time_start).count();
  printf("Elapsed time: %lg ms\n", elapsed);

#ifdef WGMMA_PROFILE_WAIT
  {
    vx_event_h stats_ev = nullptr;
    RT_CHECK(vx_enqueue_read(queue, h_stats.data(), stats_buffer, 0,
      h_stats.size() * sizeof(phase_stats_t), 0, nullptr, &stats_ev));
    uint64_t timeout_ns = (uint64_t)wait_timeout_s * 1000000000ull;
    if (vx_event_wait_value(stats_ev, 1, timeout_ns) != 0) {
      std::cerr << "Error: stats read timed out." << std::endl;
      cleanup();
      return -1;
    }
    vx_event_release(stats_ev);

    const char* names[] = {
      "dxa_fetch_wait", "reuse_barrier_wait", "store_barrier_wait"
    };
    uint64_t sums[3] = {};
    uint64_t mins[3] = {};
    uint64_t maxs[3] = {};
    for (size_t i = 0; i < h_stats.size(); ++i) {
      const phase_stats_t& s = h_stats[i];
      uint32_t vals[3] = {
        s.dxa_wait_cycles, s.reuse_barrier_cycles,
        s.store_barrier_cycles
      };
      for (int j = 0; j < 3; ++j) {
        sums[j] += vals[j];
        if (i == 0 || vals[j] < mins[j]) mins[j] = vals[j];
        if (i == 0 || vals[j] > maxs[j]) maxs[j] = vals[j];
      }
    }
    printf("WGMMA_PROFILE_WAIT: blocks=%zu\n", h_stats.size());
    for (int j = 0; j < 3; ++j) {
      printf("WGMMA_PROFILE_WAIT: %s avg=%llu min=%llu max=%llu\n",
        names[j],
        (unsigned long long)(sums[j] / h_stats.size()),
        (unsigned long long)mins[j],
        (unsigned long long)maxs[j]);
    }
    uint64_t barrier_sum = sums[1] + sums[2];
    uint64_t barrier_min = mins[1] + mins[2];
    uint64_t barrier_max = maxs[1] + maxs[2];
    printf("WGMMA_PROFILE_WAIT: barrier_wait_total avg=%llu min=%llu max=%llu\n",
      (unsigned long long)(barrier_sum / h_stats.size()),
      (unsigned long long)barrier_min,
      (unsigned long long)barrier_max);
  }
#endif

  std::cout << "verify result" << std::endl;
  int errors = 0;
  {
    std::vector<otype_t> h_ref(sizeC);
    matmul_cpu(h_ref.data(), h_A.data(), h_B.data(), M, N, K);
    for (uint32_t i = 0; i < h_ref.size(); ++i) {
      if constexpr (std::is_same<vt::OTYPE, vt::fp32>::value) {
        if (!Comparator<vt::OTYPE>::compare(h_C[i], h_ref[i], i, errors, fp32_ulp_budget(K))) {
          ++errors;
        }
      } else {
        if (!Comparator<vt::OTYPE>::compare(h_C[i], h_ref[i], i, errors)) {
          ++errors;
        }
      }
    }
  }

  cleanup();

  if (errors != 0) {
    std::cout << "Found " << std::dec << errors << " / " << sizeC << " errors!" << std::endl;
    std::cout << "FAILED!" << std::endl;
    return errors;
  }

  std::cout << "PASSED!" << std::endl;
  return 0;
}
