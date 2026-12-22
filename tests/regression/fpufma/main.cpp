// fpufma — FPU-bound kernel: one long chain of dependent FMAs per accumulator.
//
// Each thread runs ACC_NUM independent FMA chains of `iters` steps, so the
// hardware issues FMAs back to back with no memory traffic inside the loop.
// Prints the launch shape, the FLOP count, and the runtime's PERF summary.

#include <vortex2.h>
#include "common.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <unistd.h>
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
uint32_t    iters       = 1024;
const uint32_t acc_num  = 16;
const float ka          = 1.0001f;
const float kb          = 0.5f;

void parse_args(int argc, char** argv) {
    int c;
    while ((c = getopt(argc, argv, "n:k:h")) != -1) {
        switch (c) {
            case 'n': iters       = std::atoi(optarg); break;
            case 'k': kernel_file = optarg;            break;
            default:
                std::cout << "Usage: [-k kernel] [-n iters] [-h]" << std::endl;
                std::exit(c == 'h' ? 0 : -1);
        }
    }
}

bool float_eq(float a, float b) {
    union fi { float f; int32_t i; };
    fi fa{a}, fb{b};
    return std::abs(fa.i - fb.i) <= 6;
}
} // namespace

int main(int argc, char** argv) {
    parse_args(argc, argv);

    vx_device_h dev = nullptr;
    CHECK(vx_device_open(0, &dev));

    uint64_t num_cores = 0, num_warps = 0, num_threads = 0;
    CHECK(vx_device_query(dev, VX_CAPS_NUM_CORES, &num_cores));
    CHECK(vx_device_query(dev, VX_CAPS_NUM_WARPS, &num_warps));
    CHECK(vx_device_query(dev, VX_CAPS_NUM_THREADS, &num_threads));

    const uint32_t total_threads = (uint32_t)(num_cores * num_warps * num_threads);
    uint32_t grid[1], block[1];
    uint32_t global_dim[1] = { total_threads };
    CHECK(vx_device_max_occupancy_grid(dev, 1, global_dim, grid, block));
    const uint32_t num_launched = grid[0] * block[0];
    const double total_flops = 2.0 * num_launched * acc_num * iters;

    std::cout << "fpufma vortex2: iters=" << iters
              << " acc=" << acc_num
              << " grid=" << grid[0] << " block=" << block[0]
              << " flops=" << (uint64_t)total_flops << std::endl;

    vx_queue_info_t qi = { sizeof(qi), nullptr, VX_QUEUE_PRIORITY_NORMAL, 0 };
    vx_queue_h q = nullptr;
    CHECK(vx_queue_create(dev, &qi, &q));

    const uint64_t buf_size = (uint64_t)num_launched * sizeof(float);
    vx_buffer_h dst_buf = nullptr;
    CHECK(vx_buffer_create(dev, buf_size, VX_MEM_WRITE, &dst_buf));

    vx_module_h mod = nullptr;
    vx_kernel_h kern = nullptr;
    CHECK(vx_module_load_file(dev, kernel_file, &mod));
    CHECK(vx_module_get_kernel(mod, "main", &kern));

    kernel_arg_t kernel_arg{};
    kernel_arg.iters = iters;
    kernel_arg.a = ka;
    kernel_arg.b = kb;
    CHECK(vx_buffer_address(dst_buf, &kernel_arg.dst_addr));

    vx_launch_info_t li{};
    li.struct_size = sizeof(li);
    li.kernel      = kern;
    li.args_host   = &kernel_arg;
    li.args_size   = sizeof(kernel_arg);
    li.ndim        = 1;
    li.grid_dim[0] = grid[0];
    li.block_dim[0]= block[0];

    vx_event_h launch_ev = nullptr, read_ev = nullptr;
    CHECK(vx_enqueue_launch(q, &li, 0, nullptr, &launch_ev));
    std::vector<float> h_dst(num_launched);
    CHECK(vx_enqueue_read(q, h_dst.data(), dst_buf, 0, buf_size,
                          1, &launch_ev, &read_ev));
    CHECK(vx_event_wait_value(read_ev, 1, VX_TIMEOUT_INFINITE));

    int errors = 0;
    for (uint32_t tid = 0; tid < num_launched; ++tid) {
        float acc[16];
        for (uint32_t j = 0; j < acc_num; ++j) {
            acc[j] = static_cast<float>(tid + j) * 0.001f + 1.0f;
        }
        for (uint32_t i = 0; i < iters; ++i) {
            for (uint32_t j = 0; j < acc_num; ++j) {
                acc[j] = std::fmaf(acc[j], ka, kb);
            }
        }
        float ref = 0.0f;
        for (uint32_t j = 0; j < acc_num; ++j) {
            ref += acc[j];
        }
        if (!float_eq(h_dst[tid], ref)) {
            if (errors < 16)
                std::printf("*** [%u] expected=%f actual=%f\n", tid, ref, h_dst[tid]);
            ++errors;
        }
    }

    vx_event_release(read_ev);
    vx_event_release(launch_ev);
    vx_buffer_release(dst_buf);
    vx_kernel_release(kern);
    vx_module_release(mod);
    vx_queue_release(q);
    vx_device_dump_perf(dev, stdout);
    vx_device_release(dev);

    if (errors) {
        std::cout << "Found " << errors << " errors!\nFAILED!" << std::endl;
        return 1;
    }
    std::cout << "PASSED!" << std::endl;
    return 0;
}
