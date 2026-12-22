// dpx_dp — DPX fused integer forms on two dynamic-programming kernels.
//
// The kernel computes Smith-Waterman and Floyd-Warshall twice over the same
// operands: once with vx_vmax3 / vx_vaddmin and once with the scalar compare and
// select chain those forms replace. This driver only compares the two columns of
// results, so a divergence is an ALU semantic difference, not a difference in
// the DP formulation. The case also runs under `model_parity`, where the same
// binary must retire the same instructions and track cycles on simx and rtlsim.

#include <vortex2.h>
#include "common.h"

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

void parse_args(int argc, char** argv) {
    int c;
    while ((c = getopt(argc, argv, "k:h")) != -1) {
        switch (c) {
            case 'k': kernel_file = optarg; break;
            default:
                std::cout << "Usage: [-k kernel] [-h]" << std::endl;
                std::exit(c == 'h' ? 0 : -1);
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    parse_args(argc, argv);

    vx_device_h dev = nullptr;
    CHECK(vx_device_open(0, &dev));

    vx_queue_info_t qi = { sizeof(qi), nullptr, VX_QUEUE_PRIORITY_NORMAL, 0 };
    vx_queue_h q = nullptr;
    CHECK(vx_queue_create(dev, &qi, &q));

    uint64_t num_cores = 0, num_threads = 0;
    CHECK(vx_device_query(dev, VX_CAPS_NUM_CORES, &num_cores));
    CHECK(vx_device_query(dev, VX_CAPS_NUM_THREADS, &num_threads));

    const uint32_t num_jobs    = static_cast<uint32_t>(num_cores * num_threads);
    const uint64_t buf_size    = static_cast<uint64_t>(num_jobs) * DPX_WORDS_PER_THREAD * sizeof(uint32_t);

    std::cout << "dpx_dp: cores=" << num_cores << " threads=" << num_threads
              << " jobs=" << num_jobs << " buf=" << buf_size << "B" << std::endl;

    vx_buffer_h dst_buf = nullptr;
    CHECK(vx_buffer_create(dev, buf_size, VX_MEM_WRITE, &dst_buf));

    vx_module_h mod = nullptr;
    vx_kernel_h kern = nullptr;
    CHECK(vx_module_load_file(dev, kernel_file, &mod));
    CHECK(vx_module_get_kernel(mod, "main", &kern));

    kernel_arg_t kernel_arg{};
    kernel_arg.num_jobs = num_jobs;
    CHECK(vx_buffer_address(dst_buf, &kernel_arg.dst_addr));

    vx_launch_info_t li{};
    li.struct_size  = sizeof(li);
    li.kernel       = kern;
    li.args_host    = &kernel_arg;
    li.args_size    = sizeof(kernel_arg);
    li.ndim         = 1;
    li.grid_dim[0]  = static_cast<uint32_t>(num_cores);
    li.block_dim[0] = static_cast<uint32_t>(num_threads);

    vx_event_h launch_ev = nullptr, read_ev = nullptr;
    CHECK(vx_enqueue_launch(q, &li, 0, nullptr, &launch_ev));

    std::vector<uint32_t> h_out(num_jobs * DPX_WORDS_PER_THREAD);
    CHECK(vx_enqueue_read(q, h_out.data(), dst_buf, 0, buf_size,
                          1, &launch_ev, &read_ev));
    CHECK(vx_event_wait_value(read_ev, 1, VX_TIMEOUT_INFINITE));

    int errors = 0;
    for (uint32_t t = 0; t < num_jobs; ++t) {
        const uint32_t* slot = h_out.data() + t * DPX_WORDS_PER_THREAD;
        const int32_t dpx_score = static_cast<int32_t>(slot[0]);
        const int32_t ref_score = static_cast<int32_t>(slot[1]);

        // An all-zero result means the thread never ran: with a 4-symbol
        // alphabet and match=+3 the best local alignment is always positive.
        if (ref_score <= 0) {
            if (errors < 20) {
                std::printf("*** thread %u: scalar reference score=%d (kernel did not run?)\n",
                            t, ref_score);
            }
            ++errors;
        }
        if (dpx_score != ref_score) {
            if (errors < 20) {
                std::printf("*** thread %u: Smith-Waterman max3 dpx=%d scalar=%d\n",
                            t, dpx_score, ref_score);
            }
            ++errors;
        }

        const int32_t* sw_dpx = reinterpret_cast<const int32_t*>(slot + 2);
        const int32_t* sw_ref = sw_dpx + (SW_LEN + 1);
        for (uint32_t j = 0; j <= SW_LEN; ++j) {
            if (sw_dpx[j] != sw_ref[j]) {
                if (errors < 20) {
                    std::printf("*** thread %u: Smith-Waterman row[%u] max3=%d scalar=%d\n",
                                t, j, sw_dpx[j], sw_ref[j]);
                }
                ++errors;
            }
        }

        const int32_t* fw_dpx = sw_ref + (SW_LEN + 1);
        const int32_t* fw_ref = fw_dpx + FW_N * FW_N;
        int32_t fw_sum = 0;
        for (uint32_t i = 0; i < FW_N; ++i) {
            for (uint32_t j = 0; j < FW_N; ++j) {
                const uint32_t idx = i * FW_N + j;
                if (fw_dpx[idx] != fw_ref[idx]) {
                    if (errors < 20) {
                        std::printf("*** thread %u: Floyd-Warshall d[%u][%u] addmin=%d scalar=%d\n",
                                    t, i, j, fw_dpx[idx], fw_ref[idx]);
                    }
                    ++errors;
                }
                if (i != j) {
                    fw_sum += fw_dpx[idx];
                } else if (fw_dpx[idx] != 0) {
                    if (errors < 20) {
                        std::printf("*** thread %u: d[%u][%u]=%d, diagonal must stay zero\n",
                                    t, i, j, fw_dpx[idx]);
                    }
                    ++errors;
                }
            }
        }
        // Every pair is reachable in the generated complete graph, so a
        // zero-sum matrix again means nothing was written.
        if (fw_sum <= 0) {
            if (errors < 20) {
                std::printf("*** thread %u: distance matrix stayed empty (sum=%d)\n",
                            t, fw_sum);
            }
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
